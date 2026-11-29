#include "formatText.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dos/dosextens.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "fileReplacement.h"
#include "repositoryDraft.h"
#include "strfuncs.h"

static const char programDrawer[] = "PROGDIR:";

static const struct ReplacementPaths paths = {
	REPOSITORY_PREFS_PATH, REPOSITORY_PREFS_PATH ".previous", REPOSITORY_PREFS_PATH ".next",
};
static const char writeLock[] = REPOSITORY_PREFS_PATH ".lock";

void freeNativeRepositories(struct RepositoryDirectory *list)
{
	while (list)
	{
		struct RepositoryDirectory *next = list->next;
		free(list);
		list = next;
	}
}

static struct RepositoryDirectory *newRepositoryEntry(const char *path)
{
	size_t length = strlen(path);
	if (!length || length >= GAME_PATH_CAPACITY || strpbrk(path, "\r\n"))
	{
		SetIoErr(length >= GAME_PATH_CAPACITY ? ERROR_LINE_TOO_LONG : ERROR_INVALID_COMPONENT_NAME);
		return NULL;
	}
	struct RepositoryDirectory *entry = malloc(sizeof(*entry));
	if (!entry)
	{
		SetIoErr(ERROR_NO_FREE_STORE);
		return NULL;
	}
	memcpy(entry->path, path, length + 1);
	entry->next = NULL;
	return entry;
}

static const char *repositoryVolumeSeparator(const char *path)
{
	const char *colon = strchr(path, ':');
	const char *slash = strchr(path, '/');
	return colon && colon != path && (!slash || colon < slash) ? colon : NULL;
}

static BOOL repositoryAssign(const char *path, const char *separator)
{
	char name[GAME_PATH_CAPACITY];
	size_t length = separator - path;
	memcpy(name, path, length);
	name[length] = '\0';
	if (length == sizeof(programDrawer) - 2 && findTextIgnoringCase(name, "PROGDIR") == name)
		return TRUE;

	struct DosList *list = LockDosList(LDF_READ | LDF_ASSIGNS);
	if (!list)
		return FALSE;
	BOOL assigned = FindDosEntry(list, name, LDF_ASSIGNS) != NULL;
	UnLockDosList(LDF_READ | LDF_ASSIGNS);
	return assigned;
}

static BOOL probeRepositoryPath(const char *path, char *name,
	struct FileInfoBlock *info, BOOL *available)
{
	/* An offline volume is a valid repository entry. Suppress DOS disk prompts during lookup. */
	struct Process *process = (struct Process *)FindTask(NULL);
	APTR oldWindow = process->pr_WindowPtr;
	process->pr_WindowPtr = (APTR)~0UL;
	BPTR lock = Lock(path, SHARED_LOCK);
	*available = lock != 0;
	BOOL resolved = lock && (info ? Examine(lock, info) : NameFromLock(lock, name, GAME_PATH_CAPACITY));
	LONG error = IoErr();
	if (lock)
		UnLock(lock);
	process->pr_WindowPtr = oldWindow;
	if (!resolved)
		SetIoErr(error);
	return resolved;
}

BOOL repositoryDrawerAvailable(const char *path)
{
	struct FileInfoBlock *info = AllocDosObject(DOS_FIB, NULL);
	if (!info)
		return FALSE;
	BOOL locked;
	BOOL available = probeRepositoryPath(path, NULL, info, &locked) && info->fib_DirEntryType > 0;
	FreeDosObject(DOS_FIB, info);
	return available;
}

static BOOL anchorRelativeRepository(const char *base, const char *path, char *name)
{
	if (path[0] != ':' && !strcmp(base, programDrawer))
	{
		memcpy(name, programDrawer, sizeof(programDrawer));
		if (strlcat(name, path, GAME_PATH_CAPACITY) < GAME_PATH_CAPACITY)
			return TRUE;
		SetIoErr(ERROR_LINE_TOO_LONG);
		return FALSE;
	}

	BOOL available;
	if (!probeRepositoryPath(base, name, NULL, &available))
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
	return AddPart(name, path, GAME_PATH_CAPACITY);
}

static struct RepositoryDirectory *typedRepositoryEntry(const char *input)
{
	char path[GAME_PATH_CAPACITY];
	int length = strlcpy(path, input, sizeof(path));
	if (length >= GAME_PATH_CAPACITY || !length || strpbrk(path, "\r\n"))
	{
		SetIoErr(length >= GAME_PATH_CAPACITY ? ERROR_LINE_TOO_LONG : ERROR_INVALID_COMPONENT_NAME);
		return NULL;
	}
	if (length > 1 && path[length - 1] == '/')
		path[length - 1] = '\0';
	const char *separator = repositoryVolumeSeparator(path);
	if (separator && repositoryAssign(path, separator))
		return newRepositoryEntry(path);

	char anchored[GAME_PATH_CAPACITY], canonical[GAME_PATH_CAPACITY];
	const char *lookup = path;
	if (path[0] == '/')
	{
		if (!anchorRelativeRepository(programDrawer, path, anchored))
			return NULL;
		lookup = anchored;
	}
	BOOL available;
	if (probeRepositoryPath(lookup, canonical, NULL, &available))
		return newRepositoryEntry(canonical);
	if (available)
		return NULL;
	if (separator || path[0] == '/')
		return newRepositoryEntry(lookup);
	if (!anchorRelativeRepository("", path, anchored))
		return NULL;
	return newRepositoryEntry(anchored);
}

const struct RepositoryDirectory *addRepositoryDraftEntry(struct RepositoryDraft *draft, const char *input)
{
	struct RepositoryDirectory *entry = typedRepositoryEntry(input);
	if (!entry)
		return NULL;

	struct RepositoryDirectory **last = &draft->first;
	while (*last)
		last = &(*last)->next;
	*last = entry;
	return entry;
}

BOOL removeRepositoryDraftEntry(struct RepositoryDraft *draft, const struct RepositoryDirectory *selected)
{
	struct RepositoryDirectory **link = &draft->first;
	while (*link && *link != selected)
		link = &(*link)->next;
	if (!*link)
		return FALSE;

	struct RepositoryDirectory *entry = *link;
	*link = entry->next;
	free(entry);
	return TRUE;
}

static BOOL readRepositories(FILE *file, struct RepositoryDirectory **list)
{
	/* Allow a full-length path followed by CRLF. */
	char path[GAME_PATH_CAPACITY + 1];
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
			char anchored[GAME_PATH_CAPACITY];
			const char *stored = path;
			if (!repositoryVolumeSeparator(path))
			{
				if (!anchorRelativeRepository(programDrawer, path, anchored))
					return FALSE;
				stored = anchored;
			}
			struct RepositoryDirectory *entry = newRepositoryEntry(stored);
			if (!entry)
				return FALSE;
			*list = entry;
			list = &entry->next;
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

static BOOL loadRepositoryFile(struct RepositoryDirectory **list)
{
	FILE *file = fopen(REPOSITORY_PREFS_PATH, "rb");
	/* A reset between the two renames leaves the previous file as the live copy. */
	if (!file && missingFile())
		file = fopen(paths.previous, "rb");
	if (!file && !missingFile())
		return FALSE;

	struct RepositoryDirectory *loaded = NULL;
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

static struct RepositoryDirectory *reverseRepositories(struct RepositoryDirectory *list)
{
	struct RepositoryDirectory *first = NULL;
	while (list)
	{
		struct RepositoryDirectory *next = list->next;
		list->next = first;
		first = list;
		list = next;
	}
	return first;
}

BOOL loadNativeRepositories(struct RepositoryDirectory **list)
{
	if (!loadRepositoryFile(list))
		return FALSE;
	*list = reverseRepositories(*list);
	return TRUE;
}

BOOL openRepositoryDraft(struct RepositoryDraft *draft)
{
	return loadRepositoryFile(&draft->first);
}

void discardRepositoryDraft(struct RepositoryDraft *draft)
{
	freeNativeRepositories(draft->first);
	draft->first = NULL;
}

static BOOL writeRepositories(FILE *file, const void *data)
{
	for (const struct RepositoryDirectory *entry = data; entry; entry = entry->next)
		if (formatFile(file, "%s\n", entry->path) < 0)
			return FALSE;
	return TRUE;
}

BOOL saveRepositoryDraft(struct RepositoryDraft *draft, struct RepositoryDirectory **active)
{
	BPTR writer = Open(writeLock, MODE_NEWFILE);
	if (!writer)
		return FALSE;

	struct ReplacementResult result = {0};
	if (recoverFileReplacement(&paths, &dosReplacementFiles, FALSE, NULL))
		result = replaceFileContents(&paths, &dosReplacementFiles, REPLACEMENT_BACKUP_IF_PRESENT,
			"wb", writeRepositories, draft->first);
	if (!result.opened)
		DeleteFile(paths.staged);
	Close(writer);
	DeleteFile(writeLock);
	if (!result.replaced)
		return FALSE;

	freeNativeRepositories(*active);
	*active = reverseRepositories(draft->first);
	draft->first = NULL;
	return TRUE;
}
