#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dos/dosextens.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "library_games.h"
#include "repository_draft.h"
#include "text_utilities.h"

#undef malloc
void *malloc(size_t);

static int allocationsBeforeFailure = -1;
static LONG dosError;
static unsigned int drawerLocks;
static struct Process process = { .pr_WindowPtr = &process };
static const struct {
	const char *path, *name;
} drawers[] = {
	{ "PROGDIR:", "Install:Tools/WHD Launcher" },
	{ "", "Work:Current" },
	{ "Games", "Work:Current/Games" },
	{ ":Games", "Work:Games" },
	{ "PROGDIR:/Games", "Install:Tools/Games" },
	{ "PROGDIR:Games", "Install:Tools/WHD Launcher/Games" },
	{ "Shelf:ready", "Shelf:Ready" },
	{ "Shelf:Ready", "Shelf:Ready" },
	{ "Shelf:broken", NULL },
	{ "Broken", NULL },
	{ "Shelf:File", "Shelf:File" },
};

LONG IoErr(void) { return dosError; }

LONG SetIoErr(LONG error)
{
	LONG old = dosError;
	dosError = error;
	return old;
}

struct Task *FindTask(const char *name)
{
	assert(!name);
	return (struct Task *)&process;
}

BPTR Lock(const char *path, LONG mode)
{
	assert(mode == SHARED_LOCK);
	drawerLocks++;

	assert(process.pr_WindowPtr == (APTR)~0UL);
	for (size_t i = 0; i < sizeof(drawers) / sizeof(drawers[0]); i++)
		if (!strcmp(path, drawers[i].path))
			return (BPTR)i + 2;
	SetIoErr(ERROR_OBJECT_NOT_FOUND);
	return 0;
}

void UnLock(BPTR lock)
{
	assert(lock > 0);
	if (lock > 1)
		assert(process.pr_WindowPtr == (APTR)~0UL);
	SetIoErr(0);
}

BOOL NameFromLock(BPTR lock, char *name, LONG size)
{
	assert(lock >= 2 && (size_t)(lock - 2) < sizeof(drawers) / sizeof(drawers[0]));
	assert(process.pr_WindowPtr == (APTR)~0UL);
	const char *canonical = drawers[lock - 2].name;
	if (canonical)
		return copyText(name, canonical, size) < size;
	SetIoErr(ERROR_OBJECT_IN_USE);
	return FALSE;
}

void *AllocDosObject(ULONG kind, void *tags)
{
	assert(kind == DOS_FIB && !tags);
	return calloc(1, sizeof(struct FileInfoBlock));
}

void FreeDosObject(ULONG kind, void *info)
{
	assert(kind == DOS_FIB && info);
	free(info);
}

BOOL Examine(BPTR lock, struct FileInfoBlock *info)
{
	assert(lock >= 2 && (size_t)(lock - 2) < sizeof(drawers) / sizeof(drawers[0]));
	assert(process.pr_WindowPtr == (APTR)~0UL);
	const char *path = drawers[lock - 2].name;
	if (!path)
		return FALSE;
	info->fib_DirEntryType = strcmp(path, "Shelf:File") ? ST_USERDIR : ST_FILE;
	return TRUE;
}

BOOL AddPart(char *path, const char *part, LONG size)
{
	size_t length = strlen(path);
	if (length && path[length - 1] != ':' && appendText(path, "/", size) >= size)
	{
		SetIoErr(ERROR_LINE_TOO_LONG);
		return FALSE;
	}
	if (appendText(path, part, size) < size)
		return TRUE;
	SetIoErr(ERROR_LINE_TOO_LONG);
	return FALSE;
}

void *repositoryTestMalloc(size_t size)
{
	if (allocationsBeforeFailure == 0)
		return NULL;
	if (allocationsBeforeFailure > 0)
		allocationsBeforeFailure--;
	return malloc(size);
}

static const struct RepositoryDirectory *draftAt(const struct RepositoryDraft *draft, size_t index)
{
	const struct RepositoryDirectory *entry = draft->first;
	while (entry && index)
	{
		entry = entry->next;
		index--;
	}
	return entry;
}

static void assertDraft(const struct RepositoryDraft *draft, const char *const paths[], size_t count)
{
	for (size_t i = 0; i < count; i++)
	{
		const struct RepositoryDirectory *entry = draftAt(draft, i);
		assert(entry && !strcmp(entry->path, paths[i]));
	}
	assert(!draftAt(draft, count));
}

static void checkOrderAndPaths(void)
{
	struct RepositoryDirectory last = { .path = "Shelf:Ready", .resolved = "Canonical:Games" };
	struct RepositoryDirectory second = { .next = &last, .path = "Gone:Games", .resolved = "Old:Games" };
	struct RepositoryDirectory first = { .next = &second, .path = "Shelf:Ready" };
	struct RepositoryDraft draft = {0};
	/* Copying saved paths must leave the DOS error and requester state alone. */
	SetIoErr(ERROR_OBJECT_IN_USE);
	unsigned int locks = drawerLocks;
	assert(openRepositoryDraft(&draft, &first));
	assert(IoErr() == ERROR_OBJECT_IN_USE && process.pr_WindowPtr == &process && drawerLocks == locks);
	assertDraft(&draft, (const char *const[]){"Shelf:Ready", "Gone:Games", "Shelf:Ready"}, 3);
	assert(!strcmp(draftAt(&draft, 1)->resolved, "Old:Games"));
	assert(!strcmp(draftAt(&draft, 2)->resolved, "Canonical:Games"));

	const struct RepositoryDirectory *firstDuplicate = draftAt(&draft, 0);
	const struct RepositoryDirectory *lastDuplicate = draftAt(&draft, 2);
	assert(firstDuplicate != &first && lastDuplicate != &last && firstDuplicate != lastDuplicate);
	assert(!removeRepositoryDraftEntry(&draft, &first));
	assert(removeRepositoryDraftEntry(&draft, firstDuplicate) && draftAt(&draft, 1) == lastDuplicate);
	assert(addRepositoryDraftEntry(&draft, "Shelf:ready/")); /* Same input as the drawer picker. */
	const struct RepositoryDirectory *unverified = addRepositoryDraftEntry(&draft, "Shelf:broken");
	assert(unverified && drawerLocks == locks && removeRepositoryDraftEntry(&draft, unverified));
	assert(addRepositoryDraftEntry(&draft, "Games"));
	assert(addRepositoryDraftEntry(&draft, "Unlisted"));
	assert(addRepositoryDraftEntry(&draft, ":Games"));
	assert(addRepositoryDraftEntry(&draft, "/Games"));
	assert(addRepositoryDraftEntry(&draft, "/Missing/"));
	assert(addRepositoryDraftEntry(&draft, "GamesAssign:AsTyped/"));
	assert(addRepositoryDraftEntry(&draft, "progdir:Kept"));
	assert(addRepositoryDraftEntry(&draft, "Gone:New/"));
	assert(!addRepositoryDraftEntry(&draft, "Broken") && IoErr() == ERROR_OBJECT_IN_USE);
	assert(!addRepositoryDraftEntry(&draft, "bad\rname") && IoErr() == ERROR_INVALID_COMPONENT_NAME);
	assert(!addRepositoryDraftEntry(&draft, "") && IoErr() == ERROR_INVALID_COMPONENT_NAME);
	assert(process.pr_WindowPtr == &process);
	const char *const edited[] = {
		"Gone:Games", "Shelf:Ready", "Shelf:ready", "Work:Current/Games",
		"Work:Current/Unlisted", "Work:Games", "Install:Tools/Games", "PROGDIR:/Missing",
		"GamesAssign:AsTyped", "progdir:Kept", "Gone:New",
	};
	assertDraft(&draft, edited, sizeof(edited) / sizeof(*edited));

	char path[GAME_PATH_CAPACITY + 1];
	memset(path, 'x', sizeof(path));
	memcpy(path, "Gone:", 5);
	path[GAME_PATH_CAPACITY - 1] = '\0';
	assert(addRepositoryDraftEntry(&draft, path));
	path[GAME_PATH_CAPACITY - 1] = 'x';
	path[GAME_PATH_CAPACITY] = '\0';
	assert(!addRepositoryDraftEntry(&draft, path) && IoErr() == ERROR_LINE_TOO_LONG);

	struct RepositoryDirectory *original = draft.first;
	allocationsBeforeFailure = 1;
	assert(!openRepositoryDraft(&draft, &first) && IoErr() == ERROR_NO_FREE_STORE);
	assert(draft.first == original);
	allocationsBeforeFailure = 0;
	assert(!addRepositoryDraftEntry(&draft, "Gone:Allocation") && IoErr() == ERROR_NO_FREE_STORE);
	allocationsBeforeFailure = -1;
	discardRepositoryDraft(&draft);
	assert(!draft.first && first.next == &second && second.next == &last);
	puts("PASS: ordered draft copy, canonical coverage, independent duplicates, typed paths, allocation failure and cancel");
}

static void checkAcceptDraft(void)
{
	struct RepositoryDraft draft = {0};
	assert(openRepositoryDraft(&draft, NULL) && !repositoryDraftCanAccept(&draft));
	const struct RepositoryDirectory *added = addRepositoryDraftEntry(&draft, "Gone:Temporary");
	assert(added && repositoryDraftCanAccept(&draft));
	assert(removeRepositoryDraftEntry(&draft, added) && !repositoryDraftCanAccept(&draft));

	const struct RepositoryDirectory saved = { .path = "Gone:Saved" };
	assert(openRepositoryDraft(&draft, &saved) && repositoryDraftCanAccept(&draft));
	assert(removeRepositoryDraftEntry(&draft, draft.first));
	assert(!draft.first && repositoryDraftCanAccept(&draft));
	discardRepositoryDraft(&draft);
	puts("PASS: initial empty, nonempty, and accepted empty after clearing saved drawers");
}

static void checkDrawerAvailability(void)
{
	assert(repositoryDrawerAvailable("Shelf:Ready"));
	assert(!repositoryDrawerAvailable("Shelf:File"));
	assert(!repositoryDrawerAvailable("Shelf:broken"));
	assert(!repositoryDrawerAvailable("Gone:Games"));
	assert(process.pr_WindowPtr == &process);
	puts("PASS: drawer availability checks without DOS requesters");
}

int main(void)
{
	checkDrawerAvailability();
	checkAcceptDraft();
	checkOrderAndPaths();
	return 0;
}
