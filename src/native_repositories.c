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
#include <proto/window.h>
#include <reaction/reaction_macros.h>

#include "library_games.h"
#include "native_controls.h"
#include "native_locale.h"
#include "native_repositories.h"
#include "saved_list_file.h"

enum { REPO_LIST = 1, REPO_DRAWER, REPO_REMOVE = 4, REPO_SAVE, REPO_CANCEL };
enum { KEY_ENTER = 0x43, KEY_RETURN = 0x44 };

static void repositoryMessage(struct Window *window, const char *message)
{
	showNativeMessage(window, catalogMessage(GLMSG_SCAN_DRAWERS_TITLE), message);
}

static void repositoryFault(struct Window *window, LONG error)
{
	char message[160];
	if (Fault(error, SAVED_LIST_FILE, message, sizeof(message)))
		repositoryMessage(window, message);
	else
		repositoryMessage(window, catalogMessage(GLMSG_SCAN_DRAWERS_ERROR_OPERATION));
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
	ULONG row = nativeAttribute(browser, LISTBROWSER_SelectedNode, 0);
	return row == ~0UL ? NULL : (struct Node *)row;
}

static void updateRepositoryRemove(struct Window *window, Object *browser, Object *remove)
{
	setNativeAttribute(remove, window, GA_Disabled, selectedRepositoryRow(browser) == NULL);
}

static BOOL refreshRepositoryRows(struct Window *window, Object *browser, Object *remove,
	struct List *rows, const struct RepositoryDirectory *list, BOOL appended)
{
	setNativeAttribute(browser, window, LISTBROWSER_Labels, ~0UL);
	FreeListBrowserList(rows);
	LONG count = buildRepositoryRows(rows, list);
	if (count < 0)
		return FALSE;
	SetNativeAttrs(browser, window,
		ValueTag(LISTBROWSER_Labels, rows), ValueTag(LISTBROWSER_Selected, -1),
		RuntimeTag(appended ? LISTBROWSER_MakeVisible : LISTBROWSER_Top, appended ? count - 1 : 0));
	updateRepositoryRemove(window, browser, remove);
	return TRUE;
}

/*
 * Offer a backup without counting the affected games. Back Up removes the location only after
 * a successful backup. Cancelling either requester or a failed backup keeps it.
 */
static BOOL confirmRepositoryRemoval(struct Window *window)
{
	static const CatalogSlot parts[] = {
		GLMSG_SCAN_DRAWERS_REMOVE_PROMPT_LEAVE, GLMSG_SCAN_DRAWERS_REMOVE_PROMPT_LOSE,
		GLMSG_SCAN_DRAWERS_REMOVE_PROMPT_FILES, GLMSG_SCAN_DRAWERS_REMOVE_PROMPT_QUESTION,
		GLMSG_SCAN_DRAWERS_REMOVE_PROMPT_BACK_UP, GLMSG_SCAN_DRAWERS_REMOVE_PROMPT_WITHOUT_BACKUP,
		GLMSG_SETTINGS_AND_DRAWERS_CANCEL
	};
	ULONG text[sizeof(parts) / sizeof(*parts)];
	for (size_t i = 0; i < sizeof(parts) / sizeof(*parts); i++)
		text[i] = (ULONG)catalogMessage(parts[i]);
	struct EasyStruct requester = { sizeof(requester), 0,
		(STRPTR)catalogMessage(GLMSG_SCAN_DRAWERS_REMOVE_PROMPT_TITLE), "%s\n%s\n%s\n\n%s", NATIVE_THREE_BUTTONS };
	LONG choice = EasyRequestArgs(window, &requester, NULL, text);
	return choice == 2 || (choice == 1 && backUpGameData(window));
}

/* The selected location stays the target while the requesters are open. */
static BOOL removeSelectedRepository(struct Window *window, Object *browser, struct RepositoryDraft *draft)
{
	struct Node *row = selectedRepositoryRow(browser);
	if (!row)
		return FALSE;
	const struct RepositoryDirectory *selected = nativeRowData(row);
	return confirmRepositoryRemoval(window) && removeRepositoryDraftEntry(draft, selected);
}

static const struct RepositoryDirectory *chooseRepository(struct Window *window, struct RepositoryDraft *draft,
	const char *lastDrawer)
{
	struct FileRequester *requester = AllocAslRequest(ASL_FileRequest, NULL);
	if (!requester)
	{
		repositoryMessage(window, catalogMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		return NULL;
	}
	const char *initial = *lastDrawer && repositoryDrawerAvailable(lastDrawer) ? lastDrawer : "";
	const struct RepositoryDirectory *added = NULL;
	if (AslRequestTags(requester,
		ASLFR_Window, window, ASLFR_SleepWindow, TRUE,
		ASLFR_TitleText, catalogMessage(GLMSG_SCAN_DRAWERS_PICKER_TITLE),
		ASLFR_InitialDrawer, initial, ASLFR_InitialShowVolumes, !*initial,
		ASLFR_DrawersOnly, TRUE, TAG_DONE))
	{
		added = addRepositoryDraftEntry(draft, (const char *)requester->fr_Drawer);
		if (!added)
			repositoryFault(window, IoErr());
	}
	FreeAslRequest(requester);
	return added;
}

static const char *repositoryPrimaryText(const struct RepositoryDraft *draft)
{
	return catalogMessage(draft->first ? GLMSG_SCAN_DRAWERS_SAVE_SCAN : GLMSG_SCAN_DRAWERS_SAVE);
}

static const char *repositoryHeading(const struct RepositoryDraft *draft)
{
	return catalogMessage(draft->first ? GLMSG_SCAN_DRAWERS_LOCATIONS : GLMSG_SCAN_DRAWERS_EMPTY_HINT);
}

static BOOL runRepositoryEditor(const struct NativeDialog *dialog, Object *browser, Object *remove,
	Object *primary, Object *heading, struct List *rows, struct RepositoryDraft *draft)
{
	char lastDrawer[GAME_PATH_CAPACITY] = "";
	struct Window *window = dialog->window;
	for (;;)
	{
		ULONG action = nextNativeDialogAction(dialog, REPO_CANCEL, 0);
		if (action == (WMHI_RAWKEY | KEY_RETURN) || action == (WMHI_RAWKEY | KEY_ENTER))
			action = repositoryDraftCanAccept(draft) ? REPO_SAVE : REPO_DRAWER;

		const struct RepositoryDirectory *added = NULL;
		BOOL removed = FALSE;
		switch (action)
		{
			case REPO_CANCEL:
				return FALSE;
			case REPO_SAVE:
				if (repositoryDraftCanAccept(draft))
					return TRUE;
				break;
			case REPO_DRAWER:
				added = chooseRepository(window, draft, lastDrawer);
				break;
			case REPO_LIST:
				updateRepositoryRemove(window, browser, remove);
				break;
			case REPO_REMOVE:
				removed = removeSelectedRepository(window, browser, draft);
				break;
		}
		if (added && repositoryDrawerAvailable(added->path))
			strcpy(lastDrawer, added->path);
		if (added || removed)
		{
			if (!refreshRepositoryRows(window, browser, remove, rows, draft->first, added != NULL))
			{
				repositoryMessage(window, catalogMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
				return FALSE;
			}
			SetNativeAttrs(primary, window,
				ValueTag(GA_Text, repositoryPrimaryText(draft)), ValueTag(GA_Disabled, !repositoryDraftCanAccept(draft)));
			setNativeAttribute(heading, window, GA_Text, (ULONG)repositoryHeading(draft));
		}
	}
}

BOOL chooseNativeScanDrawers(struct Window *parent, struct RepositoryDraft *draft,
	const struct RepositoryDirectory *repositories)
{
	if (!openRepositoryDraft(draft, repositories))
	{
		repositoryFault(parent, IoErr());
		return FALSE;
	}
	struct List rows;
	newNativeList(&rows);
	BOOL accepted = FALSE;
	if (buildRepositoryRows(&rows, draft->first) < 0)
		repositoryMessage(parent, catalogMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
	else
	{
		Object *browser = NULL, *remove = NULL, *primary = NULL;
		/* Size the shared heading for both states before the window opens. */
		struct Screen *screen = parent->WScreen;
		const char *locations = catalogMessage(GLMSG_SCAN_DRAWERS_LOCATIONS);
		const char *prompt = catalogMessage(GLMSG_SCAN_DRAWERS_EMPTY_HINT);
		const char *widest = textWidth(screen, locations) > textWidth(screen, prompt) ? locations : prompt;
		Object *heading = NativeWidget(ButtonBase, NATIVE_TEXT_LINE_TAGS(repositoryHeading(draft), NATIVE_TEXT_LEFT),
			ValueTag(BUTTON_DomainString, widest));
		Object *layout = OwnedLayout(OuterLayoutFields, FixedTag(InnerGap),
			LayoutOwnedChild(heading), FixedTag(NaturalHeight),
			LayoutOwnedChild(browser = newNativeDialogList(REPO_LIST, &rows, -1, FALSE)),
			LayoutOwnedChild(OwnedLayout(FixedTag(TopMargin),
				LayoutOwnedChild(newCatalogButton(GLMSG_SCAN_DRAWERS_ADD_BROWSE, REPO_DRAWER)), FixedTag(Wide),
				LayoutOwnedChild(remove = NativeWidget(ButtonBase,
					ValueTag(GA_Text, catalogMessage(GLMSG_SCAN_DRAWERS_REMOVE_LOCATION)),
					ValueTag(GA_ID, REPO_REMOVE), FixedTag(GA_RelVerify), ValueTag(GA_Disabled, TRUE))))),
			FixedTag(NaturalHeight),
			LayoutOwnedChild(OwnedLayout(
				LayoutOwnedChild(primary = NativeWidget(ButtonBase,
					ValueTag(GA_Text, repositoryPrimaryText(draft)), ValueTag(GA_ID, REPO_SAVE),
					FixedTag(GA_RelVerify), ValueTag(GA_Disabled, !repositoryDraftCanAccept(draft)),
					FixedTag(BUTTON_SoftStyle))), FixedTag(Wide),
				LayoutOwnedChild(newCatalogButton(GLMSG_SETTINGS_AND_DRAWERS_CANCEL, REPO_CANCEL)))),
			FixedTag(NaturalHeight));
		struct NativeDialog dialog;
		if (openNativeDialog(&dialog, parent,
			newNativeDialog(parent, catalogMessage(GLMSG_SCAN_DRAWERS_TITLE), 388, 180, layout, TRUE)))
			accepted = runRepositoryEditor(&dialog, browser, remove, primary, heading, &rows, draft);
		else
			repositoryMessage(parent, catalogMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		closeNativeDialog(&dialog);
	}
	FreeListBrowserList(&rows);
	if (!accepted)
		discardRepositoryDraft(draft);
	return accepted;
}
