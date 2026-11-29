#include <stdio.h>
#include <string.h>

#include <clib/alib_protos.h>
#include <devices/inputevent.h>
#include <intuition/sghooks.h>
#include <libraries/asl.h>
#include <proto/asl.h>
#include <proto/button.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/layout.h>
#include <proto/listbrowser.h>
#include <proto/string.h>
#include <proto/window.h>
#include <reaction/reaction_macros.h>
#include <utility/hooks.h>

#include "libraryGames.h"
#include "nativeControls.h"
#include "nativeLocale.h"
#include "nativeRepositories.h"
#include "strfuncs.h"
#undef SetGadgetAttrs

enum { REPO_LIST = 1, REPO_DRAWER, REPO_BY_PATH, REPO_REMOVE, REPO_SAVE, REPO_CANCEL,
	REPO_PATH, REPO_PATH_ADD, REPO_PATH_CANCEL, REPO_SCAN };
enum { KEY_TAB = 0x42, KEY_ENTER = 0x43, KEY_RETURN = 0x44, KEY_ESCAPE = 0x45 };

static void repositoryMessage(struct Window *window, const char *message)
{
	struct EasyStruct requester = {
		sizeof(requester), 0, (STRPTR)gameLaunchMessage(GLMSG_SCAN_DRAWERS_TITLE), "%s", (STRPTR)gameLaunchMessage(GLMSG_SCAN_DRAWERS_ACKNOWLEDGE)
	};
	ULONG arguments[] = { (ULONG)message };
	EasyRequestArgs(window, &requester, NULL, arguments);
}

static void repositoryFault(struct Window *window, LONG error)
{
	char message[160];
	if (Fault(error, REPOSITORY_PREFS_PATH, message, sizeof(message)))
		repositoryMessage(window, message);
	else
		repositoryMessage(window, gameLaunchMessage(GLMSG_SCAN_DRAWERS_ERROR_OPERATION));
}

static LONG buildRepositoryRows(struct List *rows, const struct RepositoryDirectory *list)
{
	LONG count = 0;
	for (const struct RepositoryDirectory *entry = list; entry; entry = entry->next)
	{
		struct Node *row = AllocListBrowserNode(1, LBNA_UserData, entry,
			LBNA_Column, 0, LBNCA_CopyText, TRUE, LBNCA_Text, entry->path, TAG_DONE);
		if (!row)
			return -1;
		AddTail(rows, row);
		count++;
	}
	return count;
}

static struct Node *selectedRepositoryRow(Object *browser)
{
	ULONG row = 0;
	GetAttr(LISTBROWSER_SelectedNode, browser, &row);
	return row == ~0UL ? NULL : (struct Node *)row;
}

static void updateRepositoryRemove(struct Window *window, Object *browser, Object *remove)
{
	SetGadgetAttrs((struct Gadget *)remove, window, NULL,
		GA_Disabled, selectedRepositoryRow(browser) == NULL, TAG_DONE);
}

static BOOL refreshRepositoryRows(struct Window *window, Object *browser, Object *remove,
	struct List *rows, const struct RepositoryDirectory *list, BOOL appended)
{
	SetGadgetAttrs((struct Gadget *)browser, window, NULL, LISTBROWSER_Labels, ~0UL, TAG_DONE);
	FreeListBrowserList(rows);
	LONG count = buildRepositoryRows(rows, list);
	if (count < 0)
		return FALSE;
	SetGadgetAttrs((struct Gadget *)browser, window, NULL, LISTBROWSER_Labels, rows,
		LISTBROWSER_Selected, -1, appended ? LISTBROWSER_MakeVisible : LISTBROWSER_Top,
		appended ? count - 1 : 0, TAG_DONE);
	updateRepositoryRemove(window, browser, remove);
	return TRUE;
}

static BOOL removeSelectedRepository(Object *browser, struct RepositoryDraft *draft)
{
	struct Node *row = selectedRepositoryRow(browser);
	if (!row)
		return FALSE;
	ULONG selected = 0;
	GetListBrowserNodeAttrs(row, LBNA_UserData, &selected, TAG_DONE);
	return removeRepositoryDraftEntry(draft, (const struct RepositoryDirectory *)selected);
}

static const struct RepositoryDirectory *addRepositoryPath(struct Window *window, struct RepositoryDraft *draft,
	const char *path)
{
	const struct RepositoryDirectory *added = addRepositoryDraftEntry(draft, path);
	if (!added)
		repositoryFault(window, IoErr());
	return added;
}

static const struct RepositoryDirectory *chooseRepository(struct Window *window, struct RepositoryDraft *draft,
	const char *lastDrawer)
{
	struct FileRequester *requester = AllocAslRequest(ASL_FileRequest, NULL);
	if (!requester)
	{
		repositoryMessage(window, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		return NULL;
	}
	const char *initial = *lastDrawer && repositoryDrawerAvailable(lastDrawer) ? lastDrawer : "";
	const struct RepositoryDirectory *added = NULL;
	if (AslRequestTags(requester,
		ASLFR_Window, window, ASLFR_SleepWindow, TRUE,
		ASLFR_TitleText, gameLaunchMessage(GLMSG_SCAN_DRAWERS_PICKER_TITLE),
		ASLFR_InitialDrawer, initial, ASLFR_InitialShowVolumes, !*initial,
		ASLFR_DrawersOnly, TRUE, TAG_DONE))
		added = addRepositoryPath(window, draft, requester->fr_Drawer);
	FreeAslRequest(requester);
	return added;
}

/* Carry raw action keys through the string gadget's GADGETUP code. Tab
 * retains Intuition's normal focus handling, even if it verifies the field. */
static ULONG __saveds pathEditKey(struct Hook *hook, struct SGWork *work, const ULONG *action)
{
	if (*action != SGH_KEY)
		return 0;
	if (work->IEvent->ie_Class == IECLASS_RAWKEY)
	{
		UWORD key = work->IEvent->ie_Code;
		switch (key)
		{
			case KEY_ESCAPE:
				/* Let the window receive Escape after the field deactivates. */
				work->Actions = SGA_END | SGA_REUSE;
				/* fall through */
			case KEY_TAB:
			case KEY_ENTER:
			case KEY_RETURN:
				work->Code = key;
				break;
		}
	}
	return 1;
}

static struct Hook pathEditHook = {
	.h_Entry = (HOOKFUNC)HookEntry,
	.h_SubEntry = (HOOKFUNC)pathEditKey
};

static const struct RepositoryDirectory *runRepositoryPathDialog(Object *dialog, struct Window *window,
	Object *layout, Object *field, struct RepositoryDraft *draft)
{
	ActivateLayoutGadget((struct Gadget *)layout, window, NULL, (ULONG)field);
	ULONG signals = 0;
	GetAttr(WINDOW_SigMask, dialog, &signals);
	while (signals)
	{
		Wait(signals);
		ULONG event;
		UWORD code;
		while ((event = RA_HandleInput(dialog, &code)) != WMHI_LASTMSG)
		{
			ULONG kind = event & WMHI_CLASSMASK;
			ULONG id = event & WMHI_GADGETMASK;
			if (kind == WMHI_CLOSEWINDOW ||
			    (kind == WMHI_RAWKEY && (event & WMHI_KEYMASK) == KEY_ESCAPE) ||
			    (kind == WMHI_GADGETUP && (id == REPO_PATH_CANCEL ||
				(id == REPO_PATH && code == KEY_ESCAPE))))
				return NULL;
			if (kind != WMHI_GADGETUP ||
			    (id != REPO_PATH_ADD && !(id == REPO_PATH && (code == KEY_RETURN || code == KEY_ENTER))))
				continue;

			ULONG value = 0;
			GetAttr(STRINGA_TextVal, field, &value);
			const struct RepositoryDirectory *added = addRepositoryPath(window, draft, value ? (const char *)value : "");
			if (added)
				return added;
			ActivateWindow(window);
			ActivateLayoutGadget((struct Gadget *)layout, window, NULL, (ULONG)field);
		}
	}
	return NULL;
}

static const struct RepositoryDirectory *promptRepositoryPath(struct Window *parent, struct RepositoryDraft *draft)
{
	Object *layout = NULL, *field = NULL;
	struct {
		char text[GAME_PATH_CAPACITY], work[GAME_PATH_CAPACITY], undo[GAME_PATH_CAPACITY];
	} buffers = {0};
	Object *dialog = newNativeClassObject(WindowBase,
		WA_Title, gameLaunchMessage(GLMSG_SCAN_DRAWERS_PATH_TITLE),
		WA_InnerWidth, 300, WA_InnerHeight, 54,
		WA_Activate, TRUE, WA_AutoAdjust, TRUE, WA_CustomScreen, parent->WScreen,
		WA_DragBar, TRUE, WA_CloseGadget, TRUE,
		WA_IDCMP, IDCMP_GADGETUP | IDCMP_CLOSEWINDOW | IDCMP_RAWKEY,
		WINDOW_RefWindow, parent, WINDOW_Position, WPOS_CENTERWINDOW,
		WINDOW_Layout, layout = newNativeClassObject(LayoutBase, LAYOUT_Orientation, LAYOUT_ORIENT_VERT,
			LAYOUT_SpaceOuter, TRUE, LAYOUT_SpaceInner, TRUE,
			LAYOUT_AddChild, field = newNativeClassObject(StringBase,
				GA_ID, REPO_PATH, GA_RelVerify, TRUE, GA_TabCycle, TRUE,
				STRINGA_MaxChars, sizeof(buffers.text), STRINGA_MinVisible, 12,
				STRINGA_Buffer, buffers.text, STRINGA_WorkBuffer, buffers.work, STRINGA_UndoBuffer, buffers.undo,
				STRINGA_EditHook, &pathEditHook,
			End,
			CHILD_WeightedHeight, 0,
			LAYOUT_AddChild, newNativeClassObject(LayoutBase,
				LAYOUT_AddChild, newNativeButton(gameLaunchMessage(GLMSG_SCAN_DRAWERS_ADD_CONFIRM), REPO_PATH_ADD),
				LAYOUT_AddChild, newNativeButton(gameLaunchMessage(GLMSG_SETTINGS_AND_DRAWERS_CANCEL), REPO_PATH_CANCEL),
			End,
			CHILD_WeightedHeight, 0,
		End,
	End;

	struct Requester blocker;
	InitRequester(&blocker);
	BOOL blocked = Request(&blocker, parent);
	struct Window *window = dialog ? RA_OpenWindow(dialog) : NULL;
	const struct RepositoryDirectory *added = NULL;
	if (window)
		added = runRepositoryPathDialog(dialog, window, layout, field, draft);
	else
		repositoryMessage(parent, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
	if (dialog)
		DisposeObject(dialog);
	if (blocked)
		EndRequest(&blocker, parent);
	ActivateWindow(parent);
	return added;
}

static BOOL runRepositoryEditor(Object *dialog, struct Window *window, Object *browser, Object *remove,
	Object *scan, struct List *rows, struct RepositoryDraft *draft)
{
	char lastDrawer[GAME_PATH_CAPACITY] = "";
	ULONG signal = 0;
	GetAttr(WINDOW_SigMask, dialog, &signal);
	while (signal)
	{
		Wait(signal);
		ULONG event;
		UWORD code;
		while ((event = RA_HandleInput(dialog, &code)) != WMHI_LASTMSG)
		{
			ULONG eventClass = event & WMHI_CLASSMASK;
			ULONG action = event & WMHI_GADGETMASK;
			if (eventClass == WMHI_CLOSEWINDOW)
				return FALSE;
			if (eventClass == WMHI_RAWKEY)
			{
				ULONG key = event & WMHI_KEYMASK;
				if (key == KEY_ESCAPE)
					return FALSE;
				if (key != KEY_RETURN && key != KEY_ENTER)
					continue;
				action = REPO_SCAN;
			}
			else if (eventClass != WMHI_GADGETUP)
				continue;

			const struct RepositoryDirectory *added = NULL;
			BOOL removed = FALSE;
			switch (action)
			{
				case REPO_CANCEL:
					return FALSE;
				case REPO_SCAN:
					if (draft->first)
						return TRUE;
					break;
				case REPO_SAVE:
					if (!saveRepositoryDraft(draft))
						repositoryMessage(window, gameLaunchMessage(GLMSG_SCAN_DRAWERS_ERROR_SAVE));
					break;
				case REPO_DRAWER:
					added = chooseRepository(window, draft, lastDrawer);
					break;
				case REPO_BY_PATH:
					added = promptRepositoryPath(window, draft);
					break;
				case REPO_LIST:
					updateRepositoryRemove(window, browser, remove);
					break;
				case REPO_REMOVE:
					removed = removeSelectedRepository(browser, draft);
					break;
			}
			if (added && repositoryDrawerAvailable(added->path))
				strcpy(lastDrawer, added->path);
			if (added || removed)
			{
				if (!refreshRepositoryRows(window, browser, remove, rows, draft->first, added != NULL))
				{
					repositoryMessage(window, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
					return FALSE;
				}
				SetGadgetAttrs((struct Gadget *)scan, window, NULL, GA_Disabled, !draft->first, TAG_DONE);
			}
		}
	}
	return FALSE;
}

struct RepositoryDirectory *chooseNativeScanDrawers(struct Window *parent)
{
	struct RepositoryDraft draft = {0};
	if (!openRepositoryDraft(&draft))
	{
		repositoryFault(parent, IoErr());
		return NULL;
	}
	struct List rows;
	NewList(&rows);
	BOOL scanRequested = FALSE;
	if (buildRepositoryRows(&rows, draft.first) < 0)
		repositoryMessage(parent, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
	else
	{
		Object *browser = NULL, *remove = NULL, *scan = NULL;
		Object *dialog = newNativeClassObject(WindowBase,
			WA_Title, gameLaunchMessage(GLMSG_SCAN_DRAWERS_TITLE),
			WA_InnerWidth, 388, WA_InnerHeight, 158,
			WA_Activate, TRUE, WA_AutoAdjust, TRUE,
			WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
			WA_IDCMP, IDCMP_GADGETUP | IDCMP_CLOSEWINDOW | IDCMP_RAWKEY,
			WINDOW_RefWindow, parent, WINDOW_Position, WPOS_CENTERWINDOW,
			WINDOW_Layout, newNativeClassObject(LayoutBase, LAYOUT_Orientation, LAYOUT_ORIENT_VERT,
				LAYOUT_SpaceOuter, TRUE, LAYOUT_SpaceInner, TRUE,
				LAYOUT_AddChild, browser = newNativeClassObject(ListBrowserBase,
					GA_ID, REPO_LIST, GA_RelVerify, TRUE, LISTBROWSER_ShowSelected, TRUE,
					LISTBROWSER_Labels, &rows, LISTBROWSER_Selected, -1,
				End,
				LAYOUT_AddChild, newNativeClassObject(LayoutBase,
					LAYOUT_AddChild, newNativeButton(gameLaunchMessage(GLMSG_SCAN_DRAWERS_ADD_BROWSE), REPO_DRAWER),
					LAYOUT_AddChild, newNativeButton(gameLaunchMessage(GLMSG_SCAN_DRAWERS_ADD_TYPE), REPO_BY_PATH),
					LAYOUT_AddChild, remove = ButtonObject,
						GA_Text, gameLaunchMessage(GLMSG_SCAN_DRAWERS_REMOVE), GA_ID, REPO_REMOVE,
						GA_RelVerify, TRUE, GA_Disabled, TRUE,
					End,
				End,
				CHILD_WeightedHeight, 0,
				LAYOUT_AddChild, newNativeClassObject(LayoutBase,
					LAYOUT_AddChild, newNativeButton(gameLaunchMessage(GLMSG_SCAN_DRAWERS_SAVE), REPO_SAVE),
					LAYOUT_AddChild, scan = ButtonObject,
						GA_Text, gameLaunchMessage(GLMSG_SCAN_DRAWERS_SCAN), GA_ID, REPO_SCAN,
						GA_RelVerify, TRUE, GA_Disabled, !draft.first, BUTTON_SoftStyle, FSF_BOLD,
					End,
					LAYOUT_AddChild, newNativeButton(gameLaunchMessage(GLMSG_SETTINGS_AND_DRAWERS_CANCEL), REPO_CANCEL),
				End,
				CHILD_WeightedHeight, 0,
			End,
		End;
		struct Requester blocker;
		InitRequester(&blocker);
		BOOL blocked = parent && Request(&blocker, parent);
		struct Window *window = dialog ? RA_OpenWindow(dialog) : NULL;
		if (window)
			scanRequested = runRepositoryEditor(dialog, window, browser, remove, scan, &rows, &draft);
		else
			repositoryMessage(parent, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		if (dialog)
			DisposeObject(dialog);
		if (blocked)
			EndRequest(&blocker, parent);
		if (parent)
			ActivateWindow(parent);
	}
	FreeListBrowserList(&rows);
	if (scanRequested)
		return takeRepositoryScanList(&draft);
	discardRepositoryDraft(&draft);
	return NULL;
}
