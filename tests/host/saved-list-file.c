/* File-layer characterization adapted from the CSV buffering host oracle. */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <proto/dos.h>

#include "savedListFile.h"
#include "libraryGames.h"
#include "metadataImport.h"
#include "repositoryDraft.h"

#ifdef NDEBUG
#error "The saved-list file test requires assertions"
#endif

#undef fopen
#undef setvbuf
#undef fflush
#undef ferror
#undef malloc
#undef calloc
#undef realloc
FILE *fopen(const char *, const char *);
int setvbuf(FILE *, char *, int, size_t);
int fflush(FILE *);
int ferror(FILE *);
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);

static const char current[] = SAVED_LIST_FILE;
static const char drawer[] = SAVED_LIST_UPDATE_DRAWER;
static const char previous[] = SAVED_LIST_UPDATE_DRAWER "/previous.csv";
static const char staged[] = SAVED_LIST_UPDATE_DRAWER "/next.csv";
static const char writeLock[] = SAVED_LIST_UPDATE_DRAWER "/write.lock";

static LONG dosError;
static FILE *updateHandle;
static const char *heldLock;
static enum { OPEN_NORMAL, OPEN_DOS_FAILED, OPEN_BEFORE_DOS, OPEN_DOS_NO_MEMORY } readOpen;
static BOOL failRead, failBuffer, failFlush, failedFlush, failLine, failLocation;
static BOOL failPromotion, failRollback, failDiscardPrevious;
static int rowsBeforeFailure = -1, importAllocationsBeforeFailure = -1;
static BOOL importing;
static unsigned int lineRequests, rowRequests, resizeRequests, bufferRequests, readOpens;
static char moves[8];
static size_t moveCount;

static void fileError(void)
{
	dosError = errno == ENOENT ? ERROR_OBJECT_NOT_FOUND : ERROR_OBJECT_IN_USE;
}

LONG IoErr(void)
{
	return dosError;
}

LONG SetIoErr(LONG error)
{
	LONG previousError = dosError;
	dosError = error;
	return previousError;
}

BPTR Lock(const char *path, LONG mode)
{
	assert(mode == SHARED_LOCK);
	assert(!strcmp(path, drawer) || !strcmp(path, current) ||
		!strcmp(path, previous) || !strcmp(path, staged) || !strcmp(path, writeLock));
	struct stat info;
	int previousErrno = errno;
	if (stat(path, &info) == 0)
		return 1;
	fileError();
	errno = previousErrno;
	return 0;
}

BPTR CreateDir(const char *path)
{
	assert(!strcmp(path, drawer));
	if (mkdir(path, 0700) == 0)
		return 1;
	dosError = errno == EEXIST ? ERROR_OBJECT_EXISTS : ERROR_OBJECT_IN_USE;
	return 0;
}

void UnLock(BPTR lock)
{
	assert(lock == 1);
}

BPTR Open(const char *path, LONG mode)
{
	assert(!strcmp(path, writeLock) && mode == MODE_NEWFILE);
	if (updateHandle)
	{
		dosError = ERROR_OBJECT_IN_USE;
		return 0;
	}
	updateHandle = fopen(path, "wb");
	assert(updateHandle);
	heldLock = path;
	return 2;
}

BOOL Close(BPTR handle)
{
	assert(handle == 2 && updateHandle && fclose(updateHandle) == 0);
	updateHandle = NULL;
	heldLock = NULL;
	return TRUE;
}

BOOL Rename(const char *from, const char *to)
{
	char action = !strcmp(from, current) ? 'B' : !strcmp(from, staged) ? 'P' : 'R';
	assert(updateHandle && moveCount < sizeof(moves) - 1);
	moves[moveCount++] = action;
	moves[moveCount] = '\0';
	if ((action == 'P' && failPromotion) || (action == 'R' && failRollback))
	{
		dosError = ERROR_OBJECT_IN_USE;
		return FALSE;
	}
	struct stat info;
	if (stat(from, &info) == 0 && stat(to, &info) == 0)
	{
		dosError = ERROR_OBJECT_EXISTS;
		return FALSE;
	}
	if (rename(from, to) == 0)
		return TRUE;
	fileError();
	return FALSE;
}

BOOL DeleteFile(const char *path)
{
	assert(heldLock == NULL || strcmp(path, heldLock));
	struct stat info;
	if (failDiscardPrevious && !strcmp(path, previous) && stat(path, &info) == 0)
	{
		dosError = ERROR_OBJECT_IN_USE;
		return FALSE;
	}
	if (remove(path) == 0)
		return TRUE;
	fileError();
	return FALSE;
}

FILE *savedListTestOpen(const char *path, const char *mode)
{
	if (!strcmp(path, current) && mode[0] == 'r')
	{
		readOpens++;
		if (readOpen != OPEN_NORMAL)
		{
			if (readOpen == OPEN_DOS_FAILED)
				dosError = ERROR_OBJECT_IN_USE;
			else if (readOpen == OPEN_DOS_NO_MEMORY)
				dosError = ERROR_NO_FREE_STORE;
			/* OPEN_BEFORE_DOS returns without setting IoErr(). */
			return NULL;
		}
	}
	FILE *file = fopen(path, mode);
	if (!file)
		fileError();
	return file;
}

int savedListTestSetvbuf(FILE *file, char *buffer, int mode, size_t size)
{
	assert(file && !buffer && mode == _IOFBF && size == 8192);
	bufferRequests++;
	if (failBuffer)
		return EOF;
	assert(setvbuf(file, buffer, mode, size) == 0);
	return 0;
}

int savedListTestFlush(FILE *file)
{
	int result = fflush(file);
	if (failFlush)
	{
		/* Pinned vclib can return success while setting the stream error flag. */
		failedFlush = TRUE;
		return 0;
	}
	return result;
}

int savedListTestError(FILE *file)
{
	return failRead || failedFlush || ferror(file);
}

static BOOL failImportAllocation(void)
{
	if (importAllocationsBeforeFailure < 0)
		return FALSE;
	return importAllocationsBeforeFailure-- == 0;
}

void *savedListTestMalloc(size_t size)
{
	if (importing)
		return failImportAllocation() ? NULL : malloc(size);
	if (size <= sizeof(struct GameMetadata) + GAME_PUBLISHER_CAPACITY)
		return malloc(size);
	assert(size == 933);
	lineRequests++;
	return failLine ? NULL : malloc(size);
}

void *savedListTestCalloc(size_t count, size_t size)
{
	if (importing)
		return failImportAllocation() ? NULL : calloc(count, size);
	assert(count == 1);
	if (size == sizeof(struct RepositoryDirectory))
		return failLocation ? NULL : calloc(count, size);
	assert(size == sizeof(struct GameRecord));
	rowRequests++;
	if (rowsBeforeFailure == 0)
		return NULL;
	if (rowsBeforeFailure > 0)
		rowsBeforeFailure--;
	return calloc(count, size);
}

void *savedListTestRealloc(void *pointer, size_t size)
{
	resizeRequests++;
	return realloc(pointer, size);
}

static void writeFixture(const char *path, const char *text)
{
	FILE *file = fopen(path, "wb");
	assert(file && fputs(text, file) >= 0 && fclose(file) == 0);
}

static void expectFixture(const char *path, const char *text)
{
	FILE *file = fopen(path, "rb");
	assert(file);
	for (; *text; text++)
		assert(fgetc(file) == (unsigned char)*text);
	assert(fgetc(file) == EOF && !ferror(file) && fclose(file) == 0);
}

static void expectMissing(const char *path)
{
	struct stat info;
	assert(stat(path, &info) == -1 && errno == ENOENT);
}

static void expectMoves(const char *sequence)
{
	assert(!strcmp(moves, sequence));
	moveCount = 0;
	moves[0] = '\0';
}

static void expectAllocations(unsigned int lines, unsigned int rows, unsigned int buffers)
{
	assert(lineRequests == lines && rowRequests == rows && bufferRequests == buffers);
	assert(resizeRequests == 0);
	lineRequests = rowRequests = bufferRequests = 0;
}

#define EMPTY_HEADER "@locations\n@\n"
#define ALPHA "0;\"Alpha\";\"Arcade\";\"Games:Alpha.slave\";0;1;0;0;0;\"\";1992;2;\"AGA\";"
#define BETA "0;\"Beta\";\"Other\";\"Games:Beta.slave\";0;0;0;0;0;\"\";1988;1;\"ECS\";"
#define BETA_PUBLISHED BETA "\"Other Studio\";\n"

static void expectRows(const char *first, const char *second)
{
	const struct GameRecord *row = liveGameLibrary.first;
	assert(row && !strcmp(row->title, first));
	if (second)
	{
		row = row->next;
		assert(row && !strcmp(row->title, second));
	}
	assert(!row->next);
}

static void checkStartup(void)
{
	struct SavedListSession session = {0};
	assert(loadSavedList(&session) == SAVED_LIST_READY && !liveGameLibrary.first);
	expectAllocations(0, 0, 0);
	expectMissing(current);
	expectMissing(drawer);
	assert(saveSavedList(&session) == SAVED_LIST_SAVED);
	expectAllocations(0, 0, 1);
	expectFixture(current, EMPTY_HEADER);
	expectMissing(drawer);
	expectMoves("BP");

	writeFixture(current, ALPHA "\r\n\r\n\n" BETA "\r\n");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectRows("Alpha", "Beta");
	expectAllocations(1, 2, 1);
	assert(saveSavedList(&session) == SAVED_LIST_SAVED);
	expectAllocations(0, 0, 1);
	expectFixture(current, EMPTY_HEADER ALPHA "\n" BETA "\n");
	expectMissing(drawer);
	expectMoves("BP");
	gameLibraryClear(&liveGameLibrary);

	char overlong[801], malformed[1100];
	memset(overlong, 'x', sizeof(overlong) - 1);
	overlong[sizeof(overlong) - 1] = '\0';
	int length = snprintf(malformed, sizeof(malformed), ALPHA "\n0;short\n%s\n" BETA "\n", overlong);
	assert(length > 0 && (size_t)length < sizeof(malformed));
	writeFixture(current, malformed);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectRows("Alpha", "Beta");
	expectAllocations(1, 2, 1);
	assert(saveSavedList(&session) == SAVED_LIST_WARN_PROTECTED);
	assert(saveSavedList(&session) == SAVED_LIST_PROTECTED);
	expectAllocations(0, 0, 0);
	expectMoves("");
	expectFixture(current, malformed);
	expectMissing(drawer);
	gameLibraryClear(&liveGameLibrary);
	puts("PASS: missing and clean startup permit saving, whereas skipped rows retain the valid records");
}

static void checkStartupFailures(void)
{
	struct SavedListSession session = {0};
	writeFixture(current, ALPHA "\n" BETA "\n");
	readOpen = OPEN_DOS_FAILED;
	assert(loadSavedList(&session) == SAVED_LIST_READ_FAILED);
	expectAllocations(0, 0, 0);
	readOpen = OPEN_NORMAL;

	failRead = TRUE;
	assert(loadSavedList(&session) == SAVED_LIST_READ_FAILED);
	expectAllocations(1, 2, 1);
	failRead = FALSE;
	gameLibraryClear(&liveGameLibrary);

	failLine = TRUE;
	assert(loadSavedList(&session) == SAVED_LIST_NO_MEMORY && !liveGameLibrary.first);
	expectAllocations(1, 0, 1);
	failLine = FALSE;
	rowsBeforeFailure = 1;
	assert(loadSavedList(&session) == SAVED_LIST_NO_MEMORY);
	expectAllocations(1, 2, 1);
	rowsBeforeFailure = -1;
	gameLibraryClear(&liveGameLibrary);

	expectFixture(current, ALPHA "\n" BETA "\n");
	expectMissing(drawer);
	puts("PASS: open, read, line allocation and record allocation failures return the startup outcomes");
}

static void checkOpenProtection(void)
{
	struct SavedListSession session = {0};
	writeFixture(current, ALPHA "\n");
	expectMissing(drawer);
	SetIoErr(ERROR_OBJECT_IN_USE);
	errno = ENOMEM;
	readOpen = OPEN_BEFORE_DOS;
	enum SavedListLoadResult loaded = loadSavedList(&session);
	readOpen = OPEN_NORMAL;
	enum SavedListSaveResult first = saveSavedList(&session);
	enum SavedListSaveResult second = saveSavedList(&session);
	assert(loaded == SAVED_LIST_READ_FAILED && !liveGameLibrary.first);
	assert(first == SAVED_LIST_WARN_PROTECTED && second == SAVED_LIST_PROTECTED);
	expectAllocations(0, 0, 0);
	expectMoves("");
	expectFixture(current, ALPHA "\n");
	expectMissing(drawer);

	readOpen = OPEN_DOS_NO_MEMORY;
	assert(loadSavedList(&session) == SAVED_LIST_NO_MEMORY);
	assert(saveSavedList(&session) == SAVED_LIST_WARN_PROTECTED);
	readOpen = OPEN_NORMAL;
	expectAllocations(0, 0, 0);
	expectMoves("");
	expectFixture(current, ALPHA "\n");
	expectMissing(drawer);
	puts("PASS: indeterminate open protects the original bytes and explicit memory errors remain recognizable");
}

static void writeScaleFixture(const char *path)
{
	static const char *const chipsets[] = { "OCS", "ECS", "AGA", "CD32", "CDTV", "RTG" };
	FILE *file = fopen(path, "wb");
	assert(file);
	for (int i = 1; i <= 3000; i++)
		assert(fprintf(file, "0;\"%s %04d\";\"Genre %02d\";\"SYS:ScanBench/UiLibrary/%04d/Run.slave\";"
			"%d;0;0;0;0;\"\";0;1;\"%s\";\n", i > 2992 ? "Zulu" : "Alpha", i, (i - 1) % 16,
			i, i % 4 == 0, chipsets[(i - 1) % 6]) > 0);
	assert(fclose(file) == 0);
}

static void expectScaleFixture(void)
{
	FILE *actual = fopen(current, "rb");
	FILE *expected = fopen("oracle.csv", "rb");
	assert(actual && expected);
	for (const char *tag = EMPTY_HEADER; *tag; tag++)
		assert(fgetc(actual) == *tag);
	char found[4096], wanted[4096];
	size_t length;
	do
	{
		length = fread(wanted, 1, sizeof(wanted), expected);
		assert(fread(found, 1, sizeof(found), actual) == length);
		assert(!memcmp(found, wanted, length));
	} while (length == sizeof(wanted));
	assert(!ferror(actual) && !ferror(expected));
	assert(fclose(actual) == 0 && fclose(expected) == 0);
	expectMissing(drawer);
}

static void checkBuffering(void)
{
	writeScaleFixture("oracle.csv");
	writeScaleFixture(current);
	for (int fallback = 0; fallback < 2; fallback++)
	{
		struct SavedListSession session = {0};
		failBuffer = fallback;
		assert(loadSavedList(&session) == SAVED_LIST_READY);
		expectAllocations(1, 3000, 1);
		assert(saveSavedList(&session) == SAVED_LIST_SAVED);
		expectAllocations(0, 0, 1);
		expectScaleFixture();
		expectMoves("BP");
		gameLibraryClear(&liveGameLibrary);
	}
	failBuffer = FALSE;
	puts("PASS: 3,000 rows round-trip with one line buffer, 3,000 records and one 8 KiB request per stream, including fallback");
}

static void checkReplacementFailures(void)
{
	struct SavedListSession session = {0};
	writeFixture(current, BETA "\n");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(1, 1, 1);
	writeFixture(current, ALPHA "\n");

	failFlush = TRUE;
	assert(saveSavedList(&session) == SAVED_LIST_SAVE_FAILED && failedFlush);
	expectAllocations(0, 0, 1);
	expectMoves("");
	expectFixture(current, ALPHA "\n");
	expectMissing(drawer);
	failFlush = failedFlush = FALSE;

	failPromotion = TRUE;
	assert(saveSavedList(&session) == SAVED_LIST_SAVE_FAILED);
	expectAllocations(0, 0, 1);
	expectMoves("BPR");
	expectFixture(current, ALPHA "\n");
	expectMissing(drawer);

	failRollback = TRUE;
	assert(saveSavedList(&session) == SAVED_LIST_SAVE_FAILED);
	expectAllocations(0, 0, 1);
	expectMoves("BPR");
	expectMissing(current);
	expectFixture(previous, ALPHA "\n");
	expectMissing(staged);
	expectMissing(writeLock);
	writeFixture(writeLock, "");
	failPromotion = failRollback = FALSE;

	assert(saveSavedList(&session) == SAVED_LIST_SAVED);
	expectAllocations(0, 0, 1);
	expectMoves("RBP");
	expectFixture(current, EMPTY_HEADER BETA "\n");
	expectMissing(drawer);
	gameLibraryClear(&liveGameLibrary);
	puts("PASS: silent final flush error, promotion failure, failed rollback and recovery before retry preserve complete CSVs");
}

static void checkLockAndRecovery(void)
{
	struct SavedListSession writer = {0}, startup = {0};
	assert(loadSavedList(&writer) == SAVED_LIST_READY);
	expectAllocations(1, 1, 1);
	assert(remove(current) == 0);
	assert(mkdir(drawer, 0700) == 0);
	writeFixture(previous, ALPHA "\n");
	writeFixture(staged, "unfinished");
	BPTR held = Open(writeLock, MODE_NEWFILE);
	unsigned int opened = readOpens;
	assert(loadSavedList(&startup) == SAVED_LIST_RECOVERY_FAILED && readOpens == opened);
	assert(saveSavedList(&writer) == SAVED_LIST_SAVE_FAILED);
	expectAllocations(0, 0, 0);
	expectMoves("");
	expectMissing(current);
	expectFixture(previous, ALPHA "\n");
	expectFixture(staged, "unfinished");
	expectFixture(writeLock, "");
	gameLibraryClear(&liveGameLibrary);

	assert(Close(held));
	assert(loadSavedList(&startup) == SAVED_LIST_READY);
	expectAllocations(1, 1, 1);
	expectMoves("R");
	expectRows("Alpha", NULL);
	expectFixture(current, ALPHA "\n");
	expectMissing(drawer);
	gameLibraryClear(&liveGameLibrary);
	puts("PASS: held lock blocks both recovery and replacement and stale lock permits startup recovery");
}

static void checkEditedRowSave(void)
{
	const char original[] = ALPHA "\n" BETA_PUBLISHED;
	const char edited[] = EMPTY_HEADER
		"0;\"Alpha\";\"Racing\";\"Games:Alpha.slave\";1;1;0;0;0;\"New title\";1994;2;\"AGA\";\"Team; Inc.\";\n"
		BETA_PUBLISHED;
	struct SavedListSession session = {0};
	writeFixture(current, original);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(1, 2, 1);
	struct GameRecord *game = liveGameLibrary.first;
	struct GameRecord draft = *game;
	strcpy(draft.customTitle, "New title");
	strcpy(draft.genre, "Racing");
	strcpy(draft.chipset, "AGA");
	draft.year = 1994;
	draft.players = 2;
	draft.favourite = 1;
	const char company[] = "Team; Inc.";
	struct GameMetadata *metadata = copyGameMetadata(company, "", 0);
	assert(metadata);
	draft.metadata = metadata;

	failPromotion = TRUE;
	assert(saveEditedGameList(&session, game, &draft) == SAVED_LIST_SAVE_FAILED);
	failPromotion = FALSE;
	expectAllocations(0, 0, 1);
	expectMoves("BPR");
	expectFixture(current, original);
	assert(!*gamePublisher(game) && !game->customTitle[0] && game->year != draft.year);

	failDiscardPrevious = TRUE;
	assert(saveEditedGameList(&session, game, &draft) == SAVED_LIST_SAVED_CLEANUP_FAILED);
	failDiscardPrevious = FALSE;
	expectAllocations(0, 0, 1);
	expectMoves("BP");
	expectFixture(current, edited);
	expectFixture(previous, original);
	assert(!*gamePublisher(game) && !game->customTitle[0] && game->year != draft.year);
	gameLibraryClear(&liveGameLibrary);

	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(1, 2, 1);
	expectMissing(drawer);
	game = liveGameLibrary.first;
	assert(!strcmp(gamePublisher(game), company));
	assert(!strcmp(game->customTitle, "New title") && game->year == 1994 && game->players == 2);
	assert(!strcmp(game->genre, "Racing") && !strcmp(game->chipset, "AGA"));
	assert(game->next && !strcmp(gamePublisher(game->next), "Other Studio"));
	draft = *game;
	draft.metadata = NULL;
	draft.customTitle[0] = draft.chipset[0] = '\0';
	strcpy(draft.genre, "Unknown");
	draft.year = draft.players = 0;
	failPromotion = TRUE;
	assert(saveEditedGameList(&session, game, &draft) == SAVED_LIST_SAVE_FAILED);
	failPromotion = FALSE;
	expectAllocations(0, 0, 1);
	expectMoves("BPR");
	expectFixture(current, edited);
	assert(!strcmp(gamePublisher(game), company));

	assert(saveEditedGameList(&session, game, &draft) == SAVED_LIST_SAVED);
	expectAllocations(0, 0, 1);
	expectMoves("BP");
	expectFixture(current, EMPTY_HEADER "0;\"Alpha\";\"Unknown\";\"Games:Alpha.slave\";1;1;0;0;0;\"\";0;0;\"\";\n" BETA_PUBLISHED);
	assert(!strcmp(gamePublisher(game), company) && game->year == 1994);
	gameLibraryClear(&liveGameLibrary);

	writeFixture(current, ALPHA "\ntruncated\n");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(1, 1, 1);
	game = liveGameLibrary.first;
	draft = *game;
	draft.year = 1994;
	draft.metadata = metadata;
	assert(saveEditedGameList(&session, game, &draft) == SAVED_LIST_WARN_PROTECTED);
	assert(saveEditedGameList(&session, game, &draft) == SAVED_LIST_PROTECTED);
	expectAllocations(0, 0, 0);
	expectMoves("");
	expectFixture(current, ALPHA "\ntruncated\n");
	assert(game->year != draft.year);
	free(metadata);
	gameLibraryClear(&liveGameLibrary);
	assert(remove(current) == 0);
	puts("PASS: edited-row save isolates its draft, protects skipped rows and distinguishes committed cleanup failures");
}

static void checkInterruptedSaveRecovery(void)
{
	struct SavedListSession session = {0};
	assert(mkdir(drawer, 0700) == 0);
	writeFixture(staged, "unfinished");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(1, 1, 1);
	expectRows("Alpha", NULL);
	expectMoves("");
	expectFixture(current, ALPHA "\n");
	expectMissing(drawer);
	gameLibraryClear(&liveGameLibrary);

	assert(mkdir(drawer, 0700) == 0);
	writeFixture(previous, BETA "\n");
	writeFixture(writeLock, "");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(1, 1, 1);
	expectRows("Alpha", NULL);
	expectMoves("");
	expectFixture(current, ALPHA "\n");
	expectMissing(drawer);
	gameLibraryClear(&liveGameLibrary);

	assert(remove(current) == 0 && mkdir(drawer, 0700) == 0);
	writeFixture(previous, BETA "\n");
	writeFixture(staged, "unfinished");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(1, 1, 1);
	expectMoves("R");
	expectRows("Beta", NULL);
	expectFixture(current, BETA "\n");
	expectMissing(drawer);
	assert(saveSavedList(&session) == SAVED_LIST_SAVED);
	expectAllocations(0, 0, 1);
	expectMoves("BP");
	expectFixture(current, EMPTY_HEADER BETA "\n");
	expectMissing(drawer);
	gameLibraryClear(&liveGameLibrary);
	puts("PASS: startup keeps a complete current list, restores the previous list and clears interrupted saves");
}

static void checkLocationHeader(void)
{
	static const char literal[] = "@locations\nPAssign:Games\"; A\nDOffline:Games\"; A\nPAnother:Drawer\nD\n@\n";
	struct SavedListSession session = {0};
	writeFixture(current, literal);
	unsigned int opened = readOpens;
	assert(loadSavedList(&session) == SAVED_LIST_READY && readOpens == opened + 1);
	struct RepositoryDirectory *first = session.repositories;
	assert(first && !strcmp(first->path, "Assign:Games\"; A") && !strcmp(first->resolved, "Offline:Games\"; A"));
	assert(first->next && !strcmp(first->next->path, "Another:Drawer") &&
		!first->next->resolved[0] && !first->next->next);
	assert(saveSavedList(&session) == SAVED_LIST_SAVED);
	expectFixture(current, literal);
	expectMoves("BP");
	expectAllocations(1, 0, 2);

	failLocation = TRUE;
	assert(loadSavedList(&session) == SAVED_LIST_NO_MEMORY && session.repositories == first);
	failLocation = FALSE;
	expectAllocations(1, 0, 1);

	const char *const invalid[] = {
		"@locations\nP\nDUnknown:\n@\n",
		"@locations\nPAssign:Some\rthing\nDOffline:Some\n@\n",
		"@locations\nPAssign:Some\nPart\nDOffline:Some\n@\n",
		"@locations\nPAssign:Some\nPAssign:Other\n@\n",
		"@locations\nPAssign:Some\nDOffline:Some\n",
		"@locatio"
	};
	for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); i++)
	{
		writeFixture(current, invalid[i]);
		assert(loadSavedList(&session) == SAVED_LIST_READ_FAILED && session.repositories == first);
		assert(saveSavedList(&session) == SAVED_LIST_WARN_PROTECTED);
		expectFixture(current, invalid[i]);
		expectAllocations(1, 0, 1);
	}

	static const char nul[] = "@locations\nPAssign:Bad\0Name\nD\n@\n";
	FILE *file = fopen(current, "wb");
	assert(file && fwrite(nul, 1, sizeof(nul) - 1, file) == sizeof(nul) - 1 && fclose(file) == 0);
	assert(loadSavedList(&session) == SAVED_LIST_READ_FAILED && session.repositories == first);
	expectAllocations(1, 0, 1);

	char longest[GAME_PATH_CAPACITY + 24];
	memcpy(longest, "@locations\nP", 12);
	memset(longest + 12, 'x', GAME_PATH_CAPACITY);
	strcpy(longest + 12 + GAME_PATH_CAPACITY, "\nD\n@\n");
	writeFixture(current, longest);
	assert(loadSavedList(&session) == SAVED_LIST_READ_FAILED && session.repositories == first);
	expectAllocations(1, 0, 1);
	strcpy(longest + 12 + GAME_PATH_CAPACITY - 1, "\nD\n@\n");
	writeFixture(current, longest);
	assert(loadSavedList(&session) == SAVED_LIST_READY &&
		strlen(session.repositories->path) == GAME_PATH_CAPACITY - 1);
	expectAllocations(1, 0, 1);
	freeNativeRepositories(session.repositories);
	assert(remove(current) == 0);
	puts("PASS: ordered literal headers, one stream, bounded paths, malformed pairs and header allocation protection");
}

static void checkAtomicLocationsAndStandalone(void)
{
	static const char before[] = "@locations\nPOld:Games\nDOld:Games\n@\n" ALPHA "\n" BETA_PUBLISHED;
	static const char after[] =
		"@locations\nPNew:Games\nDVolume:Games\n@\n"
		"0;\"Alpha\";\"Arcade\";\"Games:Alpha.slave\";0;1;0;0;2;\"\";1992;2;\"AGA\";\n"
		"0;\"Beta\";\"Other\";\"Games:Beta.slave\";0;0;0;0;-1;\"\";1988;1;\"ECS\";\"Other Studio\";\n";
	struct SavedListSession session = {0};
	writeFixture(current, before);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	struct RepositoryDirectory *original = session.repositories, *next = calloc(1, sizeof(*next));
	assert(next);
	strcpy(next->path, "New:Games");
	strcpy(next->resolved, "Volume:Games");
	struct RepositoryDraft draft = { .first = next, .changed = TRUE };
	struct GameRecord *alpha = liveGameLibrary.first;
	struct GameRecord *beta = alpha->next;
	alpha->deleted = GAME_SCAN_UNSEEN;
	beta->deleted = GAME_STANDALONE;
	failPromotion = failRollback = TRUE;
	assert(saveRepositoryScan(&session, &draft) == SAVED_LIST_SAVE_FAILED);
	assert(session.repositories == original && draft.first == next);
	expectMissing(current);
	expectFixture(previous, before);
	expectMoves("BPR");

	failPromotion = failRollback = FALSE;
	assert(saveRepositoryScan(&session, &draft) == SAVED_LIST_SAVED);
	assert(session.repositories == next && !draft.first);
	expectMoves("RBP");
	expectFixture(current, after);
	expectAllocations(1, 2, 3);
	gameLibraryClear(&liveGameLibrary);

	assert(loadSavedList(&session) == SAVED_LIST_READY);
	alpha = liveGameLibrary.first;
	beta = alpha->next;
	assert(alpha->deleted == GAME_DORMANT && gameIsStandalone(beta));
	assert(!strcmp(session.repositories->resolved, "Volume:Games"));
	const char executable[] = "Games:Beta.slave";
	writeFixture(executable, "game executable");
	failPromotion = TRUE;
	assert(saveRemovedStandaloneGame(&session, beta) == SAVED_LIST_SAVE_FAILED);
	assert(alpha->next == beta && !strcmp(gamePublisher(beta), "Other Studio"));
	expectMoves("BPR");
	expectFixture(current, after);
	failPromotion = FALSE;
	failDiscardPrevious = TRUE;
	assert(saveRemovedStandaloneGame(&session, beta) == SAVED_LIST_SAVED_CLEANUP_FAILED);
	failDiscardPrevious = FALSE;
	assert(alpha->next == beta && gameIsStandalone(beta));
	assert(!strcmp(gamePublisher(beta), "Other Studio"));
	expectFixture(previous, after);
	gameLibraryRemove(&liveGameLibrary, beta);
	assert(!alpha->next && liveGameLibrary.last == alpha && !alpha->metadata);
	expectMoves("BP");
	expectFixture(executable, "game executable");
	expectAllocations(1, 2, 3);
	gameLibraryClear(&liveGameLibrary);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	assert(liveGameLibrary.first && !liveGameLibrary.first->next && !gameIsActive(liveGameLibrary.first));
	assert(!strcmp(session.repositories->path, "New:Games"));
	expectAllocations(1, 1, 1);
	freeNativeRepositories(session.repositories);
	gameLibraryClear(&liveGameLibrary);
	puts("PASS: atomic location and membership recovery, standalone exclusion before unlink, Publisher cleanup and restart");
}

static const char catalogue[] = "metadata.csv";

static struct MetadataImportResult runImport(struct SavedListSession *session)
{
	importing = TRUE;
	SetIoErr(0);
	struct MetadataImportResult result = importGameMetadata(session, catalogue);
	importing = FALSE;
	return result;
}

static void catalogueRow(FILE *file, const char *archive, const char *drawerName, const char *slave,
	const char *title, const char *genre, const char *publisher, const char *developer,
	const char *year, const char *players, const char *chipset, const char *eol)
{
	const char *fields[32] = {
		[0] = title, [4] = genre, [5] = publisher, [6] = developer, [8] = year, [10] = players,
		[11] = chipset, [14] = drawerName, [16] = slave, [19] = "Unrelated.info", [20] = archive
	};
	for (size_t i = 0; i < sizeof(fields) / sizeof(*fields); i++)
		assert(fprintf(file, "%s%s", i ? ";" : "", fields[i] ? fields[i] : "") >= 0);
	assert(fputs(eol, file) >= 0);
}

static const struct GameMetadata *expectCredits(const struct GameRecord *game, const char *publisher, const char *developer)
{
	const struct GameMetadata *metadata = game->metadata;
	assert(!strcmp(metadataPublisher(metadata), publisher));
	assert(!strcmp(metadataDeveloper(metadata), developer));
	return metadata;
}

static struct GameRecord *saveAndReloadGameInfo(struct SavedListSession *session, struct GameRecord *draft,
	const char *shownTitle, const char *editedTitle, const char *publisher, const char *developer,
	unsigned char expectedClears)
{
	struct GameRecord *game = liveGameLibrary.first;
	const struct GameMetadata *original = game->metadata;
	unsigned char cleared = stageGameInfoEdit(draft, game, original, shownTitle, editedTitle, publisher, developer);
	assert(cleared == expectedClears);
	struct GameMetadata *edit = copyGameMetadata(publisher, developer, cleared);
	assert(edit || (!*publisher && !*developer && !cleared));
	draft->metadata = edit;
	assert(saveEditedGameList(session, game, draft) == SAVED_LIST_SAVED);
	free(edit);
	gameLibraryClear(&liveGameLibrary);
	assert(loadSavedList(session) == SAVED_LIST_READY);
	expectMoves("BP");
	game = liveGameLibrary.first;
	const struct GameMetadata *saved = expectCredits(game, publisher, developer);
	assert((saved ? saved->cleared : 0) == expectedClears);
	return game;
}

static void checkEditorImportIntent(void)
{
	const char discovered[] = "Discovered", instanceTitle[] = "Discovered [2]";
	struct SavedListSession session = {0};
	writeFixture(current,
		"2;\"Discovered\";\"Unknown\";\"Games:Intent_v1/Inner/Demo.slave\";1;0;0;0;0;\"\";0;0;\"\";\n");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	struct GameRecord draft = *liveGameLibrary.first;
	draft.favourite = 0;
	struct GameRecord *game = saveAndReloadGameInfo(&session, &draft, instanceTitle, instanceTitle, "", "", 0);
	assert(!game->favourite && !game->customTitle[0] && game->instance == 2);
	assert(!game->metadata);

	FILE *file = fopen(catalogue, "wb");
	assert(file);
	catalogueRow(file, "Intent_v1.lha", "Inner", "Demo.slave", "Catalogue title", "Action", "Publisher",
		"Developer", "1998", "4", "AGA", "\n");
	assert(fclose(file) == 0);
	struct MetadataImportResult result = runImport(&session);
	assert(!result.error && result.updated == 1 && result.save == SAVED_LIST_SAVED);
	expectMoves("BP");
	assert(!strcmp(game->customTitle, "Catalogue title") && !strcmp(game->genre, "Action"));
	assert(game->year == 1998 && game->players == 4 && !strcmp(game->chipset, "AGA"));
	assert(!expectCredits(game, "Publisher", "Developer")->cleared);

	draft = *game;
	strcpy(draft.genre, "Unknown");
	draft.chipset[0] = '\0';
	draft.year = draft.players = 0;
	game = saveAndReloadGameInfo(&session, &draft, "Catalogue title", discovered, "", "", GAME_CLEAR_ALL);
	result = runImport(&session);
	assert(!result.error && !result.updated && result.save == SAVED_LIST_SAVED);
	expectMoves("");
	assert(!strcmp(game->title, discovered) && !game->customTitle[0] && game->instance == 2);
	assert(!strcmp(game->genre, "Unknown") && !game->year && !game->players && !game->chipset[0]);
	assert(expectCredits(game, "", "")->cleared == GAME_CLEAR_ALL);

	draft = *game;
	game = saveAndReloadGameInfo(&session, &draft, instanceTitle, instanceTitle, "", "My Developer",
		GAME_CLEAR_ALL & ~GAME_CLEAR_DEVELOPER);
	assert(!game->customTitle[0] && game->instance == 2);
	result = runImport(&session);
	assert(!result.error && !result.updated && result.save == SAVED_LIST_SAVED);
	expectMoves("");
	assert(expectCredits(game, "", "My Developer")->cleared == (GAME_CLEAR_ALL & ~GAME_CLEAR_DEVELOPER));
	assert(!game->customTitle[0]);

	draft = *game;
	game = saveAndReloadGameInfo(&session, &draft, instanceTitle, "My Title", "", "My Developer",
		GAME_CLEAR_ALL & ~(GAME_CLEAR_TITLE | GAME_CLEAR_DEVELOPER));
	assert(!strcmp(game->customTitle, "My Title") && game->instance == 2);
	draft = *game;
	game = saveAndReloadGameInfo(&session, &draft, "My Title", "", "", "My Developer",
		GAME_CLEAR_ALL & ~GAME_CLEAR_DEVELOPER);
	assert(!game->customTitle[0] && game->instance == 2);

	gameLibraryClear(&liveGameLibrary);
	assert(remove(catalogue) == 0 && remove(current) == 0);
	puts("PASS: unchanged instance title, eligible blanks, discovered title intent, and clear-bit removal");
}

#define IMPORT_GAME(path, membership, customTitle, publisher) \
	"0;\"Discovered\";\"Unknown\";\"" path "\";1;7;1;1;" membership ";\"" customTitle "\";0;0;\"\";" publisher "\n"

static void checkMetadataImport(void)
{
	const char before[] = "@locations\nPAssign:Games\nDGames:Games\n@\n"
		IMPORT_GAME("Games:Lib/Alpha_v1_1/Inner/Demo.slave", "0", "Manual title", "\"Manual Publisher\";")
		IMPORT_GAME("Games:Else/alpha_v1_1/INNER/DEMO.SLAVE", "0", "", "")
		IMPORT_GAME("Games:Lib/Alpha_v1_2/Inner/Demo.slave", "0", "", "")
		IMPORT_GAME("Games:Lib/Beta_v1/Inner/Demo.slave", "0", "", "")
		IMPORT_GAME("Games:Lib/Alpha_v1_1/Wrong/Demo.slave", "0", "", "")
		IMPORT_GAME("Games:Lib/Alpha_v1_1/Inner/Other.slave", "0", "", "")
		IMPORT_GAME("Manual:Alpha_v1_1/Inner/Demo.slave", "-1", "", "")
		IMPORT_GAME("Dormant:Alpha_v1_1/Inner/Demo.slave", "2", "", "")
		IMPORT_GAME("Games:Gamma_v1/Inner/Demo.slave", "0", "", "")
		IMPORT_GAME("Games:Same/Delta_v1/Inner/Demo.slave", "0", "", "")
		IMPORT_GAME("games:same/DELTA_v1/inner/Demo.slave", "0", "", "")
		IMPORT_GAME("Games:Mask_v1/Inner/Demo.slave", "0", "", "\"\";\"\";127;")
		IMPORT_GAME("Games:Life_v1/Inner/Demo.slave", "0", "", "");
	const char after[] = "@locations\nPAssign:Games\nDGames:Games\n@\n"
		"0;\"Discovered\";\"Racing\";\"Games:Lib/Alpha_v1_1/Inner/Demo.slave\";1;7;1;1;0;\"Manual title\";1994;2;\"ECS\";\"Manual Publisher\";\"Caf\xe9 Studio\";\n"
		"0;\"Discovered\";\"Racing\";\"Games:Else/alpha_v1_1/INNER/DEMO.SLAVE\";1;7;1;1;0;\"Catalogue title\";1994;2;\"ECS\";\"Publisher\";\"Caf\xe9 Studio\";\n"
		IMPORT_GAME("Games:Lib/Alpha_v1_2/Inner/Demo.slave", "0", "", "")
		IMPORT_GAME("Games:Lib/Beta_v1/Inner/Demo.slave", "0", "", "")
		IMPORT_GAME("Games:Lib/Alpha_v1_1/Wrong/Demo.slave", "0", "", "")
		IMPORT_GAME("Games:Lib/Alpha_v1_1/Inner/Other.slave", "0", "", "")
		IMPORT_GAME("Manual:Alpha_v1_1/Inner/Demo.slave", "-1", "", "")
		IMPORT_GAME("Dormant:Alpha_v1_1/Inner/Demo.slave", "2", "", "")
		IMPORT_GAME("Games:Gamma_v1/Inner/Demo.slave", "0", "", "")
		IMPORT_GAME("Games:Same/Delta_v1/Inner/Demo.slave", "0", "", "")
		IMPORT_GAME("games:same/DELTA_v1/inner/Demo.slave", "0", "", "")
		IMPORT_GAME("Games:Mask_v1/Inner/Demo.slave", "0", "", "\"\";\"\";127;")
		IMPORT_GAME("Games:Life_v1/Inner/Demo.slave", "0", "", "\"\";\"Developer only\";");
	struct SavedListSession session = {0};
	writeFixture(current, before);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(1, 13, 1);
	struct GameRecord *game = liveGameLibrary.first;
	struct RepositoryDirectory *locations = session.repositories;
	assert(!strcmp(locations->path, "Assign:Games") && !strcmp(locations->resolved, "Games:Games"));

	FILE *file = fopen(catalogue, "wb");
	assert(file);
	assert(fputs("one;two\n", file) >= 0);
	for (int i = 0; i < 2048; i++)
		assert(fputc('x', file) != EOF);
	assert(fputc('\n', file) != EOF);
	static const char nulPrefix[] = "hidden\0";
	assert(fwrite(nulPrefix, 1, sizeof(nulPrefix) - 1, file) == sizeof(nulPrefix) - 1);
	catalogueRow(file, "Alpha_v1_1.lha", "Inner", "Demo.slave", "Wrong title", "", "", "", "", "", "", "\n");
	catalogueRow(file, "Alpha_v1_1.lha", "Inner", "Demo.slave", "\"Quoted title\"", "", "", "", "", "", "", "\n");
	catalogueRow(file, "Alpha_v1_1.lha", "Inner", "Demo.slave", "Extra column", "", "", "", "", "", "", ";\n");
	catalogueRow(file, "ALPHA_v1_1.LHA", "inner", "demo.SLAVE", "Catalogue title", "Racing", "Publisher",
		"Caf\xe9 Studio", "1994", "2", "ECS", "\r\n");
	catalogueRow(file, "Beta_v1.lha", "Inner", "Demo.slave", "First beta", "", "", "", "", "", "", "\n");
	catalogueRow(file, "BETA_v1.LZX", "inner", "DEMO.SLAVE", "Second beta", "", "", "", "", "", "", "\n");
	catalogueRow(file, "Gamma_v1.lha", "Inner", "Demo.slave", "First gamma", "", "", "", "", "", "", "\n");
	char tooLong[GAME_PUBLISHER_CAPACITY + 1];
	memset(tooLong, 'D', sizeof(tooLong) - 1);
	tooLong[sizeof(tooLong) - 1] = '\0';
	catalogueRow(file, "Gamma_v1.lha", "Inner", "Demo.slave", "Too long", "", "", tooLong, "", "", "", "\n");
	catalogueRow(file, "prefixAlpha_v1_2.lha", "Inner", "Demo.slave", "Wrong archive", "", "", "", "", "", "", "\n");
	catalogueRow(file, "Delta_v1.lha", "Inner", "Demo.slave", "Duplicate path", "", "", "", "", "", "", "\n");
	catalogueRow(file, "Mask_v1.lha", "Inner", "Demo.slave", "Masked title", "Action", "Publisher",
		"Developer", "1998", "4", "AGA", "\n");
	catalogueRow(file, "Life_v1.lzx", "Inner", "Demo.slave", "", "Unknown", "", "Developer only", "19xx", "0", "Other", "");
	assert(fclose(file) == 0);

	/* These failures all occur while the original rows and their credits are still live. */
	failRead = TRUE;
	struct MetadataImportResult result = runImport(&session);
	failRead = FALSE;
	assert(result.error && !result.updated);
	importAllocationsBeforeFailure = 3;
	result = runImport(&session);
	assert(result.error == ERROR_NO_FREE_STORE && !result.updated);
	expectMoves("");
	expectFixture(current, before);
	expectCredits(game, "Manual Publisher", "");
	assert(!game->year && !game->next->customTitle[0]);

	failFlush = TRUE;
	result = runImport(&session);
	failFlush = failedFlush = FALSE;
	assert(!result.error && result.save == SAVED_LIST_SAVE_FAILED && !result.updated);
	expectMoves("");
	expectFixture(current, before);
	expectCredits(game, "Manual Publisher", "");

	failPromotion = TRUE;
	result = runImport(&session);
	failPromotion = FALSE;
	assert(!result.error && result.save == SAVED_LIST_SAVE_FAILED && !result.updated && result.skipped == 6);
	expectMoves("BPR");
	expectFixture(current, before);
	assert(session.repositories == locations && !game->year);
	expectCredits(game, "Manual Publisher", "");

	failDiscardPrevious = TRUE;
	result = runImport(&session);
	failDiscardPrevious = FALSE;
	assert(!result.error && result.save == SAVED_LIST_SAVED_CLEANUP_FAILED && result.updated == 3 && result.skipped == 6);
	expectMoves("BP");
	expectFixture(current, after);
	expectFixture(previous, before);
	assert(game == liveGameLibrary.first && session.repositories == locations);
	assert(game->year == 1994 && game->players == 2 && game->hidden && game->favourite && game->playCount == 7);
	expectCredits(game, "Manual Publisher", "Caf\xe9 Studio");
	assert(!strcmp(game->next->customTitle, "Catalogue title"));
	expectCredits(liveGameLibrary.last, "", "Developer only");

	result = runImport(&session);
	assert(!result.error && !result.updated && result.save == SAVED_LIST_SAVED);
	expectMoves("");
	expectFixture(current, after);
	expectFixture(previous, before);

	/* An explicit clear survives promotion and loading a fresh set of records. */
	struct GameMetadata *cleared = copyGameMetadata("Manual Publisher", "", GAME_CLEAR_DEVELOPER);
	assert(cleared);
	struct GameRecord draft = *game;
	draft.metadata = cleared;
	assert(saveEditedGameList(&session, game, &draft) == SAVED_LIST_SAVED);
	free(cleared);
	expectMoves("BP");
	gameLibraryClear(&liveGameLibrary);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectMoves("");
	game = liveGameLibrary.first;
	assert(expectCredits(game, "Manual Publisher", "")->cleared == GAME_CLEAR_DEVELOPER);
	result = runImport(&session);
	assert(!result.error && result.save == SAVED_LIST_SAVED && !result.updated);
	expectMoves("");
	expectMissing(drawer);
	expectCredits(liveGameLibrary.last, "", "Developer only");

	file = fopen(catalogue, "wb");
	assert(file);
	catalogueRow(file, "Alpha_v1_1.lha", "Inner", "Demo.slave", "New title", "Action", "New Publisher",
		"New Developer", "1998", "4", "AGA", "\n");
	catalogueRow(file, "Life_v1.lzx", "Inner", "Demo.slave", "", "Unknown", "New Publisher", "New Developer",
		"2000", "0", "Other", "\n");
	assert(fclose(file) == 0);
	result = runImport(&session);
	assert(!result.error && result.updated == 1 && result.save == SAVED_LIST_SAVED);
	expectMoves("BP");
	assert(!strcmp(game->customTitle, "Manual title") && game->year == 1994);
	assert(!strcmp(game->next->customTitle, "Catalogue title") && game->next->year == 1994);
	assert(expectCredits(game, "Manual Publisher", "")->cleared == GAME_CLEAR_DEVELOPER);
	assert(liveGameLibrary.last->year == 2000);
	expectCredits(liveGameLibrary.last, "New Publisher", "Developer only");

	/* A protected source receives a real candidate change but cannot promote it. */
	gameLibraryClear(&liveGameLibrary);
	file = fopen(current, "wb");
	assert(file && fputs(before, file) >= 0 && fputs("broken\n", file) >= 0 && fclose(file) == 0);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	result = runImport(&session);
	assert(!result.error && !result.updated && result.save == SAVED_LIST_WARN_PROTECTED);
	expectMoves("");
	expectCredits(liveGameLibrary.first, "Manual Publisher", "");
	assert(!liveGameLibrary.first->year);
	freeNativeRepositories(session.repositories);
	session = (struct SavedListSession){0};
	gameLibraryClear(&liveGameLibrary);

	/* An unsupported or missing file is an error even with an empty library. */
	writeFixture(catalogue, "title;genre;publisher\n");
	result = runImport(&session);
	assert(result.error && !result.updated && result.skipped == 1);
	assert(remove(catalogue) == 0);
	result = runImport(&session);
	assert(result.error && !result.updated);
	expectMoves("");
	assert(remove(current) == 0);
	puts("PASS: strict metadata matches, separate credits, atomic import, repeat, clear and restart");
}

#undef IMPORT_GAME

int main(void)
{
	checkStartup();
	checkOpenProtection();
	checkStartupFailures();
	checkBuffering();
	checkReplacementFailures();
	checkLockAndRecovery();
	checkInterruptedSaveRecovery();
	checkEditedRowSave();
	checkLocationHeader();
	checkAtomicLocationsAndStandalone();
	checkMetadataImport();
	checkEditorImportIntent();
	return 0;
}
