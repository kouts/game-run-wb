#include <stdlib.h>
#include <string.h>

#include <dos/dosextens.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "repository_draft.h"
#include "text_utilities.h"

static const char programDrawer[] = "PROGDIR:";

static BOOL validRepositoryPath(const char *path, size_t length)
{
	if (length && length < GAME_PATH_CAPACITY && !strpbrk(path, "\r\n"))
		return TRUE;
	SetIoErr(length >= GAME_PATH_CAPACITY ? ERROR_LINE_TOO_LONG : ERROR_INVALID_COMPONENT_NAME);
	return FALSE;
}

static struct RepositoryDirectory *newRepositoryEntry(const char *path)
{
	size_t length = strlen(path);
	if (!validRepositoryPath(path, length))
		return NULL;
	struct RepositoryDirectory *entry = malloc(sizeof(*entry));
	if (!entry)
	{
		SetIoErr(ERROR_NO_FREE_STORE);
		return NULL;
	}
	memcpy(entry->path, path, length + 1);
	entry->next = NULL;
	entry->resolved[0] = '\0';
	return entry;
}

static const char *repositoryVolumeSeparator(const char *path)
{
	const char *colon = strchr(path, ':');
	const char *slash = strchr(path, '/');
	return colon && colon != path && (!slash || colon < slash) ? colon : NULL;
}

APTR setRequesterWindow(APTR window)
{
	struct Process *process = (struct Process *)FindTask(NULL);
	APTR previous = process->pr_WindowPtr;
	process->pr_WindowPtr = window;
	return previous;
}

LONG lockedEntryType(BPTR lock)
{
	LONG type = 0;
	struct FileInfoBlock *info = AllocDosObject(DOS_FIB, NULL);
	if (info)
	{
		if (Examine(lock, info))
			type = info->fib_DirEntryType;
		FreeDosObject(DOS_FIB, info);
	}
	return type;
}

/* Resolve the path to its full name, or with no name only check that it is a drawer. */
static BOOL probeRepositoryPath(const char *path, char *name, BOOL *available)
{
	/* An offline volume is a valid repository entry. Suppress DOS disk prompts during lookup. */
	APTR oldWindow = setRequesterWindow(NO_REQUESTERS);
	BPTR lock = Lock(path, SHARED_LOCK);
	*available = lock != 0;
	BOOL resolved = lock && (name ? NameFromLock(lock, name, GAME_PATH_CAPACITY) : lockedEntryType(lock) > 0);
	LONG error = IoErr();
	if (lock)
		UnLock(lock);
	setRequesterWindow(oldWindow);
	if (!resolved)
		SetIoErr(error);
	return resolved;
}

BOOL repositoryDrawerAvailable(const char *path)
{
	BOOL available;
	return probeRepositoryPath(path, NULL, &available);
}

static BOOL anchorRelativeRepository(const char *base, const char *path, char *name)
{
	if (path[0] != ':' && !strcmp(base, programDrawer))
	{
		memcpy(name, programDrawer, sizeof(programDrawer));
		if (appendText(name, path, GAME_PATH_CAPACITY) < GAME_PATH_CAPACITY)
			return TRUE;
		SetIoErr(ERROR_LINE_TOO_LONG);
		return FALSE;
	}

	BOOL available;
	if (!probeRepositoryPath(base, name, &available))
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
	int length = copyText(path, input, sizeof(path));
	if (!validRepositoryPath(path, length))
		return NULL;
	if (length > 1 && path[length - 1] == '/')
		path[length - 1] = '\0';
	if (repositoryVolumeSeparator(path))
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
	if (probeRepositoryPath(lookup, canonical, &available))
		return newRepositoryEntry(canonical);
	if (available)
		return NULL;
	if (path[0] == '/')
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
	draft->changed = TRUE;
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
	draft->changed = TRUE;
	return TRUE;
}

BOOL openRepositoryDraft(struct RepositoryDraft *draft, const struct RepositoryDirectory *saved)
{
	struct RepositoryDirectory *copy = NULL;
	struct RepositoryDirectory **tail = &copy;
	for (const struct RepositoryDirectory *repo = saved; repo; repo = repo->next)
	{
		struct RepositoryDirectory *entry = malloc(sizeof(*entry));
		if (!entry)
		{
			freeNativeRepositories(copy);
			SetIoErr(ERROR_NO_FREE_STORE);
			return FALSE;
		}
		memcpy(entry, repo, sizeof(*entry));
		entry->next = NULL;
		*tail = entry;
		tail = &entry->next;
	}
	freeNativeRepositories(draft->first);
	*draft = (struct RepositoryDraft){ .first = copy, .hadLocations = copy != NULL };
	return TRUE;
}

BOOL repositoryDraftCanAccept(const struct RepositoryDraft *draft)
{
	return draft->first || draft->hadLocations;
}

void discardRepositoryDraft(struct RepositoryDraft *draft)
{
	freeNativeRepositories(draft->first);
	*draft = (struct RepositoryDraft){0};
}
