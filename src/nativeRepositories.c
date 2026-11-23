#include <stdio.h>
#include <string.h>

#include <clib/alib_protos.h>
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

#define iGame_NUMBERS
#include "iGame_strings.h"
#include "nativeRepositories.h"
#include "strfuncs.h"

enum { REPO_PATH = 1, REPO_BROWSE, REPO_ADD, REPO_REMOVE, REPO_SAVE, REPO_CANCEL };

static void repositoryMessage(struct Window *window, const char *message)
{
	struct EasyStruct requester = {
		sizeof(requester), 0, GetMBString(MSG_WI_GameRepositories), "%s", GetMBString(MSG_BT_AddGameOK)
	};
	ULONG arguments[] = { (ULONG)message };
	EasyRequestArgs(window, &requester, NULL, arguments);
}

static void repositoryFault(struct Window *window, LONG error)
{
	char message[160];
	if (Fault(error, DEFAULT_REPOS_FILE, message, sizeof(message)))
		repositoryMessage(window, message);
	else
		repositoryMessage(window, GetMBString(MSG_CouldNotCreateReposFile));
}

static BOOL buildRepositoryRows(struct List *rows, const repos_list *list)
{
	for (const repos_list *entry = list; entry; entry = entry->next)
	{
		struct Node *row = AllocListBrowserNode(1, LBNA_UserData, entry,
			LBNA_Column, 0, LBNCA_CopyText, TRUE, LBNCA_Text, entry->repo, TAG_DONE);
		if (!row)
			return FALSE;
		AddTail(rows, row);
	}
	return TRUE;
}

static BOOL refreshRepositoryRows(struct Window *window, Object *browser,
	struct List *rows, const repos_list *list)
{
	SetGadgetAttrs((struct Gadget *)browser, window, NULL, LISTBROWSER_Labels, ~0UL, TAG_DONE);
	FreeListBrowserList(rows);
	if (!buildRepositoryRows(rows, list))
		return FALSE;
	SetGadgetAttrs((struct Gadget *)browser, window, NULL, LISTBROWSER_Labels, rows,
		LISTBROWSER_Selected, -1, LISTBROWSER_Top, 0, TAG_DONE);
	return TRUE;
}

static const char *repositoryInput(Object *field)
{
	ULONG value = 0;
	GetAttr(STRINGA_TextVal, field, &value);
	return value ? (const char *)value : "";
}

static BOOL chooseRepository(struct Window *window, Object *field)
{
	struct FileRequester *requester = AllocAslRequest(ASL_FileRequest, NULL);
	if (!requester)
	{
		repositoryMessage(window, GetMBString(MSG_NotEnoughMemory));
		return FALSE;
	}
	const char *current = repositoryInput(field);
	BOOL selected = AslRequestTags(requester,
		ASLFR_Window, window, ASLFR_SleepWindow, TRUE,
		ASLFR_TitleText, GetMBString(MSG_SelectDir),
		ASLFR_InitialDrawer, *current ? current : PROGDIR,
		ASLFR_DrawersOnly, TRUE, TAG_DONE);
	if (selected)
	{
		selected = strlen(requester->fr_Drawer) < MAX_PATH_SIZE;
		if (selected)
			SetGadgetAttrs((struct Gadget *)field, window, NULL, STRINGA_TextVal, requester->fr_Drawer, TAG_DONE);
		else
			repositoryFault(window, ERROR_LINE_TOO_LONG);
	}
	FreeAslRequest(requester);
	return selected;
}

static BOOL removeSelectedRepository(Object *browser, struct RepositoryDraft *draft)
{
	ULONG row = 0, selected = 0;
	GetAttr(LISTBROWSER_SelectedNode, browser, &row);
	if (!row)
		return FALSE;
	GetListBrowserNodeAttrs((struct Node *)row, LBNA_UserData, &selected, TAG_DONE);
	return removeRepositoryDraftEntry(draft, (const repos_list *)selected);
}

static BOOL runRepositoryEditor(Object *dialog, struct Window *window, Object *browser,
	Object *field, struct List *rows, struct RepositoryDraft *draft, repos_list **active)
{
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
			if (eventClass == WMHI_CLOSEWINDOW)
				return FALSE;
			if (eventClass != WMHI_GADGETUP)
				continue;
			BOOL changed = FALSE;
			switch (event & WMHI_GADGETMASK)
			{
				case REPO_CANCEL:
					return FALSE;
				case REPO_SAVE:
					if (saveRepositoryDraft(draft, active))
						return TRUE;
					repositoryMessage(window, GetMBString(MSG_CouldNotCreateReposFile));
					break;
				case REPO_BROWSE:
					chooseRepository(window, field);
					break;
				case REPO_PATH:
				case REPO_ADD:
					if (!*repositoryInput(field) && !chooseRepository(window, field))
						break;
					changed = addRepositoryDraftEntry(draft, repositoryInput(field));
					if (changed)
						SetGadgetAttrs((struct Gadget *)field, window, NULL, STRINGA_TextVal, "", TAG_DONE);
					else
						repositoryFault(window, IoErr());
					break;
				case REPO_REMOVE:
					changed = removeSelectedRepository(browser, draft);
					if (!changed)
						repositoryMessage(window, GetMBString(MSG_SelectGameFromList));
					break;
			}
			if (changed && !refreshRepositoryRows(window, browser, rows, draft->first))
			{
				repositoryMessage(window, GetMBString(MSG_NotEnoughMemory));
				return FALSE;
			}
		}
	}
	return FALSE;
}

BOOL editNativeRepositories(struct Window *parent, repos_list **list)
{
	struct RepositoryDraft draft = {0};
	if (!openRepositoryDraft(&draft))
	{
		repositoryFault(parent, IoErr());
		return FALSE;
	}
	struct List rows;
	NewList(&rows);
	BOOL saved = FALSE;
	if (!buildRepositoryRows(&rows, draft.first))
		repositoryMessage(parent, GetMBString(MSG_NotEnoughMemory));
	else
	{
		Object *browser = NULL, *field = NULL;
		Object *dialog = WindowObject,
			WA_Title, GetMBString(MSG_WI_GameRepositories),
			WA_InnerWidth, 432, WA_InnerHeight, 158,
			WA_Activate, TRUE, WA_AutoAdjust, TRUE,
			WA_DragBar, TRUE, WA_DepthGadget, TRUE, WA_CloseGadget, TRUE,
			WA_IDCMP, IDCMP_GADGETUP | IDCMP_CLOSEWINDOW,
			WINDOW_RefWindow, parent, WINDOW_Position, WPOS_CENTERWINDOW,
			WINDOW_Layout, VLayoutObject,
				LAYOUT_SpaceOuter, TRUE, LAYOUT_SpaceInner, TRUE,
				LAYOUT_AddChild, HLayoutObject,
					LAYOUT_AddChild, field = StringObject,
						GA_ID, REPO_PATH, GA_RelVerify, TRUE, GA_TabCycle, TRUE,
						STRINGA_MaxChars, MAX_PATH_SIZE - 1,
					End,
					LAYOUT_AddChild, Button(GetMBString(MSG_SelectDir), REPO_BROWSE),
					CHILD_WeightedWidth, 0,
					LAYOUT_AddChild, Button(GetMBString(MSG_BT_AddRepo), REPO_ADD),
					CHILD_WeightedWidth, 0,
				End,
				CHILD_WeightedHeight, 0,
				LAYOUT_AddChild, browser = ListBrowserObject,
					GA_RelVerify, TRUE, LISTBROWSER_ShowSelected, TRUE,
					LISTBROWSER_Labels, &rows,
				End,
				LAYOUT_AddChild, HLayoutObject,
					LAYOUT_AddChild, Button(GetMBString(MSG_BT_RemoveRepo), REPO_REMOVE),
					LAYOUT_AddChild, Button(GetMBString(MSG_BT_SettingsSave), REPO_SAVE),
					LAYOUT_AddChild, Button(GetMBString(MSG_BT_SettingsCancel), REPO_CANCEL),
				End,
				CHILD_WeightedHeight, 0,
			End,
		End;
		struct Requester blocker;
		InitRequester(&blocker);
		BOOL blocked = parent && Request(&blocker, parent);
		struct Window *window = dialog ? RA_OpenWindow(dialog) : NULL;
		if (window)
			saved = runRepositoryEditor(dialog, window, browser, field, &rows, &draft, list);
		else
			repositoryMessage(parent, GetMBString(MSG_NotEnoughMemory));
		if (dialog)
			DisposeObject(dialog);
		if (blocked)
			EndRequest(&blocker, parent);
	}
	FreeListBrowserList(&rows);
	discardRepositoryDraft(&draft);
	return saved;
}
