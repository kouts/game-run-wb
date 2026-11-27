#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <dos/dosextens.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "libraryGames.h"
#include "repositoryDraft.h"
#include "strfuncs.h"

#undef fopen
#undef fprintf
#undef fflush
#undef malloc
FILE *fopen(const char *, const char *);
int fprintf(FILE *, const char *, ...);
int fflush(FILE *);
void *malloc(size_t);

#define REPOSITORY_FIXTURE_PATH "PROGDIR:repos.prefs"

static const char current[] = REPOSITORY_FIXTURE_PATH;
static const char previous[] = REPOSITORY_FIXTURE_PATH ".previous";
static const char staged[] = REPOSITORY_FIXTURE_PATH ".next";
static const char writeLock[] = REPOSITORY_FIXTURE_PATH ".lock";

enum SaveFault { SAVE_OK, STAGE_OPEN, STAGE_WRITE, STAGE_FLUSH, PROMOTION, ROLLBACK };
static enum SaveFault saveFault;
static BOOL busyWriter;
static int allocationsBeforeFailure = -1;
static LONG dosError;
static struct Process process = { .pr_WindowPtr = &process };
static const struct {
	const char *path, *name;
} drawers[] = {
	{ "PROGDIR:", "Install:Tools/GameLaunch" },
	{ "", "Work:Current" },
	{ "Games", "Work:Current/Games" },
	{ ":Games", "Work:Games" },
	{ "PROGDIR:/Games", "Install:Tools/Games" },
	{ "PROGDIR:Games", "Install:Tools/GameLaunch/Games" },
	{ "Shelf:ready", "Shelf:Ready" },
	{ "Shelf:Ready", "Shelf:Ready" },
	{ "Shelf:broken", NULL },
	{ "Shelf:File", "Shelf:File" },
};

LONG IoErr(void) { return dosError; }

LONG SetIoErr(LONG error)
{
	LONG old = dosError;
	dosError = error;
	return old;
}

static void fileError(void)
{
	SetIoErr(errno == ENOENT ? ERROR_OBJECT_NOT_FOUND : ERROR_OBJECT_IN_USE);
}

struct Task *FindTask(const char *name)
{
	assert(!name);
	return (struct Task *)&process;
}

BPTR Lock(const char *path, LONG mode)
{
	assert(mode == SHARED_LOCK);
	if (!strncmp(path, current, sizeof(current) - 1))
	{
		struct stat info;
		if (stat(path, &info) == 0)
			return 1;
		fileError();
		return 0;
	}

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
		return strlcpy(name, canonical, size) < size;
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
	if (length && path[length - 1] != ':' && strlcat(path, "/", size) >= size)
	{
		SetIoErr(ERROR_LINE_TOO_LONG);
		return FALSE;
	}
	if (strlcat(path, part, size) < size)
		return TRUE;
	SetIoErr(ERROR_LINE_TOO_LONG);
	return FALSE;
}

static struct DosList assigns;

struct DosList *LockDosList(ULONG flags)
{
	assert(flags == (LDF_READ | LDF_ASSIGNS));
	return &assigns;
}

struct DosList *FindDosEntry(const struct DosList *list, const char *name, ULONG flags)
{
	assert(list == &assigns && flags == LDF_ASSIGNS);
	return !strcmp(name, "GamesAssign") ? &assigns : NULL;
}

void UnLockDosList(ULONG flags)
{
	assert(flags == (LDF_READ | LDF_ASSIGNS));
}

BPTR Open(const char *path, LONG mode)
{
	assert(!strcmp(path, writeLock) && mode == MODE_NEWFILE);
	if (busyWriter)
	{
		SetIoErr(ERROR_OBJECT_IN_USE);
		return 0;
	}
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
	assert(fd >= 0);
	return fd + 1;
}

BOOL Close(BPTR handle)
{
	assert(close(handle - 1) == 0);
	return TRUE;
}

BOOL Rename(const char *source, const char *target)
{
	if ((saveFault >= PROMOTION && !strcmp(source, staged)) ||
		(saveFault == ROLLBACK && !strcmp(source, previous)))
	{
		SetIoErr(ERROR_OBJECT_IN_USE);
		return FALSE;
	}
	if (rename(source, target) == 0)
		return TRUE;
	fileError();
	return FALSE;
}

BOOL DeleteFile(const char *path)
{
	if (unlink(path) == 0)
		return TRUE;
	fileError();
	return FALSE;
}

FILE *repositoryTestOpen(const char *path, const char *mode)
{
	if (saveFault == STAGE_OPEN && !strcmp(path, staged))
	{
		SetIoErr(ERROR_OBJECT_IN_USE);
		return NULL;
	}
	FILE *file = fopen(path, mode);
	if (!file)
		fileError();
	return file;
}

int repositoryTestPrint(FILE *file, const char *format, ...)
{
	if (saveFault == STAGE_WRITE)
		return -1;
	va_list arguments;
	va_start(arguments, format);
	int result = vfprintf(file, format, arguments);
	va_end(arguments);
	return result;
}

int repositoryTestFlush(FILE *file)
{
	if (saveFault == STAGE_FLUSH)
	{
		/* Force an actual stream error, then reproduce VBCC's successful return. */
		assert(close(fileno(file)) == 0 && fflush(file) == EOF && ferror(file));
		return 0;
	}
	return fflush(file);
}

void *repositoryTestMalloc(size_t size)
{
	if (allocationsBeforeFailure == 0)
		return NULL;
	if (allocationsBeforeFailure > 0)
		allocationsBeforeFailure--;
	return malloc(size);
}

static void writeBytes(const char *path, const char *bytes, size_t size)
{
	FILE *file = fopen(path, "wb");
	assert(file && fwrite(bytes, 1, size, file) == size && fclose(file) == 0);
}

static void writeFile(const char *path, const char *contents)
{
	writeBytes(path, contents, strlen(contents));
}

static void assertBytes(const char *path, const char *bytes, size_t size)
{
	char actual[1024];
	FILE *file = fopen(path, "rb");
	assert(file && size < sizeof(actual));
	assert(fread(actual, 1, sizeof(actual), file) == size && feof(file));
	assert(fclose(file) == 0 && !memcmp(bytes, actual, size));
}

static void assertFile(const char *path, const char *contents)
{
	assertBytes(path, contents, strlen(contents));
}

static void assertMissing(const char *path)
{
	assert(access(path, F_OK) == -1 && errno == ENOENT);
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

static void assertActive(const struct RepositoryDirectory *list, const char *const display[], size_t count)
{
	while (count)
	{
		assert(list && !strcmp(list->path, display[--count]));
		list = list->next;
	}
	assert(!list);
}

static void checkOrderAndPaths(void)
{
	static const char fixture[] =
		"Shelf:Ready\r\n\r\nGone:Games/\r\nGames\n/Games\n:Games\n"
		"GamesAssign:Original/\nShelf:Ready";
	static const char *const original[] = {
		"Shelf:Ready", "Gone:Games/", "PROGDIR:Games", "PROGDIR:/Games",
		"Install:Games", "GamesAssign:Original/", "Shelf:Ready",
	};
	static const char *const edited[] = {
		"Gone:Games/", "PROGDIR:Games", "PROGDIR:/Games", "Install:Games",
		"GamesAssign:Original/", "Shelf:Ready", "Shelf:Ready", "Work:Current/Games",
		"Work:Current/Unlisted", "Work:Games", "Install:Tools/Games", "PROGDIR:/Missing",
		"GamesAssign:AsTyped", "progdir:Kept", "Gone:New",
	};
	struct RepositoryDirectory *active = NULL;
	struct RepositoryDraft draft = {0};
	writeFile(current, fixture);
	assert(loadNativeRepositories(&active));
	struct RepositoryDirectory *oldActive = active;
	assertActive(active, original, sizeof(original) / sizeof(*original));
	assert(openRepositoryDraft(&draft));
	assertDraft(&draft, original, sizeof(original) / sizeof(*original));
	const struct RepositoryDirectory *firstDuplicate = draftAt(&draft, 0);
	const struct RepositoryDirectory *lastDuplicate = draftAt(&draft, 6);
	assert(firstDuplicate != lastDuplicate && !strcmp(firstDuplicate->path, lastDuplicate->path));
	assert(!removeRepositoryDraftEntry(&draft, oldActive));
	assert(removeRepositoryDraftEntry(&draft, firstDuplicate));
	assert(draftAt(&draft, 5) == lastDuplicate);
	assert(addRepositoryDraftEntry(&draft, "Shelf:ready/")); /* Drawer picker text uses the same Add action. */
	assert(addRepositoryDraftEntry(&draft, "Games"));
	assert(addRepositoryDraftEntry(&draft, "Unlisted"));
	assert(addRepositoryDraftEntry(&draft, ":Games"));
	assert(addRepositoryDraftEntry(&draft, "/Games"));
	assert(addRepositoryDraftEntry(&draft, "/Missing/"));
	assert(addRepositoryDraftEntry(&draft, "GamesAssign:AsTyped/"));
	assert(addRepositoryDraftEntry(&draft, "progdir:Kept"));
	assert(addRepositoryDraftEntry(&draft, "Gone:New/"));
	assert(!addRepositoryDraftEntry(&draft, "Shelf:broken") && IoErr() == ERROR_OBJECT_IN_USE);
	assert(!addRepositoryDraftEntry(&draft, "bad\rname") && IoErr() == ERROR_INVALID_COMPONENT_NAME);
	assert(!addRepositoryDraftEntry(&draft, "") && IoErr() == ERROR_INVALID_COMPONENT_NAME);
	assert(process.pr_WindowPtr == &process);
	allocationsBeforeFailure = 0;
	assert(!addRepositoryDraftEntry(&draft, "Gone:Allocation") && IoErr() == ERROR_NO_FREE_STORE);
	allocationsBeforeFailure = -1;
	assertDraft(&draft, edited, sizeof(edited) / sizeof(*edited));
	assert(active == oldActive);
	assertFile(current, fixture);
	const struct RepositoryDirectory *lastAdded = draftAt(&draft, sizeof(edited) / sizeof(*edited) - 1);
	assert(saveRepositoryDraft(&draft, &active));
	assert(active == lastAdded && !draftAt(&draft, 0));
	assertActive(active, edited, sizeof(edited) / sizeof(*edited));
	assertFile(current, "Gone:Games/\nPROGDIR:Games\nPROGDIR:/Games\nInstall:Games\n"
		"GamesAssign:Original/\nShelf:Ready\nShelf:Ready\nWork:Current/Games\n"
		"Work:Current/Unlisted\nWork:Games\nInstall:Tools/Games\nPROGDIR:/Missing\nGamesAssign:AsTyped\n"
		"progdir:Kept\nGone:New\n");
	assertMissing(previous);
	discardRepositoryDraft(&draft);
	freeNativeRepositories(active);
	puts("PASS: saved paths, typed and picker paths, duplicate identity, file/display order and reverse active order");
}

static void checkLoadAndDiscard(void)
{
	struct RepositoryDraft draft = {0};
	struct RepositoryDirectory *active = NULL;
	writeFile(current, "Gone:Active\n");
	assert(loadNativeRepositories(&active));
	struct RepositoryDirectory *oldActive = active;
	static const char external[] = "Shelf:Ready\r\nGone:Other";
	writeFile(current, external);
	allocationsBeforeFailure = 1;
	assert(!openRepositoryDraft(&draft) && IoErr() == ERROR_NO_FREE_STORE);
	assert(!draftAt(&draft, 0) && active == oldActive);
	assertFile(current, external);
	allocationsBeforeFailure = -1;
	assert(openRepositoryDraft(&draft));
	assert(!strcmp(draftAt(&draft, 0)->path, "Shelf:Ready"));
	assert(addRepositoryDraftEntry(&draft, "Gone:Discard"));
	assert(removeRepositoryDraftEntry(&draft, draftAt(&draft, 0)));
	discardRepositoryDraft(&draft);
	assert(!draftAt(&draft, 0) && active == oldActive && !strcmp(active->path, "Gone:Active"));
	assertFile(current, external);

	assert(openRepositoryDraft(&draft) && saveRepositoryDraft(&draft, &active));
	assertFile(current, "Shelf:Ready\nGone:Other\n");
	assertActive(active, (const char *const[]){"Shelf:Ready", "Gone:Other"}, 2);

	char line[GAME_PATH_CAPACITY + 2];
	memset(line, 'x', sizeof(line));
	memcpy(line, "Gone:", 5);
	line[GAME_PATH_CAPACITY - 1] = '\r';
	line[GAME_PATH_CAPACITY] = '\n';
	writeBytes(current, line, GAME_PATH_CAPACITY + 1);
	assert(openRepositoryDraft(&draft));
	assert(strlen(draftAt(&draft, 0)->path) == GAME_PATH_CAPACITY - 1);
	line[GAME_PATH_CAPACITY - 1] = '\0';
	assert(addRepositoryDraftEntry(&draft, line));
	assert(removeRepositoryDraftEntry(&draft, draftAt(&draft, 1)));
	line[GAME_PATH_CAPACITY - 1] = 'x';
	line[GAME_PATH_CAPACITY] = '\0';
	assert(!addRepositoryDraftEntry(&draft, line) && IoErr() == ERROR_LINE_TOO_LONG);
	assert(saveRepositoryDraft(&draft, &active));
	line[GAME_PATH_CAPACITY - 1] = '\n';
	assertBytes(current, line, GAME_PATH_CAPACITY);
	oldActive = active;

	line[GAME_PATH_CAPACITY - 1] = 'x';
	line[GAME_PATH_CAPACITY] = '\n';
	writeBytes(current, line, GAME_PATH_CAPACITY + 1);
	assert(!loadNativeRepositories(&active) && IoErr() == ERROR_LINE_TOO_LONG && active == oldActive);
	assert(!openRepositoryDraft(&draft) && IoErr() == ERROR_LINE_TOO_LONG && !draftAt(&draft, 0));
	assertBytes(current, line, GAME_PATH_CAPACITY + 1);

	static const char nul[] = "Shelf:Ready\nGone:\0bad\n";
	writeBytes(current, nul, sizeof(nul) - 1);
	writeFile(previous, "Gone:Backup\n");
	assert(!openRepositoryDraft(&draft) && IoErr() == ERROR_INVALID_COMPONENT_NAME && !draftAt(&draft, 0));
	assert(!loadNativeRepositories(&active) && IoErr() == ERROR_INVALID_COMPONENT_NAME && active == oldActive);
	assertBytes(current, nul, sizeof(nul) - 1);
	assertFile(previous, "Gone:Backup\n");
	assert(unlink(previous) == 0 && unlink(current) == 0);
	assert(openRepositoryDraft(&draft) && !draftAt(&draft, 0));
	assert(active == oldActive);
	assert(saveRepositoryDraft(&draft, &active) && !active);
	assertFile(current, "");
	puts("PASS: external edit, discard, allocation failure, load/save bytes, 255-byte CRLF, malformed and missing files");
}

static void checkSaveFailures(void)
{
	for (enum SaveFault fault = SAVE_OK; fault <= ROLLBACK; fault++)
	{
		struct RepositoryDraft draft = {0};
		struct RepositoryDirectory *active = NULL;
		writeFile(current, "Shelf:Ready\nGone:Old\n");
		assert(loadNativeRepositories(&active) && openRepositoryDraft(&draft));
		assert(addRepositoryDraftEntry(&draft, "Gone:New"));
		struct RepositoryDirectory *oldActive = active;
		const struct RepositoryDirectory *first = draftAt(&draft, 0), *last = draftAt(&draft, 2);
		if (fault == SAVE_OK)
		{
			writeFile(writeLock, "other writer");
			busyWriter = TRUE;
		}
		if (fault == STAGE_OPEN)
			writeFile(staged, "interrupted");
		saveFault = fault;
		assert(!saveRepositoryDraft(&draft, &active));
		assert(active == oldActive && draftAt(&draft, 0) == first && draftAt(&draft, 2) == last);
		assertDraft(&draft, (const char *const[]){"Shelf:Ready", "Gone:Old", "Gone:New"}, 3);
		assertActive(active, (const char *const[]){"Shelf:Ready", "Gone:Old"}, 2);
		if (busyWriter)
			assertFile(writeLock, "other writer");
		else
			assertMissing(writeLock);
		if (fault == ROLLBACK)
		{
			assertMissing(current);
			assertFile(previous, "Shelf:Ready\nGone:Old\n");
			struct RepositoryDirectory *restarted = NULL;
			assert(loadNativeRepositories(&restarted));
			assertActive(restarted, (const char *const[]){"Shelf:Ready", "Gone:Old"}, 2);
			freeNativeRepositories(restarted);
		}
		else
		{
			assertFile(current, "Shelf:Ready\nGone:Old\n");
			assertMissing(previous);
		}
		assertMissing(staged);
		saveFault = SAVE_OK;
		busyWriter = FALSE;
		assert(saveRepositoryDraft(&draft, &active) && active == last);
		assertFile(current, "Shelf:Ready\nGone:Old\nGone:New\n");
		assertMissing(previous);
		assertMissing(writeLock);
		freeNativeRepositories(active);
	}
	puts("PASS: busy lock, stage open/write/flush, promotion/rollback failures, owner identity and retry");
}

static void checkInterruptedSaves(void)
{
	enum { STAGING, BACKUP_ONLY, PROMOTED };
	for (int state = STAGING; state <= PROMOTED; state++)
	{
		struct RepositoryDraft draft = {0};
		struct RepositoryDirectory *active = NULL;
		static const char old[] = "Shelf:Ready\nGone:Old\n";
		static const char saved[] = "Shelf:Ready\nGone:Saved\n";
		if (state == STAGING)
			writeFile(current, old);
		else
			writeFile(previous, old);
		if (state != PROMOTED)
			writeFile(staged, state == STAGING ? "partial" : saved);
		else
			writeFile(current, saved);
		writeFile(writeLock, "stale");
		assert(loadNativeRepositories(&active) && openRepositoryDraft(&draft));
		const char *last = state == PROMOTED ? "Gone:Saved" : "Gone:Old";
		assertDraft(&draft, (const char *const[]){"Shelf:Ready", last}, 2);
		assertActive(active, (const char *const[]){"Shelf:Ready", last}, 2);
		if (state == BACKUP_ONLY)
			assertMissing(current);
		if (state != STAGING)
			assertFile(previous, old);
		assertFile(writeLock, "stale");
		assert(saveRepositoryDraft(&draft, &active));
		assertFile(current, state == PROMOTED ? saved : old);
		assertMissing(previous);
		assertMissing(staged);
		assertMissing(writeLock);
		assert(unlink(current) == 0);
		freeNativeRepositories(active);
	}
	puts("PASS: restart during staging, backup-only or after promotion and Save through a stale lock");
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
	checkOrderAndPaths();
	checkLoadAndDiscard();
	checkSaveFailures();
	assert(unlink(current) == 0);
	checkInterruptedSaves();
	return 0;
}
