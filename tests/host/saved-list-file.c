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
static enum { OPEN_NORMAL, OPEN_DOS_FAILED, OPEN_BEFORE_DOS, OPEN_STDIO_NO_MEMORY, OPEN_DOS_NO_MEMORY } readOpen;
static BOOL failRead, failBuffer, failFlush, failedFlush, failLine;
static BOOL failPromotion, failRollback;
static int rowsBeforeFailure = -1;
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
			else if (readOpen == OPEN_STDIO_NO_MEMORY)
				errno = ENOMEM;
			else if (readOpen == OPEN_DOS_NO_MEMORY)
				dosError = ERROR_NO_FREE_STORE;
			/* OPEN_BEFORE_DOS returns without setting either error channel. */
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

void *savedListTestMalloc(size_t size)
{
	assert(size == 700);
	lineRequests++;
	return failLine ? NULL : malloc(size);
}

void *savedListTestCalloc(size_t count, size_t size)
{
	assert(count == 1 && size == sizeof(struct GameRecord));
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

#define ALPHA "0;\"Alpha\";\"Arcade\";\"Games:Alpha.slave\";0;1;0;0;0;\"\";1992;2;\"AGA\";"
#define BETA "0;\"Beta\";\"Other\";\"Games:Beta.slave\";0;0;0;0;0;\"\";1988;1;\"ECS\";"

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
	expectFixture(current, "");
	expectMissing(drawer);
	expectMoves("BP");

	writeFixture(current, ALPHA "\r\n\r\n\n" BETA "\r\n");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectRows("Alpha", "Beta");
	expectAllocations(1, 2, 1);
	assert(saveSavedList(&session) == SAVED_LIST_SAVED);
	expectAllocations(0, 0, 1);
	expectFixture(current, ALPHA "\n" BETA "\n");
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

	readOpen = OPEN_STDIO_NO_MEMORY;
	assert(loadSavedList(&session) == SAVED_LIST_NO_MEMORY);
	assert(saveSavedList(&session) == SAVED_LIST_WARN_PROTECTED);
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
	puts("PASS: 3,000 rows round-trip with one 700-byte line buffer, 3,000 records and one 8 KiB request per stream, including fallback");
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
	expectFixture(current, BETA "\n");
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
	expectFixture(current, BETA "\n");
	expectMissing(drawer);
	gameLibraryClear(&liveGameLibrary);
	puts("PASS: startup keeps a complete current list, restores the previous list and clears interrupted saves");
}

int main(void)
{
	checkStartup();
	checkOpenProtection();
	checkStartupFailures();
	checkBuffering();
	checkReplacementFailures();
	checkLockAndRecovery();
	checkInterruptedSaveRecovery();
	return 0;
}
