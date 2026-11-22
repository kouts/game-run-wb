#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <clib/alib_protos.h>
#include <dos/dosextens.h>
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
#include "fileReplacement.h"
#include "nativeRepositories.h"
#include "strfuncs.h"

static const struct ReplacementPaths paths = {
	DEFAULT_REPOS_FILE, DEFAULT_REPOS_FILE ".previous", DEFAULT_REPOS_FILE ".next",
};
static const char writeLock[] = DEFAULT_REPOS_FILE ".lock";

enum { REPO_PATH = 1, REPO_BROWSE, REPO_ADD, REPO_REMOVE, REPO_SAVE, REPO_CANCEL };

void freeNativeRepositories(repos_list *list)
{
	while (list)
	{
		repos_list *next = list->next;
		free(list);
		list = next;
	}
}

static BOOL prependRepository(repos_list **list, const char *path)
{
	size_t length = strlen(path);
	if (!length || length >= MAX_PATH_SIZE || strpbrk(path, "\r\n"))
	{
		SetIoErr(length >= MAX_PATH_SIZE ? ERROR_LINE_TOO_LONG : ERROR_INVALID_COMPONENT_NAME);
		return FALSE;
	}
	repos_list *entry = malloc(sizeof(*entry));
	if (!entry)
	{
		SetIoErr(ERROR_NO_FREE_STORE);
		return FALSE;
	}
	memcpy(entry->repo, path, length + 1);
	entry->next = *list;
	*list = entry;
	return TRUE;
}

static const char *repositoryVolumeSeparator(const char *path)
{
	const char *colon = strchr(path, ':');
	const char *slash = strchr(path, '/');
	return colon && colon != path && (!slash || colon < slash) ? colon : NULL;
}

static BOOL repositoryAssign(const char *path, const char *separator)
{
	char name[MAX_PATH_SIZE];
	size_t length = separator - path;
	memcpy(name, path, length);
	name[length] = '\0';
	if (length == sizeof(PROGDIR) - 2 && strcasestr(name, "PROGDIR") == name)
		return TRUE;

	struct DosList *list = LockDosList(LDF_READ | LDF_ASSIGNS);
	if (!list)
		return FALSE;
	BOOL assigned = FindDosEntry(list, name, LDF_ASSIGNS) != NULL;
	UnLockDosList(LDF_READ | LDF_ASSIGNS);
	return assigned;
}

static BOOL canonicalRepositoryPath(const char *path, char *name, BOOL *available)
{
	/* An offline volume is a valid repository entry. Suppress DOS disk prompts during lookup. */
	struct Process *process = (struct Process *)FindTask(NULL);
	APTR oldWindow = process->pr_WindowPtr;
	process->pr_WindowPtr = (APTR)~0UL;
	BPTR lock = Lock(path, SHARED_LOCK);
	*available = lock != 0;
	BOOL resolved = lock && NameFromLock(lock, name, MAX_PATH_SIZE);
	LONG error = IoErr();
	if (lock)
		UnLock(lock);
	process->pr_WindowPtr = oldWindow;
	if (!resolved)
		SetIoErr(error);
	return resolved;
}

static BOOL anchorRelativeRepository(const char *base, const char *path, char *name)
{
	if (path[0] != ':' && !strcmp(base, PROGDIR))
	{
		memcpy(name, PROGDIR, sizeof(PROGDIR));
		if (strlcat(name, path, MAX_PATH_SIZE) < MAX_PATH_SIZE)
			return TRUE;
		SetIoErr(ERROR_LINE_TOO_LONG);
		return FALSE;
	}

	BOOL available;
	if (!canonicalRepositoryPath(base, name, &available))
		return FALSE;
	if (path[0] == ':')
	{
		/* A leading colon starts at the root of the base drawer's volume. */
		char *colon = strchr(name, ':');
		if (!colon)
		{
			SetIoErr(ERROR_INVALID_COMPONENT_NAME);
			return FALSE;
		}
		colon[1] = '\0';
		path++;
	}
	return AddPart(name, path, MAX_PATH_SIZE);
}

static BOOL addRepository(repos_list **list, const char *input)
{
	char path[MAX_PATH_SIZE];
	int length = strlcpy(path, input, sizeof(path));
	if (length >= MAX_PATH_SIZE || !length || strpbrk(path, "\r\n"))
	{
		SetIoErr(length >= MAX_PATH_SIZE ? ERROR_LINE_TOO_LONG : ERROR_INVALID_COMPONENT_NAME);
		return FALSE;
	}
	if (length > 1 && path[length - 1] == '/')
		path[length - 1] = '\0';
	const char *separator = repositoryVolumeSeparator(path);
	if (separator && repositoryAssign(path, separator))
		return prependRepository(list, path);

	char anchored[MAX_PATH_SIZE], canonical[MAX_PATH_SIZE];
	const char *lookup = path;
	if (path[0] == '/')
	{
		if (!anchorRelativeRepository(PROGDIR, path, anchored))
			return FALSE;
		lookup = anchored;
	}
	BOOL available;
	if (canonicalRepositoryPath(lookup, canonical, &available))
		return prependRepository(list, canonical);
	if (available)
		return FALSE;
	if (separator || path[0] == '/')
		return prependRepository(list, lookup);
	return anchorRelativeRepository("", path, anchored) && prependRepository(list, anchored);
}

static BOOL readRepositories(FILE *file, repos_list **list)
{
	/* Allow a full-length path followed by CRLF. */
	char path[MAX_PATH_SIZE + 1];
	size_t length = 0;
	for (;;)
	{
		int byte = fgetc(file);
		if (byte != '\n' && byte != EOF)
		{
			if (!byte || length == sizeof(path) - 1)
			{
				SetIoErr(byte ? ERROR_LINE_TOO_LONG : ERROR_INVALID_COMPONENT_NAME);
				return FALSE;
			}
			path[length++] = (char)byte;
			continue;
		}
		if (length && path[length - 1] == '\r')
			length--;
		path[length] = '\0';
		if (length)
		{
			/* Keep saved volume and assign names. Anchor old relative entries to the installation. */
			char anchored[MAX_PATH_SIZE];
			const char *stored = path;
			if (!repositoryVolumeSeparator(path))
			{
				if (!anchorRelativeRepository(PROGDIR, path, anchored))
					return FALSE;
				stored = anchored;
			}
			if (!prependRepository(list, stored))
				return FALSE;
		}
		if (byte == EOF)
			return !ferror(file);
		length = 0;
	}
}

static BOOL missingFile(void)
{
	LONG error = IoErr();
	return error == ERROR_OBJECT_NOT_FOUND || error == ERROR_DIR_NOT_FOUND;
}

BOOL loadNativeRepositories(repos_list **list)
{
	FILE *file = fopen(DEFAULT_REPOS_FILE, "rb");
	/* A reset between the two renames leaves the previous file as the live copy. */
	if (!file && missingFile())
		file = fopen(paths.previous, "rb");
	if (!file && !missingFile())
		return FALSE;

	repos_list *loaded = NULL;
	if (file)
	{
		BOOL complete = readRepositories(file, &loaded);
		LONG error = IoErr();
		if (fclose(file) || !complete)
		{
			freeNativeRepositories(loaded);
			if (!complete)
				SetIoErr(error);
			return FALSE;
		}
	}
	freeNativeRepositories(*list);
	*list = loaded;
	return TRUE;
}

static repos_list *reverseRepositories(repos_list *list)
{
	repos_list *first = NULL;
	while (list)
	{
		repos_list *next = list->next;
		list->next = first;
		first = list;
		list = next;
	}
	return first;
}

static BOOL writeRepositories(FILE *file, const void *data)
{
	for (const repos_list *entry = data; entry; entry = entry->next)
		if (fprintf(file, "%s\n", entry->repo) < 0)
			return FALSE;
	return TRUE;
}

static BOOL saveRepositories(repos_list **list)
{
	BPTR writer = Open(writeLock, MODE_NEWFILE);
	if (!writer)
		return FALSE;

	struct ReplacementResult result = {0};
	if (recoverFileReplacement(&paths, &dosReplacementFiles, FALSE, NULL))
	{
		/* Write in display order. The editor holds the list exclusively during Save. */
		*list = reverseRepositories(*list);
		result = replaceFileContents(&paths, &dosReplacementFiles, REPLACEMENT_BACKUP_IF_PRESENT,
			"wb", writeRepositories, *list);
		*list = reverseRepositories(*list);
	}
	if (!result.opened)
		DeleteFile(paths.staged);
	Close(writer);
	DeleteFile(writeLock);
	return result.replaced;
}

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

static BOOL buildRepositoryRows(struct List *rows, repos_list *list)
{
	for (repos_list *entry = list; entry; entry = entry->next)
	{
		struct Node *row = AllocListBrowserNode(1, LBNA_UserData, entry,
			LBNA_Column, 0, LBNCA_CopyText, TRUE, LBNCA_Text, entry->repo, TAG_DONE);
		if (!row)
			return FALSE;
		AddHead(rows, row);
	}
	return TRUE;
}

static BOOL refreshRepositoryRows(struct Window *window, Object *browser,
	struct List *rows, repos_list *list)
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

static BOOL removeSelectedRepository(Object *browser, repos_list **list)
{
	ULONG row = 0, selected = 0;
	GetAttr(LISTBROWSER_SelectedNode, browser, &row);
	if (!row)
		return FALSE;
	GetListBrowserNodeAttrs((struct Node *)row, LBNA_UserData, &selected, TAG_DONE);
	while (*list && *list != (repos_list *)selected)
		list = &(*list)->next;
	if (!*list)
		return FALSE;
	repos_list *entry = *list;
	*list = entry->next;
	free(entry);
	return TRUE;
}

static BOOL runRepositoryEditor(Object *dialog, struct Window *window, Object *browser,
	Object *field, struct List *rows, repos_list **draft)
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
					if (saveRepositories(draft))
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
					changed = addRepository(draft, repositoryInput(field));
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
			if (changed && !refreshRepositoryRows(window, browser, rows, *draft))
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
	repos_list *draft = NULL;
	if (!loadNativeRepositories(&draft))
	{
		repositoryFault(parent, IoErr());
		return FALSE;
	}
	struct List rows;
	NewList(&rows);
	BOOL saved = FALSE;
	if (!buildRepositoryRows(&rows, draft))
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
			saved = runRepositoryEditor(dialog, window, browser, field, &rows, &draft);
		else
			repositoryMessage(parent, GetMBString(MSG_NotEnoughMemory));
		if (dialog)
			DisposeObject(dialog);
		if (blocked)
			EndRequest(&blocker, parent);
	}
	FreeListBrowserList(&rows);
	if (saved)
	{
		freeNativeRepositories(*list);
		*list = draft;
	}
	else
		freeNativeRepositories(draft);
	return saved;
}
