/* File-layer characterization adapted from the CSV buffering host oracle. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <dos/dosextens.h>
#include <proto/dos.h>

#include "csv_fixture.h"
#include "file_stream_host.h"
#include "game_list.h"
#include "saved_list_file.h"
#include "library_games.h"
#include "metadata_import.h"
#include "repository.h"
#include "repository_draft.h"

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
static const char previous[] = SAVED_LIST_UPDATE_DRAWER "/" SAVED_LIST_PREVIOUS;
static const char staged[] = SAVED_LIST_UPDATE_DRAWER "/" SAVED_LIST_STAGED;
static const char writeLock[] = SAVED_LIST_UPDATE_DRAWER "/write.lock";

static LONG dosError;
static FILE *updateHandle;
static const char *heldLock;
static enum { OPEN_NORMAL, OPEN_DOS_FAILED, OPEN_BEFORE_DOS, OPEN_DOS_NO_MEMORY } readOpen;
static BOOL failRead, failBuffer, failFlush, failedFlush, failLocation, failLibraryLock, failLockedOpen;
static LONG readLinkError;
static const char *firstSaveDuringLock;
static BOOL libraryHeldAtOpen;
static BOOL failPromotion, failRollback, failDiscardPrevious;
static int rowsBeforeFailure = -1, importAllocationsBeforeFailure = -1;
static BOOL importing, fixtureIO;
static unsigned int rowRequests, resizeRequests, bufferRequests, readOpens;
static char moves[8];
static size_t moveCount;
static struct stat heldLocks[4];
static DIR *lockDirectories[4];
static char lockPaths[4][GAME_PATH_CAPACITY];
static BOOL lockHeld[4], lockExclusive[4];
static unsigned int lockRequests, writeOpens;
static BPTR currentDir;
struct FileLock testFileLock;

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

/* A held lock on the same object as info, or 0. */
static BPTR heldLockOn(const struct stat *info)
{
	for (size_t i = 0; i < sizeof(lockHeld) / sizeof(*lockHeld); i++)
		if (lockHeld[i] && heldLocks[i].st_dev == info->st_dev && heldLocks[i].st_ino == info->st_ino)
			return (BPTR)i + 1;
	return 0;
}

/*
 * Each lock remembers its object, so a write open sees equivalent paths as one
 * file, and the path it was named by, which relative names under it extend.
 */
static BPTR holdLock(const char *object, const char *path, LONG mode)
{
	struct stat info;
	int previousErrno = errno;
	if (stat(object, &info) != 0)
	{
		fileError();
		errno = previousErrno;
		return 0;
	}
	BPTR held = heldLockOn(&info);
	if (held && (mode == EXCLUSIVE_LOCK || lockExclusive[held - 1]))
	{
		dosError = ERROR_OBJECT_IN_USE;
		return 0;
	}
	for (size_t i = 0; i < sizeof(lockHeld) / sizeof(*lockHeld); i++)
		if (!lockHeld[i])
		{
			lockHeld[i] = TRUE;
			lockExclusive[i] = mode == EXCLUSIVE_LOCK;
			heldLocks[i] = info;
			snprintf(lockPaths[i], sizeof(lockPaths[i]), "%s", path);
			return (BPTR)i + 1;
		}
	assert(!"too many test locks");
	return 0;
}

/* A name without a device is relative to the current directory's lock. */
static const char *dosPath(const char *path, char *buffer, size_t size)
{
	if (!currentDir || strchr(path, ':'))
		return path;
	assert(lockHeld[currentDir - 1]);
	snprintf(buffer, size, "%s%s", lockPaths[currentDir - 1], path);
	return buffer;
}

BPTR CurrentDir(BPTR lock)
{
	BPTR previousDir = currentDir;
	assert(!lock || (lock > 0 && lockHeld[lock - 1]));
	currentDir = lock;
	return previousDir;
}

static void expectNoLocks(void)
{
	for (size_t i = 0; i < sizeof(lockHeld) / sizeof(*lockHeld); i++)
		assert(!lockHeld[i]);
}

enum { PROGRAM_LOCK = 99 };
static void writeFixture(const char *path, const char *text);

/* Backup drawers end in a colon or slash; the program drawer is the working directory. */
BPTR Lock(const char *name, LONG mode)
{
	char buffer[2 * GAME_PATH_CAPACITY];
	const char *path = dosPath(name, buffer, sizeof(buffer));
	size_t length = strlen(path);
	assert(mode == SHARED_LOCK || (mode == EXCLUSIVE_LOCK && currentDir));
	lockRequests++;
	/* Another task's first save lands while the destination name resolves. */
	if (mode == EXCLUSIVE_LOCK && firstSaveDuringLock)
	{
		writeFixture(current, firstSaveDuringLock);
		firstSaveDuringLock = NULL;
	}
	if (failLibraryLock && !strcmp(path, current))
	{
		dosError = ERROR_NO_FREE_STORE;
		return 0;
	}
	if (length < 8 ? !length : !strcmp(path + length - 8, "PROGDIR:"))
		return holdLock(".", path, mode);
	if (!strcmp(path, "New:Games"))
		path = "New Games";
	return holdLock(path, path, mode);
}

const char *FilePart(const char *path)
{
	const char *name = path;
	for (; *path; path++)
		if (*path == ':' || *path == '/')
			name = path + 1;
	return name;
}

BOOL AddPart(char *path, const char *part, LONG size)
{
	size_t length = strlen(path);
	BOOL slash = length && path[length - 1] != ':' && path[length - 1] != '/';
	if (length + slash + strlen(part) >= (size_t)size)
		return FALSE;
	if (slash)
		path[length++] = '/';
	strcpy(path + length, part);
	return TRUE;
}

BOOL NameFromLock(BPTR lock, char *path, LONG size)
{
	assert(lock > 0 && lockHeld[lock - 1]);
	if (strlen(lockPaths[lock - 1]) >= (size_t)size)
	{
		dosError = ERROR_LINE_TOO_LONG;
		return FALSE;
	}
	strcpy(path, lockPaths[lock - 1]);
	return TRUE;
}

void *AllocDosObject(ULONG type, void *tags)
{
	assert(type == DOS_FIB && !tags);
	return calloc(1, sizeof(struct FileInfoBlock));
}

void FreeDosObject(ULONG type, void *object)
{
	assert(type == DOS_FIB);
	free(object);
}

BOOL Examine(BPTR lock, struct FileInfoBlock *info)
{
	assert(lock > 0 && lockHeld[lock - 1] && !lockDirectories[lock - 1]);
	const char *path = lockPaths[lock - 1];
	assert(strlen(FilePart(path)) < sizeof(info->fib_FileName));
	strcpy(info->fib_FileName, FilePart(path));
	info->fib_DirEntryType = S_ISDIR(heldLocks[lock - 1].st_mode) ? ST_USERDIR : ST_FILE;
	if (info->fib_DirEntryType == ST_USERDIR)
	{
		lockDirectories[lock - 1] = opendir(path);
		assert(lockDirectories[lock - 1]);
	}
	return TRUE;
}

BOOL ExNext(BPTR lock, struct FileInfoBlock *info)
{
	assert(lock > 0 && lockHeld[lock - 1] && lockDirectories[lock - 1]);
	struct dirent *entry;
	do
	{
		entry = readdir(lockDirectories[lock - 1]);
		if (!entry)
		{
			dosError = ERROR_NO_MORE_ENTRIES;
			return FALSE;
		}
	} while (!strcmp(entry->d_name, ".") || !strcmp(entry->d_name, ".."));

	assert(strlen(entry->d_name) < sizeof(info->fib_FileName));
	strcpy(info->fib_FileName, entry->d_name);
	char path[GAME_PATH_CAPACITY];
	strcpy(path, lockPaths[lock - 1]);
	struct stat status;
	assert(AddPart(path, entry->d_name, sizeof(path)) && stat(path, &status) == 0);
	info->fib_DirEntryType = S_ISDIR(status.st_mode) ? ST_USERDIR : ST_FILE;
	return TRUE;
}

/* Like the FFS, report a soft link's target, or ERROR_LINE_TOO_LONG when it does not fit. */
LONG ReadLink(struct MsgPort *port, BPTR lock, STRPTR name, STRPTR buffer, ULONG size)
{
	char path[2 * GAME_PATH_CAPACITY];
	struct stat info;
	assert(port == testFileLock.fl_Task && lock > 0 && lockHeld[lock - 1] && !strchr(name, '/'));
	snprintf(path, sizeof(path), "%s%s", lockPaths[lock - 1], name);
	if (readLinkError)
	{
		dosError = readLinkError;
		return -1;
	}
	if (lstat(path, &info) != 0 || !S_ISLNK(info.st_mode))
	{
		dosError = errno == ENOENT ? ERROR_OBJECT_NOT_FOUND : ERROR_OBJECT_WRONG_TYPE;
		return -1;
	}
	ssize_t length = readlink(path, buffer, size);
	if (length < 0 || (size_t)length >= size)
	{
		dosError = ERROR_LINE_TOO_LONG;
		return -1;
	}
	buffer[length] = '\0';
	return length;
}

BPTR GetProgramDir(void)
{
	return PROGRAM_LOCK;
}

LONG SameLock(BPTR left, BPTR right)
{
	struct stat program;
	assert(stat(".", &program) == 0 && right == PROGRAM_LOCK && left > 0 && lockHeld[left - 1]);
	return heldLocks[left - 1].st_dev == program.st_dev && heldLocks[left - 1].st_ino == program.st_ino ?
		LOCK_SAME : LOCK_DIFFERENT;
}

int savedListTestSetvbuf(FILE *file, char *buffer, int mode, size_t size);

/* Like OpenFromLock and SetFileSize: the stream owns the exclusive lock and empties the file. */
struct FileStream *openLockedFileStream(BPTR lock, size_t bufferSize)
{
	char path[GAME_PATH_CAPACITY];
	assert(lock > 0 && lockHeld[lock - 1] && lockExclusive[lock - 1] && currentDir && lockHeld[currentDir - 1]);
	snprintf(path, sizeof(path), "%s", lockPaths[lock - 1]);
	struct stat library;
	libraryHeldAtOpen = stat(current, &library) == 0 && heldLockOn(&library) && heldLockOn(&library) != lock;
	UnLock(lock);
	if (failLockedOpen)
	{
		dosError = ERROR_OBJECT_WRONG_TYPE;
		return NULL;
	}
	writeOpens++;
	FILE *file = fopen(path, "r+b");
	assert(file && ftruncate(fileno(file), 0) == 0 && savedListTestSetvbuf(file, NULL, _IOFBF, bufferSize) == 0);
	return fileStreamOwningFile(file, FILE_STREAM_WRITE);
}

BPTR CreateDir(const char *path)
{
	assert(!strcmp(path, drawer));
	if (mkdir(path, 0700) == 0)
		return holdLock(path, path, SHARED_LOCK);
	dosError = errno == EEXIST ? ERROR_OBJECT_EXISTS : ERROR_OBJECT_IN_USE;
	return 0;
}

void UnLock(BPTR lock)
{
	if (!lock)
		return;
	assert(lock > 0 && (size_t)lock <= sizeof(lockHeld) / sizeof(*lockHeld) && lockHeld[lock - 1]);
	if (lockDirectories[lock - 1])
	{
		assert(closedir(lockDirectories[lock - 1]) == 0);
		lockDirectories[lock - 1] = NULL;
	}
	lockHeld[lock - 1] = FALSE;
}

BPTR Open(const char *path, LONG mode)
{
	if (mode == MODE_OLDFILE)
		return (BPTR)fopen(path, "rb");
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
	if (handle != 2)
		return fclose((FILE *)handle) == 0;
	assert(handle == 2 && updateHandle && fclose(updateHandle) == 0);
	updateHandle = NULL;
	heldLock = NULL;
	return TRUE;
}

LONG Seek(BPTR file, LONG offset, LONG origin)
{
	assert(origin == OFFSET_BEGINNING);
	long position = ftell((FILE *)file);
	return position >= 0 && fseek((FILE *)file, offset, SEEK_SET) == 0 ? position : -1;
}

LONG Read(BPTR file, void *buffer, LONG length)
{
	return (LONG)fread(buffer, 1, (size_t)length, (FILE *)file);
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

FILE *savedListTestOpen(const char *name, const char *mode)
{
	/* Like MODE_NEWFILE, a write open fails while any lock is held on the same object. */
	char buffer[2 * GAME_PATH_CAPACITY];
	const char *path = dosPath(name, buffer, sizeof(buffer));
	struct stat info;
	if (mode[0] == 'w')
		writeOpens++;
	if (mode[0] == 'w' && stat(path, &info) == 0 && heldLockOn(&info))
	{
		dosError = ERROR_OBJECT_IN_USE;
		return NULL;
	}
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
	return (!fixtureIO && (failRead || failedFlush)) || ferror(file);
}

static BOOL failImportAllocation(void)
{
	if (importAllocationsBeforeFailure < 0)
		return FALSE;
	return importAllocationsBeforeFailure-- == 0;
}

void *savedListTestMalloc(size_t size)
{
	return !fixtureIO && importing && failImportAllocation() ? NULL : malloc(size);
}

void *savedListTestCalloc(size_t count, size_t size)
{
	if (fixtureIO)
		return calloc(count, size);
	if (importing)
		return failImportAllocation() ? NULL : calloc(count, size);
	if (count == 1 && size == sizeof(struct RepositoryDirectory))
		return failLocation ? NULL : calloc(count, size);
	if (count != 1 || size != sizeof(struct GameRecord))
		return calloc(count, size);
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

/* Test rows stay readable as CSV source. Encode the fixtures before the
 * transaction runs so it opens the same snapshot bytes as the native app. */
static BOOL encodeFixture(FILE *source, FILE *target)
{
	struct GameLibrary live = liveGameLibrary;
	liveGameLibrary = (struct GameLibrary){0};
	struct RepositoryDirectory *locations = NULL;
	BOOL skipped = FALSE;
	fixtureIO = TRUE;
	struct FileStream *input = fileStreamFromFile(source, FILE_STREAM_READ);
	int error = readCsvFixture(input, &skipped, &locations);
	releaseFileStream(input);
	if (!error)
	{
		struct FileStream *output = fileStreamFromFile(target, FILE_STREAM_WRITE);
		assert(writeLibrarySnapshot(output, locations, NULL, NULL));
		releaseFileStream(output);
		if (skipped)
		{
			/* Add a framed invalid payload before the final empty frame. */
			static const char badFrame[] = "\0\2\200\0\0\0";
			assert(fseek(target, -2, SEEK_END) == 0);
			assert(fwrite(badFrame, 1, sizeof(badFrame) - 1, target) == sizeof(badFrame) - 1);
		}
	}
	freeNativeRepositories(locations);
	gameLibraryClear(&liveGameLibrary);
	liveGameLibrary = live;
	fixtureIO = FALSE;
	return !error;
}

static void outputFixture(FILE *file, const char *path, const char *text)
{
	if ((!strcmp(path, current) || !strcmp(path, previous) || !strcmp(path, staged)) &&
		!strncmp(text, CSV_FIXTURE_MARKER "\n", sizeof(CSV_FIXTURE_MARKER)))
	{
		FILE *source = tmpfile();
		assert(source && fputs(text, source) >= 0 && fseek(source, 0, SEEK_SET) == 0);
		BOOL encoded = encodeFixture(source, file);
		assert(fclose(source) == 0);
		if (encoded)
			return;
	}
	assert(fputs(text, file) >= 0);
}

static void writeFixture(const char *path, const char *text)
{
	FILE *file = fopen(path, "wb");
	assert(file);
	outputFixture(file, path, text);
	assert(fclose(file) == 0);
}

/* Read a whole file, clearing the title rank hints of a snapshot. */
static unsigned char *readFixture(FILE *file, size_t *length)
{
	assert(file && fseek(file, 0, SEEK_END) == 0);
	*length = ftell(file);
	unsigned char *bytes = malloc(*length + 1);
	assert(bytes && fseek(file, 0, SEEK_SET) == 0 && fread(bytes, 1, *length, file) == *length && fclose(file) == 0);
	size_t next = sizeof(LIBRARY_SNAPSHOT_MARKER) - 1;
	if (*length < next || memcmp(bytes, LIBRARY_SNAPSHOT_MARKER, next))
		return bytes;
	for (int section = 0; section < 2; )
	{
		assert(next + 2 <= *length);
		size_t size = (size_t)bytes[next] << 8 | bytes[next + 1];
		next += 2;
		if (!size)
			section++;
		else if (section && size >= 4)
			bytes[next] = bytes[next + 1] = 0;
		next += size;
	}
	return bytes;
}

static void expectSameBytes(FILE *actual, FILE *expected)
{
	size_t actualLength, expectedLength;
	unsigned char *left = readFixture(actual, &actualLength), *right = readFixture(expected, &expectedLength);
	assert(actualLength == expectedLength && !memcmp(left, right, actualLength));
	free(left);
	free(right);
}

static void expectFixture(const char *path, const char *text)
{
	FILE *expected = tmpfile();
	assert(expected);
	outputFixture(expected, path, text);
	expectSameBytes(fopen(path, "rb"), expected);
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

static void expectAllocations(unsigned int rows, unsigned int buffers)
{
	assert(rowRequests == rows && bufferRequests == buffers);
	assert(resizeRequests == 0);
	rowRequests = bufferRequests = 0;
}

#define LIBRARY_HEADER CSV_FIXTURE_MARKER "\n"
#define EMPTY_HEADER LIBRARY_HEADER "@\n"
#define ALPHA "\"\";\"Arcade\";\"\";\"\";1992;2;\"AGA\";\"Alpha\";\"Games:Alpha.slave\";0;0;0;0;1;0;0"
#define BETA_WITH(publisher) "\"\";\"Other\";\"" publisher "\";\"\";1988;1;\"ECS\";\"Beta\";\"Games:Beta.slave\";0;0;0;0;0;0;0"
#define BETA BETA_WITH("")
#define BETA_PUBLISHED BETA_WITH("Other Studio") "\n"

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
	expectAllocations(0, 0);
	expectMissing(current);
	expectMissing(drawer);
	assert(saveSavedList(&session) == SAVED_LIST_SAVED);
	expectAllocations(0, 1);
	expectFixture(current, EMPTY_HEADER);
	expectMissing(drawer);
	expectMoves("BP");

	writeFixture(current, EMPTY_HEADER ALPHA "\r\n\r\n\n" BETA "\r\n");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectRows("Alpha", "Beta");
	expectAllocations(2, 1);
	assert(saveSavedList(&session) == SAVED_LIST_SAVED);
	expectAllocations(0, 1);
	expectFixture(current, EMPTY_HEADER ALPHA "\n" BETA "\n");
	expectMissing(drawer);
	expectMoves("BP");
	gameLibraryClear(&liveGameLibrary);

	char overlong[2001], malformed[2400];
	memset(overlong, 'x', sizeof(overlong) - 1);
	overlong[sizeof(overlong) - 1] = '\0';
	int length = snprintf(malformed, sizeof(malformed), EMPTY_HEADER ALPHA "\n0;short\n%s\n" BETA "\n", overlong);
	assert(length > 0 && (size_t)length < sizeof(malformed));
	writeFixture(current, malformed);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectRows("Alpha", "Beta");
	/* The malformed row is freed again. */
	expectAllocations(3, 1);
	assert(saveSavedList(&session) == SAVED_LIST_WARN_PROTECTED);
	assert(saveSavedList(&session) == SAVED_LIST_PROTECTED);
	expectAllocations(0, 0);
	expectMoves("");
	expectFixture(current, malformed);
	expectMissing(drawer);
	gameLibraryClear(&liveGameLibrary);
	puts("PASS: missing and clean startup permit saving, whereas skipped rows retain the valid records");
}

/* A line break reached in memory fails the staged write; the published list and a retry are unaffected. */
static void checkUnrepresentableSave(void)
{
	struct SavedListSession session = {0};
	writeFixture(current, EMPTY_HEADER ALPHA "\n");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	strcpy(liveGameLibrary.first->path, "Games:Line\nBreak.slave");
	moveCount = 0;
	moves[0] = '\0';
	assert(saveSavedList(&session) == SAVED_LIST_SAVE_FAILED);
	expectFixture(current, EMPTY_HEADER ALPHA "\n");
	expectMissing(drawer);
	strcpy(liveGameLibrary.first->path, "Games:Alpha.slave");
	assert(saveSavedList(&session) == SAVED_LIST_SAVED);
	expectFixture(current, EMPTY_HEADER ALPHA "\n");
	expectMissing(drawer);
	gameLibraryClear(&liveGameLibrary);
	rowRequests = bufferRequests = 0;
	moveCount = 0;
	moves[0] = '\0';
	puts("PASS: a line break in memory fails the save before promotion and a corrected retry saves");
}

/* A frame holds its size, the title rank, the presence mask and the present fields. */
#define ROW(rank, title, path) "\0\10\0" rank "\1\200" title "\0" path "\0"

static void writeBytes(const char *bytes, size_t length)
{
	FILE *file = fopen(current, "wb");
	assert(file && fwrite(bytes, 1, length, file) == length && fclose(file) == 0);
}

static void expectBytes(const char *bytes, size_t length)
{
	char actual[256];
	FILE *file = fopen(current, "rb");
	assert(file && fread(actual, 1, sizeof(actual), file) == length && !ferror(file) && fclose(file) == 0);
	assert(!memcmp(actual, bytes, length));
}

static void checkFraming(void)
{
	static const char valid[] = "GRWBLIB\3\0\0" ROW("\1", "A", "P") ROW("\2", "B", "Q") "\0";
	/* A short row, a text over its frame, trailing bytes and a clear mask out of range. */
	static const char damaged[] = "GRWBLIB\3\0\0" ROW("\1", "A", "P")
		/* Short header, short year, then a path missing its final NUL. */
		"\0\2\200\0" "\0\7\0\0\0\20\1\2\3" "\0\7\0\0\1\200A\0P"
		"\0\11\0\0\1\200A\0P\0x" "\0\10\0\0\200\0\0\0\0\200" "\0\10\0\0\1\200A\nP\0"
		ROW("\2", "B", "Q") "\0";
	struct SavedListSession session = {0};
	for (int caseIndex = 0; caseIndex < 3; caseIndex++)
	{
		const char *bytes = caseIndex == 1 ? damaged : valid;
		/* The string's own NUL is the last byte of the final empty frame. */
		size_t length = (caseIndex == 1 ? sizeof(damaged) : sizeof(valid)) - (caseIndex == 2);
		writeBytes(bytes, length);
		assert(loadSavedList(&session) == (caseIndex == 2 ? SAVED_LIST_READ_FAILED : SAVED_LIST_READY));
		if (caseIndex != 2)
			expectRows("A", "B");
		assert(saveSavedList(&session) == (caseIndex ? SAVED_LIST_WARN_PROTECTED : SAVED_LIST_SAVED));
		expectBytes(bytes, length);
		expectMissing(drawer);
		expectMoves(caseIndex ? "" : "BP");
		gameLibraryClear(&liveGameLibrary);
	}
	rowRequests = bufferRequests = 0;
	puts("PASS: exact binary frames round-trip, a skipped payload preserves the next row, and truncation protects the input");
}

/* Check the order and the ranks it leaves against paths joined into one string. */
static void expectTitleOrder(const char *paths)
{
	size_t count;
	struct GameRecord **ordered = orderGameTitles(liveGameLibrary.first, &count);
	assert(ordered && count == strlen(paths));
	for (size_t i = 0; i < count; i++)
		assert(ordered[i]->path[0] == paths[i] && ordered[i]->titleRank == i + 1);
	free(ordered);
}

static void checkStableTitleRanks(void)
{
	static const char valid[] = "GRWBLIB\3\0\0" ROW("\2", "B", "P") ROW("\1", "A", "Q") ROW("\3", "B", "R") "\0";
	/* Missing, repeated, distant and misplaced ranks, and equal titles out of library order. */
	static const char ranks[][3] = { {0, 0, 0}, {1, 1, 1}, {9, 1, 2}, {1, 2, 3}, {3, 1, 2} };
	enum { FIRST_RANK = 13, ROW_SIZE = 10 };
	struct SavedListSession session = {0};
	for (size_t i = 0; i < sizeof(ranks) / sizeof(*ranks); i++)
	{
		char bytes[sizeof(valid)];
		memcpy(bytes, valid, sizeof(valid));
		for (int row = 0; row < 3; row++)
			bytes[FIRST_RANK + row * ROW_SIZE] = ranks[i][row];
		writeBytes(bytes, sizeof(bytes));
		assert(loadSavedList(&session) == SAVED_LIST_READY);
		expectTitleOrder("QPR");
		assert(saveSavedList(&session) == SAVED_LIST_SAVED);
		expectMoves("BP");
		expectBytes(valid, sizeof(valid));
		gameLibraryClear(&liveGameLibrary);
	}

	/* An edit saves the last known ranks. The next order repairs them. */
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	struct GameRecord *first = liveGameLibrary.first;
	struct GameRecord draft = *first;
	draft.titleRank = 0;
	strcpy(draft.customTitle, "A");
	assert(saveEditedGameList(&session, first, &draft) == SAVED_LIST_SAVED);
	assert(first->titleRank == 2 && !first->customTitle[0]);
	expectMoves("BP");
	gameLibraryClear(&liveGameLibrary);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	first = liveGameLibrary.first;
	assert(first->titleRank == 2 && !strcmp(first->customTitle, "A") && !strcmp(first->title, "B"));
	expectTitleOrder("PQR");

	struct GameRecord *added = newGameRecord();
	assert(added);
	strcpy(added->title, "0");
	strcpy(added->path, "S");
	gameLibraryAppend(&liveGameLibrary, added);
	expectTitleOrder("SPQR");
	/* Refresh borrows the order before the removed record is forgotten. */
	first->deleted = GAME_SCAN_UNSEEN;
	expectTitleOrder("SQR");
	assert(!first->titleRank);
	forgetRemovedGames();
	expectTitleOrder("SQR");

	/* An instance number counts as part of the title it is shown with. */
	added->instance = 2;
	strcpy(added->title, "B");
	liveGameLibrary.first->instance = 1;
	strcpy(liveGameLibrary.first->title, "B");
	expectTitleOrder("RQS");
	strcpy(liveGameLibrary.first->next->title, "B (");
	expectTitleOrder("RQS");
	strcpy(liveGameLibrary.first->next->title, "B z");
	expectTitleOrder("QSR");
	gameLibraryClear(&liveGameLibrary);
	expectTitleOrder("");
	rowRequests = bufferRequests = 0;
	puts("PASS: any saved rank leads to the same stable title order, and an exact order saves unchanged");
}

static void checkStartupFailures(void)
{
	struct SavedListSession session = {0};
	writeFixture(current, EMPTY_HEADER ALPHA "\n" BETA "\n");
	readOpen = OPEN_DOS_FAILED;
	assert(loadSavedList(&session) == SAVED_LIST_READ_FAILED);
	expectAllocations(0, 0);
	readOpen = OPEN_NORMAL;

	failRead = TRUE;
	assert(loadSavedList(&session) == SAVED_LIST_READ_FAILED);
	expectAllocations(2, 1);
	failRead = FALSE;
	gameLibraryClear(&liveGameLibrary);

	rowsBeforeFailure = 1;
	assert(loadSavedList(&session) == SAVED_LIST_NO_MEMORY);
	expectAllocations(2, 1);
	rowsBeforeFailure = -1;
	gameLibraryClear(&liveGameLibrary);

	expectFixture(current, EMPTY_HEADER ALPHA "\n" BETA "\n");
	expectMissing(drawer);
	puts("PASS: open, read and record allocation failures return the startup outcomes");
}

static void checkOpenProtection(void)
{
	struct SavedListSession session = {0};
	writeFixture(current, EMPTY_HEADER ALPHA "\n");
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
	expectAllocations(0, 0);
	expectMoves("");
	expectFixture(current, EMPTY_HEADER ALPHA "\n");
	expectMissing(drawer);

	readOpen = OPEN_DOS_NO_MEMORY;
	assert(loadSavedList(&session) == SAVED_LIST_NO_MEMORY);
	assert(saveSavedList(&session) == SAVED_LIST_WARN_PROTECTED);
	readOpen = OPEN_NORMAL;
	expectAllocations(0, 0);
	expectMoves("");
	expectFixture(current, EMPTY_HEADER ALPHA "\n");
	expectMissing(drawer);
	puts("PASS: indeterminate open protects the original bytes and explicit memory errors remain recognizable");
}

static void writeScaleFixture(const char *path)
{
	static const char *const chipsets[] = { "OCS", "ECS", "AGA", "CD32", "CDTV", "RTG" };
	FILE *file = fopen(path, "wb");
	assert(file && fputs(EMPTY_HEADER, file) >= 0);
	for (int i = 1; i <= 3000; i++)
		assert(fprintf(file, "\"\";\"Genre %02d\";\"\";\"\";0;1;\"%s\";\"%s %04d\";"
			"\"SYS:ScanBench/UiLibrary/%04d/Run.slave\";0;0;%d;0;0;0;0\n", (i - 1) % 16, chipsets[(i - 1) % 6],
			i > 2992 ? "Zulu" : "Alpha", i, i, i % 4 == 0) > 0);
	assert(fclose(file) == 0);
}

static void expectScaleFixture(void)
{
	expectSameBytes(fopen(current, "rb"), fopen("oracle.snapshot", "rb"));
	expectMissing(drawer);
}

static void checkBuffering(void)
{
	writeScaleFixture("oracle.csv");
	FILE *oracle = fopen("oracle.csv", "rb");
	FILE *expected = fopen("oracle.snapshot", "wb");
	assert(oracle && expected && encodeFixture(oracle, expected));
	assert(fseek(oracle, 0, SEEK_SET) == 0 && fclose(expected) == 0);
	FILE *fixture = fopen(current, "wb");
	assert(fixture && encodeFixture(oracle, fixture) && fclose(fixture) == 0 && fclose(oracle) == 0);
	for (int fallback = 0; fallback < 2; fallback++)
	{
		struct SavedListSession session = {0};
		failBuffer = fallback;
		assert(loadSavedList(&session) == SAVED_LIST_READY);
		expectAllocations(3000, 1);
		assert(saveSavedList(&session) == SAVED_LIST_SAVED);
		expectAllocations(0, 1);
		expectScaleFixture();
		expectMoves("BP");
		gameLibraryClear(&liveGameLibrary);
	}
	failBuffer = FALSE;
	puts("PASS: 3,000 rows round-trip with one 8 KiB request per stream, including fallback");
}

static void checkReplacementFailures(void)
{
	struct SavedListSession session = {0};
	writeFixture(current, EMPTY_HEADER BETA "\n");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(1, 1);
	writeFixture(current, EMPTY_HEADER ALPHA "\n");

	failFlush = TRUE;
	assert(saveSavedList(&session) == SAVED_LIST_SAVE_FAILED && failedFlush);
	expectAllocations(0, 1);
	expectMoves("");
	expectFixture(current, EMPTY_HEADER ALPHA "\n");
	expectMissing(drawer);
	failFlush = failedFlush = FALSE;

	failPromotion = TRUE;
	assert(saveSavedList(&session) == SAVED_LIST_SAVE_FAILED);
	expectAllocations(0, 1);
	expectMoves("BPR");
	expectFixture(current, EMPTY_HEADER ALPHA "\n");
	expectMissing(drawer);

	failRollback = TRUE;
	assert(saveSavedList(&session) == SAVED_LIST_SAVE_FAILED);
	expectAllocations(0, 1);
	expectMoves("BPR");
	expectMissing(current);
	expectFixture(previous, EMPTY_HEADER ALPHA "\n");
	expectMissing(staged);
	expectMissing(writeLock);
	writeFixture(writeLock, "");
	failPromotion = failRollback = FALSE;

	assert(saveSavedList(&session) == SAVED_LIST_SAVED);
	expectAllocations(0, 1);
	expectMoves("RBP");
	expectFixture(current, EMPTY_HEADER BETA "\n");
	expectMissing(drawer);
	gameLibraryClear(&liveGameLibrary);
	puts("PASS: silent final flush error, promotion failure, failed rollback and recovery before retry preserve complete snapshots");
}

static void checkLockAndRecovery(void)
{
	struct SavedListSession writer = {0}, startup = {0};
	assert(loadSavedList(&writer) == SAVED_LIST_READY);
	expectAllocations(1, 1);
	assert(remove(current) == 0);
	assert(mkdir(drawer, 0700) == 0);
	writeFixture(previous, EMPTY_HEADER ALPHA "\n");
	writeFixture(staged, "unfinished");
	BPTR held = Open(writeLock, MODE_NEWFILE);
	unsigned int opened = readOpens;
	assert(loadSavedList(&startup) == SAVED_LIST_RECOVERY_FAILED && readOpens == opened);
	assert(saveSavedList(&writer) == SAVED_LIST_SAVE_FAILED);
	expectAllocations(0, 0);
	expectMoves("");
	expectMissing(current);
	expectFixture(previous, EMPTY_HEADER ALPHA "\n");
	expectFixture(staged, "unfinished");
	expectFixture(writeLock, "");
	gameLibraryClear(&liveGameLibrary);

	assert(Close(held));
	assert(loadSavedList(&startup) == SAVED_LIST_READY);
	expectAllocations(1, 1);
	expectMoves("R");
	expectRows("Alpha", NULL);
	expectFixture(current, EMPTY_HEADER ALPHA "\n");
	expectMissing(drawer);
	gameLibraryClear(&liveGameLibrary);
	puts("PASS: held lock blocks both recovery and replacement and stale lock permits startup recovery");
}

static void checkEditedRowSave(void)
{
	const char original[] = EMPTY_HEADER ALPHA "\n" BETA_PUBLISHED;
	const char edited[] = EMPTY_HEADER
		"\"New title\";\"Racing\";\"Team; Inc.\";\"\";1994;2;\"AGA\";\"Alpha\";\"Games:Alpha.slave\";0;0;1;0;1;0;0\n"
		BETA_PUBLISHED;
	struct SavedListSession session = {0};
	writeFixture(current, original);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(2, 1);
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
	expectAllocations(0, 1);
	expectMoves("BPR");
	expectFixture(current, original);
	assert(!*gamePublisher(game) && !game->customTitle[0] && game->year != draft.year);

	failDiscardPrevious = TRUE;
	assert(saveEditedGameList(&session, game, &draft) == SAVED_LIST_SAVED_CLEANUP_FAILED);
	failDiscardPrevious = FALSE;
	expectAllocations(0, 1);
	expectMoves("BP");
	expectFixture(current, edited);
	expectFixture(previous, original);
	assert(!*gamePublisher(game) && !game->customTitle[0] && game->year != draft.year);
	gameLibraryClear(&liveGameLibrary);

	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(2, 1);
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
	expectAllocations(0, 1);
	expectMoves("BPR");
	expectFixture(current, edited);
	assert(!strcmp(gamePublisher(game), company));

	assert(saveEditedGameList(&session, game, &draft) == SAVED_LIST_SAVED);
	expectAllocations(0, 1);
	expectMoves("BP");
	expectFixture(current, EMPTY_HEADER "\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Alpha\";\"Games:Alpha.slave\";0;0;1;0;1;0;0\n" BETA_PUBLISHED);
	assert(!strcmp(gamePublisher(game), company) && game->year == 1994);
	gameLibraryClear(&liveGameLibrary);

	writeFixture(current, EMPTY_HEADER ALPHA "\ntruncated\n");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(2, 1);
	game = liveGameLibrary.first;
	draft = *game;
	draft.year = 1994;
	draft.metadata = metadata;
	assert(saveEditedGameList(&session, game, &draft) == SAVED_LIST_WARN_PROTECTED);
	assert(saveEditedGameList(&session, game, &draft) == SAVED_LIST_PROTECTED);
	expectAllocations(0, 0);
	expectMoves("");
	expectFixture(current, EMPTY_HEADER ALPHA "\ntruncated\n");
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
	expectAllocations(1, 1);
	expectRows("Alpha", NULL);
	expectMoves("");
	expectFixture(current, EMPTY_HEADER ALPHA "\n");
	expectMissing(drawer);
	gameLibraryClear(&liveGameLibrary);

	assert(mkdir(drawer, 0700) == 0);
	writeFixture(previous, EMPTY_HEADER BETA "\n");
	writeFixture(writeLock, "");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(1, 1);
	expectRows("Alpha", NULL);
	expectMoves("");
	expectFixture(current, EMPTY_HEADER ALPHA "\n");
	expectMissing(drawer);
	gameLibraryClear(&liveGameLibrary);

	assert(remove(current) == 0 && mkdir(drawer, 0700) == 0);
	writeFixture(previous, EMPTY_HEADER BETA "\n");
	writeFixture(staged, "unfinished");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(1, 1);
	expectMoves("R");
	expectRows("Beta", NULL);
	expectFixture(current, EMPTY_HEADER BETA "\n");
	expectMissing(drawer);
	assert(saveSavedList(&session) == SAVED_LIST_SAVED);
	expectAllocations(0, 1);
	expectMoves("BP");
	expectFixture(current, EMPTY_HEADER BETA "\n");
	expectMissing(drawer);
	gameLibraryClear(&liveGameLibrary);
	puts("PASS: startup keeps a complete current list, restores the previous list and clears interrupted saves");
}

static void checkLocationHeader(void)
{
	static const char literal[] = LIBRARY_HEADER "PAssign:Games\"; A\nDOffline:Games\"; A\nPAnother:Drawer\nD\n@\n";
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
	expectAllocations(0, 2);

	failLocation = TRUE;
	assert(loadSavedList(&session) == SAVED_LIST_NO_MEMORY && session.repositories == first);
	failLocation = FALSE;
	expectAllocations(0, 1);

	const char *const invalid[] = {
		LIBRARY_HEADER "P\nDUnknown:\n@\n",
		LIBRARY_HEADER "PAssign:Some\rthing\nDOffline:Some\n@\n",
		LIBRARY_HEADER "PAssign:Some\nPart\nDOffline:Some\n@\n",
		LIBRARY_HEADER "PAssign:Some\nPAssign:Other\n@\n",
		LIBRARY_HEADER "PAssign:Some\nDOffline:Some\n",
		"GameRunWB libr", "@locations\n@\n", "GameRunWB library 2\n@\n", LIBRARY_HEADER, "@\n" ALPHA "\n"
	};
	for (size_t i = 0; i < sizeof(invalid) / sizeof(*invalid); i++)
	{
		writeFixture(current, invalid[i]);
		assert(loadSavedList(&session) == SAVED_LIST_READ_FAILED && session.repositories == first);
		assert(saveSavedList(&session) == SAVED_LIST_WARN_PROTECTED);
		expectFixture(current, invalid[i]);
		expectAllocations(0, 1);
	}

	static const char nul[] = LIBRARY_HEADER "PAssign:Bad\0Name\nD\n@\n";
	FILE *file = fopen(current, "wb");
	assert(file && fwrite(nul, 1, sizeof(nul) - 1, file) == sizeof(nul) - 1 && fclose(file) == 0);
	assert(loadSavedList(&session) == SAVED_LIST_READ_FAILED && session.repositories == first);
	expectAllocations(0, 1);

	enum { PATH_AT = sizeof(LIBRARY_HEADER "P") - 1 };
	char longest[PATH_AT + GAME_PATH_CAPACITY + 8];
	memcpy(longest, LIBRARY_HEADER "P", PATH_AT);
	memset(longest + PATH_AT, 'x', GAME_PATH_CAPACITY);
	strcpy(longest + PATH_AT + GAME_PATH_CAPACITY, "\nD\n@\n");
	writeFixture(current, longest);
	assert(loadSavedList(&session) == SAVED_LIST_READ_FAILED && session.repositories == first);
	expectAllocations(0, 1);
	strcpy(longest + PATH_AT + GAME_PATH_CAPACITY - 1, "\nD\n@\n");
	writeFixture(current, longest);
	assert(loadSavedList(&session) == SAVED_LIST_READY &&
		strlen(session.repositories->path) == GAME_PATH_CAPACITY - 1);
	expectAllocations(0, 1);
	freeNativeRepositories(session.repositories);
	assert(remove(current) == 0);
	puts("PASS: ordered literal headers, one stream, bounded paths, malformed pairs and header allocation protection");
}

static void checkAtomicLocationsAndStandalone(void)
{
	static const char before[] = LIBRARY_HEADER "POld:Games\nDOld:Games\n@\n" ALPHA "\n" BETA_PUBLISHED;
	static const char after[] =
		LIBRARY_HEADER "PNew:Games\nDVolume:Games\n@\n"
		"\"\";\"Other\";\"Other Studio\";\"\";1988;1;\"ECS\";\"Beta\";\"Games:Beta.slave\";0;-1;0;0;0;0;0\n";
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
	expectAllocations(2, 3);
	assert(liveGameLibrary.first == alpha && alpha->deleted == GAME_SCAN_UNSEEN);
	forgetRemovedGames();
	assert(liveGameLibrary.first == beta && liveGameLibrary.last == beta);
	gameLibraryClear(&liveGameLibrary);

	assert(loadSavedList(&session) == SAVED_LIST_READY);
	beta = liveGameLibrary.first;
	assert(beta && !beta->next && gameIsStandalone(beta));
	assert(!strcmp(session.repositories->resolved, "Volume:Games"));
	const char executable[] = "Games:Beta.slave";
	writeFixture(executable, "game executable");
	failPromotion = TRUE;
	assert(saveRemovedStandaloneGame(&session, beta) == SAVED_LIST_SAVE_FAILED);
	assert(liveGameLibrary.first == beta && !strcmp(gamePublisher(beta), "Other Studio"));
	expectMoves("BPR");
	expectFixture(current, after);
	failPromotion = FALSE;
	failDiscardPrevious = TRUE;
	assert(saveRemovedStandaloneGame(&session, beta) == SAVED_LIST_SAVED_CLEANUP_FAILED);
	failDiscardPrevious = FALSE;
	assert(liveGameLibrary.first == beta && gameIsStandalone(beta));
	assert(!strcmp(gamePublisher(beta), "Other Studio"));
	expectFixture(previous, after);
	beta->deleted = GAME_SCAN_UNSEEN;
	forgetRemovedGames();
	assert(!liveGameLibrary.first && !liveGameLibrary.last);
	expectMoves("BP");
	expectFixture(executable, "game executable");
	expectAllocations(1, 3);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	assert(!liveGameLibrary.first);
	assert(!strcmp(session.repositories->path, "New:Games"));
	expectAllocations(0, 1);
	freeNativeRepositories(session.repositories);
	gameLibraryClear(&liveGameLibrary);
	puts("PASS: atomic location recovery, removed and standalone rows forgotten after save, Publisher cleanup and restart");
}

static void checkScanRollback(void)
{
#define KEPT_ROW "\"\";\"Arcade\";\"\";\"\";1992;2;\"AGA\";\"Kept\";\"Kept/Kept.slave\";0;0;1;0;7;1;0\n"
#define TOOL_ROW "\"\";\"Other\";\"\";\"\";0;0;\"\";\"Tool\";\"Work:Tool\";0;-1;0;0;2;0;0\n"
	static const char before[] = LIBRARY_HEADER "PKept\nDKept\nPOld\nDOld\n@\n"
		KEPT_ROW
		"\"\";\"Other\";\"\";\"\";0;0;\"\";\"Old\";\"Old/Old.slave\";0;0;0;0;3;0;0\n"
		TOOL_ROW;
	static const char after[] = LIBRARY_HEADER "PKept\nDKept\nPNew:Games\nDNew Games\n@\n"
		KEPT_ROW TOOL_ROW
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"New Games\";\"New Games/New.slave\";0;0;0;0;0;0;0\n";
#undef KEPT_ROW
#undef TOOL_ROW

	assert(mkdir("Kept", 0700) == 0 && mkdir("New Games", 0700) == 0);
	writeFixture("Kept/Kept.slave", "");
	writeFixture("New Games/New.slave", "");
	writeFixture(current, before);
	struct SavedListSession session = {0};
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	struct RepositoryDirectory *original = session.repositories;
	struct RepositoryDirectory *keptRoot = calloc(1, sizeof(*keptRoot));
	struct RepositoryDirectory *newRoot = calloc(1, sizeof(*newRoot));
	assert(keptRoot && newRoot);
	strcpy(keptRoot->path, "Kept");
	strcpy(keptRoot->resolved, "Kept");
	strcpy(newRoot->path, "New:Games");
	keptRoot->next = newRoot;
	struct RepositoryDraft draft = { .first = keptRoot, .hadLocations = TRUE, .changed = TRUE };
	struct GameRecord *kept = liveGameLibrary.first;
	struct GameRecord *old = kept->next;
	struct GameRecord *tool = old->next;

	failPromotion = TRUE;
	struct RepositoryScanResult result = scanAndSaveRepositories(&session, &draft, NULL);
	failPromotion = FALSE;
	assert(!result.error && result.added == 0 && result.save == SAVED_LIST_SAVE_FAILED);
	assert(session.repositories == original && !strcmp(original->next->path, "Old"));
	assert(draft.first == keptRoot && keptRoot->next == newRoot && !newRoot->next);
	assert(liveGameLibrary.first == kept && kept->next == old && old->next == tool);
	assert(liveGameLibrary.last == tool && !tool->next);
	assert(kept->deleted == GAME_SCANNED && kept->playCount == 7);
	assert(old->deleted == GAME_SCANNED && old->playCount == 3);
	assert(gameIsStandalone(tool) && tool->playCount == 2);
	expectMoves("BPR");
	expectFixture(current, before);
	expectMissing(staged);
	expectMissing(previous);
	expectMissing(writeLock);
	expectNoLocks();

	result = scanAndSaveRepositories(&session, &draft, NULL);
	assert(!result.error && result.added == 1 && result.save == SAVED_LIST_SAVED);
	assert(session.repositories == keptRoot && keptRoot->next == newRoot && !draft.first);
	assert(old->deleted == GAME_SCAN_UNSEEN && tool->next == liveGameLibrary.last);
	expectMoves("BP");
	expectFixture(current, after);
	expectNoLocks();

	forgetRemovedGames();
	assert(kept->next == tool && !strcmp(tool->next->path, "New Games/New.slave"));
	gameLibraryClear(&liveGameLibrary);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	assert(!strcmp(session.repositories->next->resolved, "New Games"));
	kept = liveGameLibrary.first;
	tool = kept->next;
	assert(kept->playCount == 7 && kept->recentlyPlayed && gameIsStandalone(tool) && tool->playCount == 2);
	assert(tool->next == liveGameLibrary.last && !strcmp(tool->next->path, "New Games/New.slave"));
	freeNativeRepositories(session.repositories);
	gameLibraryClear(&liveGameLibrary);
	rowRequests = resizeRequests = bufferRequests = 0;
	puts("PASS: failed repository scan promotion restores the library and locations, and retry commits and reloads");
}

#define BACKUP_MARKER GAME_DATA_BACKUP_MARKER "\n"
enum { CSV_LIMIT_ROW = 1024 };
#define BACKUP_PUNCTUATED "\"Custom; \"\"Title\"\"\";\"Arcade\";\"Pub; \"\"Co\"\"\";\"Dev, Ltd\";1992;2;\"AGA\";" \
	"\"Semi; \"\"Quoted\"\", Alpha's\";\"Games:Semi; \"\"A\"\"/Alpha's.slave\";0;0;3;5;7;1;18\n"
#define BACKUP_HIDDEN "\"\";\"Other\";\"\";\"\";0;0;\"\";\"Hidden\";\"Games:Hidden/Hidden.slave\";0;0;0;1;0;0;0\n"
#define BACKUP_SHORT "\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Short\";\"Short.slave\";0;0;0;0;0;0;127\n"
#define BACKUP_STANDALONE "\"\";\"Unknown\";\"Solo\";\"\";0;0;\"\";\"Tool\";\"Work:Tool\";0;0;1;0;2;0;0\n"
#define BACKUP_REMOVED "\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Gone\";\"Games:Gone.slave\";0;0;0;0;0;0;0\n"

static long backUp(const char *path)
{
	long games = writeGameDataBackup(path);
	assert(!currentDir);
	expectNoLocks();
	expectMoves("");
	expectMissing(drawer);
	return games;
}

static void checkGameDataBackup(void)
{
	static const char library[] = LIBRARY_HEADER "PGames:\nDGames:\n@\n" BACKUP_PUNCTUATED BACKUP_HIDDEN
		BACKUP_REMOVED BACKUP_SHORT BACKUP_STANDALONE BACKUP_REMOVED;
	static const char backup[] = BACKUP_MARKER BACKUP_PUNCTUATED BACKUP_HIDDEN BACKUP_SHORT
		"\"\";\"Unknown\";\"Solo\";\"\";0;0;\"\";\"Tool\";\"Work:Tool\";0;-1;1;0;2;0;0\n";
	static const char target[] = "backup.csv";
	struct SavedListSession session = {0};
	writeFixture(current, library);
	rowRequests = resizeRequests = bufferRequests = 0;
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(6, 1);
	struct GameRecord *row = liveGameLibrary.first->next->next;
	row->deleted = GAME_SCAN_UNSEEN;
	row->next->next->deleted = GAME_STANDALONE;
	row->next->next->next->deleted = GAME_SCAN_RETARGET_SEEN;

	writeFixture(target, BACKUP_MARKER BACKUP_PUNCTUATED BACKUP_PUNCTUATED BACKUP_PUNCTUATED BACKUP_PUNCTUATED);
	assert(backUp(target) == 4);
	expectFixture(target, backup);
	expectFixture(current, library);
	expectAllocations(0, 1);

	/* Equivalent paths of an existing library are refused before the backup opens. */
	assert(link(current, "library-link.csv") == 0 && symlink(current, "library-alias.csv") == 0);
	const char *const equivalents[] = { current, "./" SAVED_LIST_FILE, "library-link.csv", "library-alias.csv" };
	writeOpens = 0;
	for (size_t i = 0; i < sizeof(equivalents) / sizeof(*equivalents); i++)
	{
		assert(backUp(equivalents[i]) == -1);
		expectFixture(current, library);
	}
	assert(writeOpens == 0);
	assert(remove("library-link.csv") == 0 && remove("library-alias.csv") == 0);
	expectAllocations(0, 0);

	assert(backUp("Missing/backup.csv") == -1);
	expectMissing("Missing");
	failFlush = TRUE;
	assert(backUp(target) == -1);
	failFlush = failedFlush = FALSE;
	expectFixture(current, library);
	expectAllocations(0, 1);

	/* The longest native fields keep their bytes in the backup. */
	char longest[CSV_LIMIT_ROW], text[5][GAME_PATH_CAPACITY];
	memset(text, 0, sizeof(text));
	memset(text[0], 't', GAME_TITLE_CAPACITY - 1);
	memset(text[1], 'p', GAME_PATH_CAPACITY - 1);
	memset(text[2], 'c', GAME_PUBLISHER_CAPACITY - 1);
	memset(text[3], 'g', GAME_GENRE_CAPACITY - 1);
	memset(text[4], 'h', GAME_CHIPSET_CAPACITY - 1);
	int length = snprintf(longest, sizeof(longest), EMPTY_HEADER "\"%s\";\"%s\";\"%s\";\"%s\";"
		"-2147483648;2147483647;\"%s\";\"%s\";\"%s\";-2147483648;-1;2147483647;0;0;0;127\n",
		text[0], text[3], text[2], text[2], text[4], text[0], text[1]);
	assert(length > 0 && (size_t)length < sizeof(longest));
	gameLibraryClear(&liveGameLibrary);
	writeFixture(current, longest);
	assert(loadSavedList(&session) == SAVED_LIST_READY && liveGameLibrary.first && !liveGameLibrary.first->next);
	assert(backUp(target) == 1);
	char *rowStart = strchr(strchr(longest, '\n') + 1, '\n') + 1;
	char expected[CSV_LIMIT_ROW];
	snprintf(expected, sizeof(expected), BACKUP_MARKER "%s", rowStart);
	expectFixture(target, expected);
	expectAllocations(1, 2);

	/* A saved list that exists but cannot be locked refuses every backup. */
	failLibraryLock = TRUE;
	assert(backUp(target) == -1);
	failLibraryLock = FALSE;
	expectFixture(target, expected);
	expectFixture(current, longest);

	gameLibraryClear(&liveGameLibrary);
	assert(backUp(target) == 0);
	expectFixture(target, BACKUP_MARKER);
	expectFixture(current, longest);
	expectAllocations(0, 1);

	/* Before the saved list exists, its name stays reserved in the program drawer under any spelling. */
	writeFixture(current, LIBRARY_HEADER "@\n" BACKUP_PUNCTUATED);
	gameLibraryClear(&liveGameLibrary);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	assert(remove(current) == 0 && symlink(".", "Install") == 0 && mkdir("Other", 0700) == 0);
	const char *const reserved[] = { current, "PROGDIR:Games_Data.SNAPSHOT", SAVED_LIST_NAME,
		"Install/GAMES_DATA.snapshot", "Missing/" SAVED_LIST_NAME };
	writeOpens = 0;
	for (size_t i = 0; i < sizeof(reserved) / sizeof(*reserved); i++)
	{
		assert(backUp(reserved[i]) == -1);
		expectMissing(reserved[i]);
	}
	assert(writeOpens == 0);
	expectMissing("Missing");

	/* Soft links that could lead to the absent saved list are refused, even past the ReadLink buffer. */
	char longLink[2 * GAME_PATH_CAPACITY] = "";
	while (strlen(longLink) <= GAME_PATH_CAPACITY)
		strcat(longLink, "./");
	strcat(longLink, "../" SAVED_LIST_FILE);
	assert(symlink("../" SAVED_LIST_FILE, "Other/alias.csv") == 0 && symlink("alias.csv", "Other/chain.csv") == 0 &&
		symlink(longLink, "Other/long.csv") == 0);
	const char *const aliases[] = { "Other/alias.csv", "Other/chain.csv", "Other/long.csv" };
	writeOpens = 0;
	for (size_t i = 0; i < sizeof(aliases) / sizeof(*aliases); i++)
	{
		assert(backUp(aliases[i]) == -1);
		expectMissing(current);
		assert(remove(aliases[i]) == 0);
	}

	/* Only the drawer's definite report of no such link lets a new file be created. */
	readLinkError = ERROR_NO_FREE_STORE;
	assert(backUp("Other/fresh.csv") == -1);
	readLinkError = 0;
	expectMissing("Other/fresh.csv");
	assert(writeOpens == 0);

	/* A soft link resolved to an existing unrelated file opens that file from its lock. */
	struct stat info;
	writeFixture("Other/existing.csv", BACKUP_MARKER BACKUP_PUNCTUATED BACKUP_PUNCTUATED);
	assert(symlink("existing.csv", "Other/unrelated.csv") == 0);
	failLockedOpen = TRUE;
	assert(backUp("Other/unrelated.csv") == -1);
	failLockedOpen = FALSE;
	expectFixture("Other/existing.csv", BACKUP_MARKER BACKUP_PUNCTUATED BACKUP_PUNCTUATED);
	assert(writeOpens == 0 && backUp("Other/unrelated.csv") == 1 && writeOpens == 1);
	expectFixture("Other/existing.csv", BACKUP_MARKER BACKUP_PUNCTUATED);
	assert(lstat("Other/unrelated.csv", &info) == 0 && S_ISLNK(info.st_mode));
	assert(!libraryHeldAtOpen);

	/* A first save reached through the alias during resolution refuses with no open; a distinct one stays locked. */
	assert(symlink("../" SAVED_LIST_FILE, "Other/alias.csv") == 0);
	firstSaveDuringLock = EMPTY_HEADER;
	assert(backUp("Other/alias.csv") == -1 && !firstSaveDuringLock && writeOpens == 1);
	expectFixture(current, EMPTY_HEADER);
	assert(remove(current) == 0 && remove("Other/alias.csv") == 0);
	firstSaveDuringLock = EMPTY_HEADER;
	assert(backUp("Other/unrelated.csv") == 1 && writeOpens == 2 && libraryHeldAtOpen);
	expectFixture("Other/existing.csv", BACKUP_MARKER BACKUP_PUNCTUATED);
	expectFixture(current, EMPTY_HEADER);
	assert(remove(current) == 0 && remove("Other/unrelated.csv") == 0 && remove("Other/existing.csv") == 0);

	/* The RAM handler reports a missing name to ReadLink as the wrong type, which is not a link. */
	readLinkError = ERROR_OBJECT_WRONG_TYPE;
	assert(backUp("Other/fresh.csv") == 1 && writeOpens == 3);
	readLinkError = 0;
	expectFixture("Other/fresh.csv", BACKUP_MARKER BACKUP_PUNCTUATED);
	assert(remove("Other/fresh.csv") == 0);
	expectMissing(current);

	/* Paths longer than the native capacity are refused before any lock or file. */
	char oversize[GAME_PATH_CAPACITY + 1] = "Other/";
	memset(oversize + 6, 'x', GAME_PATH_CAPACITY - 7);
	lockRequests = 0;
	assert(backUp(oversize) == 1);
	expectFixture(oversize, BACKUP_MARKER BACKUP_PUNCTUATED);
	assert(remove(oversize) == 0 && lockRequests == 3);
	oversize[GAME_PATH_CAPACITY - 1] = 'x';
	lockRequests = 0;
	assert(backUp(oversize) == -1 && lockRequests == 0);
	expectMissing(oversize);
	const char *const allowed[] = { "Other/" SAVED_LIST_NAME, "PROGDIR:" SAVED_LIST_NAME ".bak", "PROGDIR:gameslist.csv" };
	for (size_t i = 0; i < sizeof(allowed) / sizeof(*allowed); i++)
	{
		assert(backUp(allowed[i]) == 1);
		expectFixture(allowed[i], BACKUP_MARKER BACKUP_PUNCTUATED);
		assert(remove(allowed[i]) == 0);
	}
	gameLibraryClear(&liveGameLibrary);
	assert(backUp(target) == 0);
	expectFixture(target, BACKUP_MARKER);
	expectMissing(current);
	assert(remove(target) == 0 && remove("Install") == 0 && rmdir("Other") == 0);
	freeNativeRepositories(session.repositories);
	puts("PASS: game data backup writes active native rows after the marker, refuses the library and reports failures");
}

static const char catalogue[] = "metadata.csv";

static struct MetadataImportResult runImport(struct SavedListSession *session)
{
	importing = TRUE;
	SetIoErr(0);
	struct MetadataImportResult result = importGameData(session, catalogue, FALSE);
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
	unsigned char cleared = stageGameInfoEdit(draft, game, shownTitle, editedTitle, publisher, developer);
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

static void checkMixedEditorClears(void)
{
	/* A stored override can carry an explicit clear. An unrelated edit
	 * must preserve that bit, even while restoring other fields. */
	struct GameRecord game = { .customTitle = "Mine", .genre = "Action", .year = 1992 };
	game.metadata = copyGameMetadata("Publisher", "", GAME_CLEAR_TITLE | GAME_CLEAR_PLAYERS);
	assert(game.metadata);
	assert(gamePresentFields(&game) ==
		(GAME_CLEAR_TITLE | GAME_CLEAR_GENRE | GAME_CLEAR_YEAR | GAME_CLEAR_PUBLISHER));
	struct GameRecord draft = game;
	strcpy(draft.genre, "Unknown");
	draft.players = 2;
	unsigned char clears = stageGameInfoEdit(&draft, &game, "Mine", "Mine", "", "Developer");
	assert(clears == (GAME_CLEAR_TITLE | GAME_CLEAR_GENRE | GAME_CLEAR_PUBLISHER));
	assert(!strcmp(draft.customTitle, "Mine"));
	free(game.metadata);
}

static void checkEditorImportIntent(void)
{
	const char discovered[] = "Discovered", instanceTitle[] = "Discovered [2]";
	struct SavedListSession session = {0};
	writeFixture(current, EMPTY_HEADER
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Discovered\";\"Games:Intent_v1/Inner/Demo.slave\";2;0;1;0;0;0;0\n");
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

#define IMPORT_GAME(path, membership, customTitle, publisher, developer, mask) \
	"\"" customTitle "\";\"Unknown\";\"" publisher "\";\"" developer "\";0;0;\"\";\"Discovered\";\"" path "\";0;" \
	membership ";1;1;7;1;" mask "\n"

static void checkMetadataImport(void)
{
	const char before[] = LIBRARY_HEADER "PAssign:Games\nDGames:Games\n@\n"
		IMPORT_GAME("Games:Lib/Alpha_v1_1/Inner/Demo.slave", "0", "Manual title", "Manual Publisher", "", "0")
		IMPORT_GAME("Games:Else/alpha_v1_1/INNER/DEMO.SLAVE", "0", "", "", "", "0")
		IMPORT_GAME("Games:Lib/Alpha_v1_2/Inner/Demo.slave", "0", "", "", "", "0")
		IMPORT_GAME("Games:Lib/Beta_v1/Inner/Demo.slave", "0", "", "", "", "0")
		IMPORT_GAME("Games:Lib/Alpha_v1_1/Wrong/Demo.slave", "0", "", "", "", "0")
		IMPORT_GAME("Games:Lib/Alpha_v1_1/Inner/Other.slave", "0", "", "", "", "0")
		IMPORT_GAME("Manual:Alpha_v1_1/Inner/Demo.slave", "-1", "", "", "", "0")
		IMPORT_GAME("Games:Gamma_v1/Inner/Demo.slave", "0", "", "", "", "0")
		IMPORT_GAME("Games:Same/Delta_v1/Inner/Demo.slave", "0", "", "", "", "0")
		IMPORT_GAME("games:same/DELTA_v1/inner/Demo.slave", "0", "", "", "", "0")
		IMPORT_GAME("Games:Mask_v1/Inner/Demo.slave", "0", "", "", "", "127")
		IMPORT_GAME("Games:Life_v1/Inner/Demo.slave", "0", "", "", "", "0");
	const char after[] = LIBRARY_HEADER "PAssign:Games\nDGames:Games\n@\n"
		"\"Manual title\";\"Racing\";\"Manual Publisher\";\"Caf\xe9 Studio\";1994;2;\"ECS\";\"Discovered\";\"Games:Lib/Alpha_v1_1/Inner/Demo.slave\";0;0;1;1;7;1;0\n"
		"\"Catalogue title\";\"Racing\";\"Publisher\";\"Caf\xe9 Studio\";1994;2;\"ECS\";\"Discovered\";\"Games:Else/alpha_v1_1/INNER/DEMO.SLAVE\";0;0;1;1;7;1;0\n"
		IMPORT_GAME("Games:Lib/Alpha_v1_2/Inner/Demo.slave", "0", "", "", "", "0")
		IMPORT_GAME("Games:Lib/Beta_v1/Inner/Demo.slave", "0", "", "", "", "0")
		IMPORT_GAME("Games:Lib/Alpha_v1_1/Wrong/Demo.slave", "0", "", "", "", "0")
		IMPORT_GAME("Games:Lib/Alpha_v1_1/Inner/Other.slave", "0", "", "", "", "0")
		IMPORT_GAME("Manual:Alpha_v1_1/Inner/Demo.slave", "-1", "", "", "", "0")
		IMPORT_GAME("Games:Gamma_v1/Inner/Demo.slave", "0", "", "", "", "0")
		IMPORT_GAME("Games:Same/Delta_v1/Inner/Demo.slave", "0", "", "", "", "0")
		IMPORT_GAME("games:same/DELTA_v1/inner/Demo.slave", "0", "", "", "", "0")
		IMPORT_GAME("Games:Mask_v1/Inner/Demo.slave", "0", "", "", "", "127")
		IMPORT_GAME("Games:Life_v1/Inner/Demo.slave", "0", "", "", "Developer only", "0");
	struct SavedListSession session = {0};
	writeFixture(current, before);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	expectAllocations(12, 1);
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
	/* Deny each staging allocation in turn, including the second game using the same
	 * catalogue row. Stop at the first save attempt and fail its flush. */
	failFlush = TRUE;
	for (int allocations = 0; allocations < 32; allocations++)
	{
		importAllocationsBeforeFailure = allocations;
		result = runImport(&session);
		if (importAllocationsBeforeFailure >= 0) /* No allocation was denied. */
			break;
		assert(result.error == ERROR_NO_FREE_STORE && !result.updated);
		expectMoves("");
		expectFixture(current, before);
		expectCredits(game, "Manual Publisher", "");
		assert(!game->year && !game->next->customTitle[0]);
		assert(!game->next->metadata && !liveGameLibrary.last->metadata);
	}
	importAllocationsBeforeFailure = -1;
	assert(failedFlush);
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
	char protectedFixture[4096];
	int protectedLength = snprintf(protectedFixture, sizeof(protectedFixture), "%sbroken\n", before);
	assert(protectedLength > 0 && (size_t)protectedLength < sizeof(protectedFixture));
	writeFixture(current, protectedFixture);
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

static const char restoreFile[] = "restore.csv";

static struct MetadataImportResult runRestore(struct SavedListSession *session)
{
	importing = TRUE;
	SetIoErr(0);
	struct MetadataImportResult result = importGameData(session, restoreFile, TRUE);
	importing = FALSE;
	return result;
}

/* The backup writer encodes every decoded active row in library order. */
static void expectLibrary(const char *rows)
{
	static const char check[] = "check.csv";
	char expected[4096];
	assert(snprintf(expected, sizeof(expected), "%s%s", BACKUP_MARKER, rows) < (int)sizeof(expected));
	assert(writeGameDataBackup(check) >= 0);
	expectFixture(check, expected);
	assert(remove(check) == 0);
}

/* Count the allocations an import needs, failing each earlier one without changing anything. */
static int importAllocations(struct SavedListSession *session, int expectedUpdates)
{
	for (int allocations = 0;; allocations++)
	{
		importAllocationsBeforeFailure = allocations;
		struct MetadataImportResult result = runImport(session);
		if (!result.error)
		{
			importAllocationsBeforeFailure = -1;
			assert((int)result.updated == expectedUpdates);
			return allocations;
		}
		assert(result.error == ERROR_NO_FREE_STORE && !result.updated);
		expectMoves("");
	}
}

/*
 * A catalogue never changes a play count or offers the discovered title as an override.
 * Only a matching game that fills a credit copies the catalogue credits.
 */
static void checkCatalogueGaps(void)
{
#define GAPS_ROW(genre, playCount) \
	"\"\";\"" genre "\";\"P\";\"D\";0;0;\"\";\"Same\";\"Games:Same_v1/S/S.slave\";0;0;0;0;" playCount ";0;0\n"
	static const char before[] = EMPTY_HEADER GAPS_ROW("Unknown", "-2");
	struct SavedListSession session = {0};
	writeFixture(current, before);
	assert(loadSavedList(&session) == SAVED_LIST_READY);

	FILE *file = fopen(catalogue, "wb");
	assert(file);
	catalogueRow(file, "Same_v1.lha", "S", "S.slave", "Same", "", "Other P", "Other D", "", "", "", "\n");
	assert(fclose(file) == 0);
	int matched = importAllocations(&session, 0);
	file = fopen(catalogue, "wb");
	assert(file);
	catalogueRow(file, "None_v1.lha", "N", "N.slave", "None", "", "Publisher", "Developer", "", "", "", "\n");
	catalogueRow(file, "Same_v1.lha", "S", "S.slave", "Same", "", "Other P", "Other D", "", "", "", "\n");
	assert(fclose(file) == 0);
	assert(importAllocations(&session, 0) == matched);
	expectFixture(current, before);

	/* Even with the same drawer and slave, a different archive offers nothing.
	 * An oversized field still counts as skipped, and a valid unmatched row
	 * still makes the catalogue supported. */
	char genre[GAME_GENRE_CAPACITY + 1];
	memset(genre, 'G', sizeof(genre) - 1);
	genre[sizeof(genre) - 1] = '\0';
	file = fopen(catalogue, "wb");
	assert(file);
	catalogueRow(file, "Other_v1.lha", "S", "S.slave", "Other", genre, "", "", "", "", "", "\n");
	assert(fclose(file) == 0);
	struct MetadataImportResult result = runImport(&session);
	assert(result.error == ERROR_OBJECT_WRONG_TYPE && result.skipped == 1 && !result.updated);
	file = fopen(catalogue, "ab");
	assert(file);
	catalogueRow(file, "Other_v2.lha", "S", "S.slave", "Other", genre + 1, "", "", "1994", "2", "AGA", "\n");
	assert(fclose(file) == 0);
	result = runImport(&session);
	assert(!result.error && result.skipped == 1 && !result.updated && result.save == SAVED_LIST_SAVED);
	expectMoves("");
	expectFixture(current, before);

	file = fopen(catalogue, "ab");
	assert(file);
	catalogueRow(file, "Same_v1.lha", "S", "S.slave", "Same", "Action", "", "", "", "", "", "\n");
	assert(fclose(file) == 0);
	result = runImport(&session);
	assert(!result.error && result.skipped == 1 && result.updated == 1 && result.save == SAVED_LIST_SAVED);
	expectMoves("BP");
	expectFixture(current, EMPTY_HEADER GAPS_ROW("Action", "-2"));
#undef GAPS_ROW

	freeNativeRepositories(session.repositories);
	gameLibraryClear(&liveGameLibrary);
	assert(remove(catalogue) == 0 && remove(current) == 0);
	rowRequests = bufferRequests = 0;
	puts("PASS: catalogue import keeps play counts and discovered titles and copies credits only to fill them");
}

#define VERSION_GAME(title, path, clears) \
	"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"" title "\";\"Games:" path "\";0;0;0;0;0;0;" clears "\n"

/*
 * A unique exact installation wins. Otherwise a unique installation whose archive differs only
 * in its one version fills gaps. Ambiguity, either way, offers nothing, whatever the row order.
 */
static void checkVersionFallback(void)
{
	static const char before[] = EMPTY_HEADER
		VERSION_GAME("Superfrog", "Superfrog_v1.9_0035/Superfrog/Superfrog.slave", "0")
		VERSION_GAME("Superfrog", "Superfrog_v1.9_0035/Superfrog/SuperfrogIntro.slave", "0")
		VERSION_GAME("Exact", "Exact_v2_01/E/E.slave", "0")
		VERSION_GAME("Twice", "Twice_v3_01/T/T.slave", "0")
		VERSION_GAME("Variant", "Variant_v1_AGA/V/V.slave", "0")
		VERSION_GAME("Release", "Release_v1_0001/R/R.slave", "0")
		VERSION_GAME("Case", "CASE_V1.2b_X/Inner/C.slave", "0")
		VERSION_GAME("Moved", "Moved_v1/D/D.slave", "0")
		VERSION_GAME("Dup", "Dup_v1/D/D.slave", "0")
		VERSION_GAME("Dup", "dup_V1/d/D.slave", "0")
		VERSION_GAME("Odd", "Odd_v1-a_1/O/O.slave", "0")
		VERSION_GAME("Two", "Two_v2_v1_1234/W/W.slave", "0")
		VERSION_GAME("Gap", "Gap_v1_x_v2/G/G.slave", "0")
		VERSION_GAME("Clear", "Clear_v1/C/C.slave", "127")
		VERSION_GAME("Big", "Big_v1/B/B.slave", "0")
		VERSION_GAME("Huge", "Huge_v1/H/H.slave", "0");
	/* Oversized credits offer nothing, but the row still matches. */
	char tooLong[GAME_PUBLISHER_CAPACITY + 1];
	memset(tooLong, 'D', sizeof(tooLong) - 1);
	tooLong[sizeof(tooLong) - 1] = '\0';
	/* Superfrog's keys and values follow the pinned MrV2K rows, which name v1.7. */
	const struct { const char *archive, *drawerName, *slave, *title, *genre, *publisher; } rows[] = {
		{ "Superfrog_v1.7_0035.lha", "Superfrog", "Superfrog.slave", "Superfrog", "Platform / Action", "Team 17" },
		{ "Superfrog_v1.7_CD32.lha", "SuperfrogCD32", "SuperfrogIntroCD32.slave", "Superfrog (Intro) (CD32)", "Misc / Intro", "" },
		{ "Superfrog_v1.7_0035.lha", "Superfrog", "SuperfrogIntro.slave", "Superfrog (Intro)", "Misc / Intro", "Team 17" },
		{ "Exact_v1_01.lha", "E", "E.slave", "Exact other", "Action", "" },
		{ "EXACT_v2_01.lzx", "e", "E.SLAVE", "Exact match", "Action", "" },
		{ "Exact_v3_01.lha", "E", "E.slave", "Exact newer", "Action", "" },
		{ "Twice_v1_01.lha", "T", "T.slave", "Twice one", "Action", "" },
		{ "Twice_v2_01.lha", "T", "T.slave", "Twice two", "Action", "" },
		{ "Variant_v2_ECS.lha", "V", "V.slave", "Other variant", "Action", "" },
		{ "Variant_v2_AGA_Fr.lha", "V", "V.slave", "Extra variant", "Action", "" },
		{ "Release_v2_0002.lha", "R", "R.slave", "Other release", "Action", "" },
		{ "case_v1.3_x.LHA", "inner", "c.SLAVE", "Case match", "Action", "" },
		{ "Moved_v2.lha", "Other", "D.slave", "Other drawer", "Action", "" },
		{ "Moved_v2.lha", "D", "Other.slave", "Other slave", "Action", "" },
		{ "Dup_v2.lha", "D", "D.slave", "Shared path", "Action", "" },
		{ "Odd_v2-a_1.lha", "O", "O.slave", "Unrecognized", "Action", "" },
		{ "Odd_va_1.lha", "O", "O.slave", "No digit", "Action", "" },
		{ "Two_v2_v3_1234.lha", "W", "W.slave", "Two versions", "Action", "" },
		{ "Gap_v3_x_v2.lha", "G", "G.slave", "Separate versions", "Action", "" },
		{ "Clear_v2.lha", "C", "C.slave", "Cleared", "Action", "" },
		{ "Big_v1.lha", "B", "B.slave", "Big match", "Action", "" },
		{ "Big_v1.lha", "B", "B.slave", "Oversized", "Action", tooLong },
		{ "Big_v2.lha", "B", "B.slave", "Big other", "Action", "" },
		{ "Huge_v1.lha", "H", "H.slave", "Oversized", "Action", tooLong },
		{ "Huge_v2.lha", "H", "H.slave", "Huge other", "Action", "" },
	};
	enum { ROWS = sizeof(rows) / sizeof(*rows) };
	/* A catalogue title equal to the discovered one is no override. */
	static const char *const titles[] = {
		"", "Superfrog (Intro)", "Exact match", "", "", "", "Case match", "", "", "", "", "", "", "", "", ""
	}, *const genres[] = { "Platform / Action", "Misc / Intro", "Action", [6] = "Action" };
	char saved[4096];
	size_t savedSize = 0;
	for (int reversed = 0; reversed < 2; reversed++)
	{
		struct SavedListSession session = {0};
		writeFixture(current, before);
		assert(loadSavedList(&session) == SAVED_LIST_READY);
		FILE *file = fopen(catalogue, "wb");
		assert(file);
		for (int i = 0; i < ROWS; i++)
		{
			int row = reversed ? ROWS - 1 - i : i;
			catalogueRow(file, rows[row].archive, rows[row].drawerName, rows[row].slave, rows[row].title,
				rows[row].genre, rows[row].publisher, *rows[row].publisher ? "Team 17" : "", "1993", "1", "ECS", "\n");
		}
		assert(fclose(file) == 0);
		struct MetadataImportResult result = runImport(&session);
		assert(!result.error && result.save == SAVED_LIST_SAVED && result.updated == 4 && result.skipped == 2);
		expectMoves("BP");
		const struct GameRecord *game = liveGameLibrary.first;
		for (size_t i = 0; i < sizeof(titles) / sizeof(*titles); i++, game = game->next)
		{
			assert(!strcmp(game->customTitle, titles[i]));
			assert(!strcmp(game->genre, i < sizeof(genres) / sizeof(*genres) && genres[i] ? genres[i] : "Unknown"));
		}
		assert(!game);
		game = liveGameLibrary.first;
		assert(game->year == 1993 && game->players == 1 && !strcmp(game->chipset, "ECS"));
		expectCredits(game, "Team 17", "Team 17");
		/* The saved bytes are the same in either row order. */
		file = fopen(current, "rb");
		char bytes[sizeof(saved)];
		size_t length = file ? fread(bytes, 1, sizeof(bytes) - 1, file) : 0;
		assert(file && length && length < sizeof(bytes) - 1 && fclose(file) == 0);
		if (reversed)
			assert(length == savedSize && !memcmp(saved, bytes, length));
		else
		{
			memcpy(saved, bytes, length);
			savedSize = length;
		}
		freeNativeRepositories(session.repositories);
		gameLibraryClear(&liveGameLibrary);
	}
	assert(remove(catalogue) == 0 && remove(current) == 0);
	rowRequests = bufferRequests = 0;
	puts("PASS: exact installations win, a unique other version fills gaps, ambiguity offers nothing in any order");
}

#undef VERSION_GAME

#define LETTER_GAME(customTitle, genre, publisher, title, path, membership, clears) \
	"\"" customTitle "\";\"" genre "\";\"" publisher "\";\"\";0;0;\"\";\"" title "\";\"" path "\";0;" \
	membership ";0;0;0;0;" clears "\n"

/*
 * With no exact or other-version match, a game unpacked straight into a one-letter drawer fills
 * gaps from rows with its game drawer and slave. Oversized values or a second game at the
 * same path block the fallback, and an exact installation still wins, whatever the row order.
 */
static void checkLetterDrawerFallback(void)
{
	static const char before[] = EMPTY_HEADER
		LETTER_GAME("", "Unknown", "", "Agony", "Games:Lib/A/Agony/Agony.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "ChuckRock", "Games:c/CHUCKROCK/chuckrock.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Twin", "Games:T/Twin/Twin.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Big", "Games:B/Big/Big.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Dup", "Games:D/Dup/Dup.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Named", "Games:N/Named/N.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Two", "Games:AB/Two/Two.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Digit", "Games:1/Digit/Digit.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Superfrog", "Games:S/Superfrog/Superfrog.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Superfrog", "Games:S/Superfrog_v1.9_0035/Superfrog/Superfrog.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Agony", "Games:A/Agony_v2.1_0960/Agony/Agony.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Clear", "Games:K/Clear/C.slave", "0", "127")
		LETTER_GAME("", "Unknown", "", "Wrong", "Games:W/Wrong/Wrong.slave", "0", "0")
		LETTER_GAME("Mine", "Racing", "My Publisher", "MineGame", "Games:M/Mine/Mine.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Agony", "Manual:A/Agony/Agony.slave", "-1", "0")
		LETTER_GAME("", "Unknown", "", "Drawer", "Games:Agony/Agony.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Pair", "Games:P/Pair/Pair.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Pair", "games:p/PAIR/pair.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Over", "Games:O/Over/O.slave", "0", "0");
	char tooLong[GAME_PUBLISHER_CAPACITY + 1];
	memset(tooLong, 'D', sizeof(tooLong) - 1);
	tooLong[sizeof(tooLong) - 1] = '\0';
	/* Agony, Chuck Rock and Superfrog follow the pinned MrV2K rows. */
	const struct { const char *archive, *drawerName, *slave, *title, *genre, *publisher; } rows[] = {
		{ "Agony_v2.1_0960.lha", "Agony", "Agony.slave", "Agony", "Action / Shoot'em up", "Psygnosis" },
		{ "ChuckRock_v1.2_0767.lha", "ChuckRock", "ChuckRock.Slave", "Chuck Rock", "Platform", "Core Design" },
		{ "Twin_v1_0001.lha", "Twin", "Twin.slave", "Twin one", "Action", "" },
		{ "Twin_v2_0002.lha", "Twin", "Twin.slave", "Twin two", "Action", "" },
		{ "Big_v1.lha", "Big", "Big.slave", "Big match", "Action", "" },
		{ "Big_v2.lha", "Big", "Big.slave", "Oversized", "Action", tooLong },
		{ "Dup_v1.lha", "Dup", "Dup.slave", "Dup one", "Action", "" },
		{ "Dup_v1.lha", "Dup", "Dup.slave", "Dup one", "Action", "" },
		{ "Named_v1.lha", "Named", "N.slave", "Letter guess", "Puzzle", "Guess Co" },
		{ "Named_v2.lha", "Named", "N.slave", "Letter guess", "Puzzle", "Guess Co" },
		{ "N.lha", "Named", "N.slave", "Exact letter", "Action", "" },
		{ "Two_v1.lha", "Two", "Two.slave", "Two letters", "Action", "" },
		{ "Digit_v1.lha", "Digit", "Digit.slave", "Digit drawer", "Action", "" },
		{ "Superfrog_v1.7_0035.lha", "Superfrog", "Superfrog.slave", "Superfrog", "Platform / Action", "Team 17" },
		{ "Clear_v1.lha", "Clear", "C.slave", "Cleared", "Action", "" },
		{ "Wrong_v1.lha", "Wrong", "Other.slave", "Other slave", "Action", "" },
		{ "Mine_v1.lha", "Mine", "Mine.slave", "Catalogue mine", "Action", "Catalogue Publisher" },
		{ "Pair_v1.lha", "Pair", "Pair.slave", "Shared path", "Action", "" },
		{ "O.lha", "Over", "O.slave", "Oversized exact", "Action", tooLong },
		{ "Over_v1.lha", "Over", "O.slave", "Letter guess", "Action", "" },
	};
	enum { ROWS = sizeof(rows) / sizeof(*rows) };
	/* The expected values of each game. NULL marks one the import leaves unchanged. */
	enum { GAMES = 19 };
	static const char *const titles[GAMES] = {
		[1] = "Chuck Rock", [4] = "Dup one", [5] = "Exact letter", [13] = "Mine"
	}, *const genres[GAMES] = {
		"Action / Shoot'em up", "Platform", "Action", [4] = "Action", "Action",
		[8] = "Platform / Action", "Platform / Action", "Action / Shoot'em up", [13] = "Racing"
	}, *const publishers[GAMES] = {
		"Psygnosis", "Core Design", [8] = "Team 17", "Team 17", "Psygnosis", [13] = "My Publisher"
	};
	char saved[4096];
	size_t savedSize = 0;
	for (int reversed = 0; reversed < 2; reversed++)
	{
		struct SavedListSession session = {0};
		writeFixture(current, before);
		assert(loadSavedList(&session) == SAVED_LIST_READY);
		FILE *file = fopen(catalogue, "wb");
		assert(file);
		for (int i = 0; i < ROWS; i++)
		{
			int row = reversed ? ROWS - 1 - i : i;
			catalogueRow(file, rows[row].archive, rows[row].drawerName, rows[row].slave, rows[row].title,
				rows[row].genre, rows[row].publisher, "Developer", "1993", "1", "ECS", "\n");
		}
		assert(fclose(file) == 0);
		struct MetadataImportResult result = runImport(&session);
		assert(!result.error && result.save == SAVED_LIST_SAVED && result.updated == 9 && result.skipped == 2);
		expectMoves("BP");
		/* A repeat finds nothing left to fill and a restart keeps what the import saved. */
		for (int pass = 0; pass < 2; pass++)
		{
			const struct GameRecord *game = liveGameLibrary.first;
			for (int i = 0; i < GAMES; i++, game = game->next)
			{
				assert(!strcmp(game->customTitle, titles[i] ? titles[i] : ""));
				assert(!strcmp(game->genre, genres[i] ? genres[i] : "Unknown"));
				assert(game->year == (genres[i] ? 1993 : 0) && game->players == (genres[i] ? 1 : 0));
				expectCredits(game, publishers[i] ? publishers[i] : "", genres[i] ? "Developer" : "");
				assert(!strcmp(game->chipset, genres[i] ? "ECS" : ""));
				assert((game->metadata ? game->metadata->cleared : 0) == (i == 11 ? GAME_CLEAR_ALL : 0));
			}
			assert(!game);
			result = runImport(&session);
			assert(!result.error && !result.updated && result.skipped == 2 && result.save == SAVED_LIST_SAVED);
			expectMoves("");
			if (!pass)
			{
				gameLibraryClear(&liveGameLibrary);
				assert(loadSavedList(&session) == SAVED_LIST_READY);
			}
		}
		/* The saved bytes are the same in either row order. */
		file = fopen(current, "rb");
		char bytes[sizeof(saved)];
		size_t length = file ? fread(bytes, 1, sizeof(bytes) - 1, file) : 0;
		assert(file && length && length < sizeof(bytes) - 1 && fclose(file) == 0);
		if (reversed)
			assert(length == savedSize && !memcmp(saved, bytes, length));
		else
		{
			memcpy(saved, bytes, length);
			savedSize = length;
		}
		freeNativeRepositories(session.repositories);
		gameLibraryClear(&liveGameLibrary);
	}
	assert(remove(catalogue) == 0 && remove(current) == 0);
	rowRequests = bufferRequests = 0;
	puts("PASS: letter-drawer import respects exact precedence, oversized rows and duplicate paths in either row order");
}

static void checkLetterDrawerAgreement(void)
{
	static const char before[] = EMPTY_HEADER
		LETTER_GAME("", "Unknown", "", "None", "Games:N/None/None.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Twin", "Games:T/Twin/Twin.slave", "0", "0")
		LETTER_GAME("", "Unknown", "", "Split", "Games:S/Split/Split.slave", "0", "0")
		LETTER_GAME("My Title", "Racing", "My Publisher", "Mine", "Games:M/Mine/Mine.slave", "0", "8");
	static const struct {
		const char *archive, *drawerName, *slave, *title, *genre, *publisher, *developer, *year, *players, *chipset;
	} rows[] = {
		{ "None_v1.lha", "None", "None.slave", "One", "Action", "A", "B", "1991", "1", "AGA" },
		{ "None_v2.lha", "None", "None.slave", "Two", "Puzzle", "C", "D", "1992", "2", "ECS" },
		{ "Twin_v1.lha", "Twin", "Twin.slave", "Twin", "Action", "Twin Co", "Studio", "1992", "1", "ECS" },
		{ "Twin_v2.lha", "Twin", "Twin.slave", "Twin Two", "action", "Twin Co", "", "01992", "two", "ECS" },
		{ "Twin_v3.lha", "Twin", "Twin.slave", "Twin", "Action", "Twin Co", "Studio", "1992", "1", "ECS" },
		{ "Split_v1.lha", "Split", "Split.slave", "Split Game", "Action", "First", "Split Studio", "", "", "AGA" },
		{ "Split_v2.lha", "Split", "Split.slave", "Split Game", "", "Second", "Split Studio", "", "", "" },
		{ "Mine_v1.lha", "Mine", "Mine.slave", "Mine Game", "Action", "Company", "Studio", "1993", "", "" },
		{ "Mine_v2.lha", "Mine", "Mine.slave", "Mine Game", "Action", "Company", "Studio", "1993", "", "" },
	};
	enum { ROWS = sizeof(rows) / sizeof(*rows), NO_OP_ROWS = 2 };
	for (int run = 0; run < 3; run++)
	{
		struct SavedListSession session = {0};
		writeFixture(current, before);
		assert(loadSavedList(&session) == SAVED_LIST_READY);
		FILE *file = fopen(catalogue, "wb");
		assert(file);
		for (int i = 0; i < (run == 0 ? NO_OP_ROWS : ROWS); i++)
		{
			int row = run == 2 ? ROWS - 1 - i : i;
			catalogueRow(file, rows[row].archive, rows[row].drawerName, rows[row].slave, rows[row].title,
				rows[row].genre, rows[row].publisher, rows[row].developer, rows[row].year, rows[row].players,
				rows[row].chipset, "\n");
		}
		assert(fclose(file) == 0);
		if (run == 1)
		{
			failPromotion = TRUE;
			struct MetadataImportResult result = runImport(&session);
			failPromotion = FALSE;
			assert(!result.error && !result.updated && result.save == SAVED_LIST_SAVE_FAILED);
			expectMoves("BPR");
			expectFixture(current, before);
			const struct GameRecord *twin = liveGameLibrary.first->next;
			assert(!twin->year && !twin->metadata && !twin->chipset[0]);
			assert(!twin->next->metadata && !twin->next->customTitle[0]);
			assert(!liveGameLibrary.last->year);
		}
		struct MetadataImportResult result = runImport(&session);
		assert(!result.error && !result.skipped && result.save == SAVED_LIST_SAVED);
		if (!run)
		{
			assert(!result.updated);
			expectMoves("");
			expectFixture(current, before);
		}
		else
		{
			assert(result.updated == 3);
			expectMoves("BP");
			gameLibraryClear(&liveGameLibrary);
			assert(loadSavedList(&session) == SAVED_LIST_READY);
			const struct GameRecord *none = liveGameLibrary.first, *twin = none->next, *split = twin->next;
			const struct GameRecord *mine = split->next;
			assert(!none->metadata && !none->customTitle[0] && !strcmp(none->genre, "Unknown"));
			assert(!none->year && !none->players && !none->chipset[0]);
			assert(!twin->customTitle[0] && !strcmp(twin->title, "Twin") && !strcmp(twin->genre, "Unknown"));
			assert(twin->year == 1992 && !twin->players && !strcmp(twin->chipset, "ECS"));
			expectCredits(twin, "Twin Co", "");
			assert(!strcmp(split->customTitle, "Split Game") && !strcmp(split->genre, "Unknown"));
			assert(!split->year && !split->players && !split->chipset[0]);
			expectCredits(split, "", "Split Studio");
			assert(!strcmp(mine->customTitle, "My Title") && !strcmp(mine->genre, "Racing") && mine->year == 1993);
			assert(expectCredits(mine, "My Publisher", "")->cleared == GAME_CLEAR_DEVELOPER);
			result = runImport(&session);
			assert(!result.error && !result.updated && result.save == SAVED_LIST_SAVED);
			expectMoves("");
		}
		freeNativeRepositories(session.repositories);
		gameLibraryClear(&liveGameLibrary);
	}
	assert(remove(catalogue) == 0 && remove(current) == 0);
	rowRequests = bufferRequests = 0;
	puts("PASS: unanimous letter-drawer fields persist after restart and conflicting or missing values stay unset");
}

#undef LETTER_GAME

static void checkDigitDrawerFallback(void)
{
	static const struct { const char *path, *title; } games[] = {
		{ "Games:Collection/0_9/3Demo/3Demo.slave", "Three Demo" },
		{ "Games:0_9/3DEMO/3demo.SLAVE", "Three Demo" },
		{ "Games:0_9/3Demo/Intro.slave", "" },
		{ "Games:0_9/3Renamed/3Demo.slave", "" },
		{ "Games:0_90/3Demo/3Demo.slave", "" },
		{ "Games:0-9/3Demo/3Demo.slave", "" },
		{ "Games:9/3Demo/3Demo.slave", "" },
		{ "Games:0_9/Nested/3Demo/3Demo.slave", "" },
		{ "Games:0_9/Three/Three.slave", "" },
		{ "Games:0_9/4Shared/4Shared.slave", "" },
		{ "Games:0_9/5Exact/5Exact.slave", "Named release" },
	};
	static const struct { const char *archive, *drawerName, *slave, *title; } rows[] = {
		{ "3Demo_v1.lha", "3Demo", "3Demo.slave", "Three Demo" },
		{ "4Other_v1.lha", "4Other", "Intro.slave", "Game with matching slave only" },
		{ "Three_v1.lha", "Three", "Three.slave", "Game with nonnumeric drawer" },
		{ "4Shared_v1.lha", "4Shared", "4Shared.slave", "Shared details" },
		{ "4Shared_v2.lha", "4Shared", "4Shared.slave", "Shared details" },
		{ "5Exact_v1.lha", "5Exact", "5Exact.slave", "Numeric fallback" },
		{ "0_9.lha", "5Exact", "5Exact.slave", "Named release" },
	};
	enum { ROWS = sizeof(rows) / sizeof(*rows), GAMES = sizeof(games) / sizeof(*games) };
	for (int reversed = 0; reversed < 2; reversed++)
	{
		struct SavedListSession session = {0};
		writeFixture(current, EMPTY_HEADER);
		assert(loadSavedList(&session) == SAVED_LIST_READY);
		for (size_t i = 0; i < GAMES; i++)
		{
			struct GameRecord *game = newGameRecord();
			assert(game);
			strcpy(game->title, "Discovered");
			strcpy(game->path, games[i].path);
			strcpy(game->genre, "Unknown");
			gameLibraryAppend(&liveGameLibrary, game);
		}
		FILE *file = fopen(catalogue, "wb");
		assert(file);
		for (int i = 0; i < ROWS; i++)
		{
			int row = reversed ? ROWS - 1 - i : i;
			catalogueRow(file, rows[row].archive, rows[row].drawerName, rows[row].slave, rows[row].title,
				"Action", "Publisher", "Developer", "1993", "1", "ECS", "\n");
		}
		assert(fclose(file) == 0);
		struct MetadataImportResult result = runImport(&session);
		assert(!result.error && result.updated == 3 && !result.skipped && result.save == SAVED_LIST_SAVED);
		expectMoves("BP");
		gameLibraryClear(&liveGameLibrary);
		assert(loadSavedList(&session) == SAVED_LIST_READY);
		const struct GameRecord *game = liveGameLibrary.first;
		for (size_t i = 0; i < GAMES; i++, game = game->next)
		{
			assert(game && !strcmp(game->path, games[i].path));
			assert(!strcmp(game->customTitle, games[i].title));
			if (*games[i].title)
			{
				assert(!strcmp(game->genre, "Action") && game->year == 1993 && game->players == 1);
				assert(!strcmp(game->chipset, "ECS"));
				expectCredits(game, "Publisher", "Developer");
			}
			else
			{
				assert(!strcmp(game->genre, "Unknown") && !game->year && !game->players);
				assert(!game->chipset[0] && !game->metadata);
			}
		}
		assert(!game);
		result = runImport(&session);
		assert(!result.error && !result.updated && !result.skipped && result.save == SAVED_LIST_SAVED);
		expectMoves("");
		freeNativeRepositories(session.repositories);
		gameLibraryClear(&liveGameLibrary);
	}
	assert(remove(catalogue) == 0 && remove(current) == 0);
	rowRequests = bufferRequests = 0;
	puts("PASS: 0_9 import requires a digit-leading drawer and a unique complete drawer/slave pair");
}

/* An empty library takes nothing from a backup or a catalogue and is not written. */
static void checkEmptyLibraryImports(void)
{
	struct SavedListSession session = {0};
	writeFixture(current, EMPTY_HEADER);
	assert(loadSavedList(&session) == SAVED_LIST_READY && !liveGameLibrary.first);
	static const char *const backups[] = {
		BACKUP_MARKER, BACKUP_MARKER "\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\";\"Games:X.slave\";0;0;0;0;1;0;0\n"
	};
	for (size_t i = 0; i < sizeof(backups) / sizeof(*backups); i++)
	{
		writeFixture(restoreFile, backups[i]);
		struct MetadataImportResult result = runRestore(&session);
		assert(!result.error && !result.updated && result.save == SAVED_LIST_SAVED);
	}
	FILE *file = fopen(catalogue, "wb");
	assert(file);
	catalogueRow(file, "X_v1.lha", "X", "X.slave", "X", "Action", "", "", "", "", "", "\n");
	assert(fclose(file) == 0);
	struct MetadataImportResult result = runImport(&session);
	assert(!result.error && !result.updated && result.save == SAVED_LIST_SAVED);
	expectMoves("");
	expectFixture(current, EMPTY_HEADER);
	assert(!liveGameLibrary.first);

	freeNativeRepositories(session.repositories);
	assert(remove(restoreFile) == 0 && remove(catalogue) == 0 && remove(current) == 0);
	rowRequests = bufferRequests = 0;
	puts("PASS: an empty library restores and imports nothing without writing");
}

#define RESTORE_UNKNOWN(title, path, membership) \
	"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"" title "\";\"" path "\";0;" membership ";0;0;0;0;0\n"
#define RESTORE_RACING(title, path) "\"\";\"Racing\";\"\";\"\";0;0;\"\";\"" title "\";\"" path "\";0;0;1;0;0;0;0\n"
#define RESTORE_ALPHA "\"Games:Lib/Alpha_v1/Alpha/Alpha.slave\";"
#define RESTORE_MOVED "\"New:Alpha_v1/Alpha/Alpha.slave\";"
#define RESTORE_SKIPPED \
	RESTORE_UNKNOWN("Beta", "A:Beta_v1/Beta/Beta.slave", "0") RESTORE_UNKNOWN("Beta", "B:Beta_v1/Beta/Beta.slave", "0") \
	RESTORE_UNKNOWN("Gamma", "New:Gamma_v1/G/G.slave", "0") \
	RESTORE_UNKNOWN("Eps", "X:Eps_v1/E/E.slave", "0") RESTORE_UNKNOWN("Eps", "Y:Eps_v1/E/E.slave", "0") \
	RESTORE_UNKNOWN("Dup", "Games:Dup_v1/D/D.slave", "0") RESTORE_UNKNOWN("Dup", "GAMES:Dup_v1/D/D.slave", "0") \
	RESTORE_UNKNOWN("Twice", "Games:Twice.slave", "0") RESTORE_UNKNOWN("Changed", "New:Changed_v2/C/C.slave", "0")
#define RESTORE_TOOL RESTORE_UNKNOWN("Tool", "New:Tool_v1/T/Tool.slave", "-1")
#define RESTORE_ROWS(alpha, moved, rel, solo, shortRow, shorter, zeta, counted) alpha moved RESTORE_SKIPPED rel \
	RESTORE_TOOL solo shortRow shorter zeta counted
#define RESTORE_BEFORE RESTORE_ROWS( \
	"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Alpha\";" RESTORE_ALPHA "0;0;0;1;3;2;0\n", \
	"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Alpha\";" RESTORE_MOVED "2;0;0;0;0;0;0\n", \
	RESTORE_UNKNOWN("Rel", "Rel_v1/Rel/Rel.slave", "0"), \
	"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Solo\";\"Work:Solo\";0;-1;0;0;1;0;0\n", \
	"\"Mine\";\"Puzzle\";\"Kept\";\"\";0;4;\"\";\"Short\";\"Games:Short.slave\";0;0;0;0;7;0;16\n", \
	"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Shorter\";\"Shorter.slave\";3;0;0;0;0;0;0\n", \
	RESTORE_UNKNOWN("Zeta", "Games:Zeta_v1/Z/Z.slave", "0"), \
	"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Counted\";\"Games:Counted.slave\";0;0;0;0;-1;0;0\n")
#define RESTORE_AFTER RESTORE_ROWS( \
	"\"Say \"\"Hi\"\" now; ok!\";\"Action\";\"Pub\";\"Dev\";-1;2;\"AGA\";\"Alpha\";" RESTORE_ALPHA "0;0;1;1;9;2;0\n", \
	"\"Moved title\";\"Shooter\";\"\";\"\";1993;1;\"ECS\";\"Alpha\";" RESTORE_MOVED "2;0;0;1;4;0;0\n", \
	RESTORE_RACING("Rel", "Rel_v1/Rel/Rel.slave"), \
	"\"\";\"Unknown\";\"\";\"Solo Dev\";0;0;\"\";\"Solo\";\"Work:Solo\";0;-1;0;1;3;0;0\n", \
	"\"Mine\";\"Puzzle\";\"Kept\";\"Dev\";0;4;\"\";\"Short\";\"Games:Short.slave\";0;0;1;0;7;0;80\n", \
	"\"Shorter\";\"Arcade\";\"\";\"\";0;0;\"\";\"Shorter\";\"Shorter.slave\";3;0;0;1;0;0;0\n", \
	RESTORE_RACING("Zeta", "Games:Zeta_v1/Z/Z.slave"), \
	"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Counted\";\"Games:Counted.slave\";0;0;0;0;0;0;0\n")
#define RESTORE_EXACT "\"Say \"\"Hi\"\" now; ok!\";\"Action\";\"Pub\";\"Dev\";-1;2;\"AGA\";\"Alpha\";\"games:lib/alpha_v1/alpha/ALPHA.SLAVE\";0;0;1;0;9;5;0\n"

/*
 * Exact paths take precedence, also over an installation offer read earlier. A moved scanned
 * game restores only when its installation is unique among the remaining games and rows.
 * A saved title override equal to the discovered title hides the instance and is restored.
 * A saved play count of zero beats a negative one.
 */
static void checkGameDataRestore(void)
{
	static const char before[] = LIBRARY_HEADER "PGames:\nDGames:\n@\n" RESTORE_BEFORE;
	static const char after[] = LIBRARY_HEADER "PGames:\nDGames:\n@\n" RESTORE_AFTER;
	static const char backup[] = BACKUP_MARKER
		"\"Moved title\";\"Shooter\";\"\";\"\";1993;1;\"ECS\";\"Alpha\";\"Old:Alpha_v1/Alpha/Alpha.slave\";0;0;0;1;4;0;0\n"
		RESTORE_EXACT
		RESTORE_RACING("Beta", "Old:Beta_v1/Beta/Beta.slave")
		RESTORE_RACING("Gamma", "Old1:Gamma_v1/G/G.slave") RESTORE_RACING("Gamma", "Old2:Gamma_v1/G/G.slave")
		RESTORE_RACING("Delta", "Gone:Delta_v1/D/D.slave")
		RESTORE_RACING("Eps", "P:Eps_v1/E/E.slave") RESTORE_RACING("Eps", "Q:Eps_v1/E/E.slave")
		RESTORE_RACING("Dup", "games:dup_v1/d/d.slave")
		RESTORE_RACING("Twice", "Games:Twice.slave") RESTORE_RACING("Twice", "games:twice.slave")
		RESTORE_RACING("Rel", "Old:Rel_v1/Rel/Rel.slave")
		RESTORE_RACING("Changed", "Old:Changed_v1/C/C.slave")
		"\"\";\"Utility\";\"\";\"\";0;0;\"\";\"Tool\";\"Old:Tool_v1/T/Tool.slave\";0;-1;1;0;0;0;0\n"
		"\"\";\"Unknown\";\"\";\"Solo Dev\";0;0;\"\";\"Solo\";\"WORK:SOLO\";0;-1;0;1;3;0;0\n"
		"\"Theirs\";\"Action\";\"Other\";\"Dev\";1990;2;\"\";\"Short\";\"Games:Short.slave\";0;0;1;0;-2147483648;0;96\n"
		"\"Shorter\";\"Arcade\";\"\";\"\";0;0;\"\";\"Shorter\";\"shorter.slave\";0;0;0;1;0;0;0\n"
		RESTORE_RACING("Zeta", "Games:Zeta_v1/Z/Z.slave")
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Zeta\";\"Old:Zeta_v1/Z/Z.slave\";0;0;0;1;0;0;0\n"
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Counted\";\"games:counted.slave\";0;0;0;0;0;0;0\n";
	struct SavedListSession session = {0};
	writeFixture(current, before);
	assert(loadSavedList(&session) == SAVED_LIST_READY);

	struct MetadataImportResult result = runRestore(&session);
	assert(result.error == ERROR_OBJECT_NOT_FOUND && !result.updated);
	writeFixture(restoreFile, backup);
	failRead = TRUE;
	result = runRestore(&session);
	failRead = FALSE;
	assert(result.error == ERROR_OBJECT_WRONG_TYPE && !result.updated);
	failFlush = TRUE;
	result = runRestore(&session);
	failFlush = failedFlush = FALSE;
	assert(!result.error && result.save == SAVED_LIST_SAVE_FAILED && !result.updated);
	expectMoves("");
	failPromotion = TRUE;
	result = runRestore(&session);
	failPromotion = FALSE;
	assert(!result.error && result.save == SAVED_LIST_SAVE_FAILED && !result.updated);
	expectMoves("BPR");
	/* Every allocation failure before the save leaves the library unchanged. */
	int allocations = 0;
	for (;; allocations++)
	{
		importAllocationsBeforeFailure = allocations;
		result = runRestore(&session);
		if (!result.error)
			break;
		assert(result.error == ERROR_NO_FREE_STORE && !result.updated);
		expectMoves("");
	}
	importAllocationsBeforeFailure = -1;
	assert(allocations > 20);
	assert(result.save == SAVED_LIST_SAVED && result.updated == 8);
	expectMoves("BP");
	/* Title-order allocation is optional. The restore can publish before there is room for it. */
	gameLibraryClear(&liveGameLibrary);
	assert(loadSavedList(&session) == SAVED_LIST_READY && !liveGameLibrary.first->titleRank);
	assert(saveSavedList(&session) == SAVED_LIST_SAVED);
	expectMoves("BP");
	expectFixture(current, after);
	expectLibrary(RESTORE_AFTER);
	expectMoves("");

	/* A repeat restore, also after restart, finds nothing to change and does not write. */
	result = runRestore(&session);
	assert(!result.error && !result.updated && result.save == SAVED_LIST_SAVED);
	expectMoves("");
	gameLibraryClear(&liveGameLibrary);
	assert(loadSavedList(&session) == SAVED_LIST_READY && session.writeState == 0);
	expectLibrary(RESTORE_AFTER);
	result = runRestore(&session);
	assert(!result.error && !result.updated && result.save == SAVED_LIST_SAVED);
	expectMoves("");
	expectFixture(current, after);
	expectMissing(drawer);

	/* Only the exact native encoding of a scanned or standalone row is accepted, and nothing changes. */
	gameLibraryClear(&liveGameLibrary);
	writeFixture(current, before);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	static const char *const rejected[] = {
		"", EMPTY_HEADER, "@locations\n@\n", GAME_DATA_BACKUP_MARKER, GAME_DATA_BACKUP_MARKER "\r\n" RESTORE_EXACT,
		GAME_DATA_BACKUP_MARKER "x\n" RESTORE_EXACT, "\n" BACKUP_MARKER RESTORE_EXACT,
		("GameRunWB game data\n" RESTORE_EXACT), RESTORE_EXACT
	};
	static const char *const invalidRows[] = {
		"broken\n",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\";\"Games:X.slave\";0;0;0;0;0;0\n",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\";\"Games:X.slave\";0;0;0;0;2147483648;0;0\n",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\";\"Games:X.slave\";0;0;0;0;-0;0;0\n",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\";\"Games:X.slave\";0;0;+1;0;0;0;0\n",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\";\"Games:X.slave\";0;0;01;0;0;0;0\n",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\";\"Games:X.slave\";0;2;0;0;0;0;0\n",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\";\"Games:X.slave\";0;-2;0;0;0;0;0\n",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";X;\"Games:X.slave\";0;0;0;0;0;0;0\n",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\";\"Games:X.slave\";0;0;0;0;0;0;0;\n",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\";\"Games:X.slave\";0;0;0;0;0;0;0;0\n",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\";\"Games:X.slave\";0;0;0;0;0;0;128\n",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\";\"Games:X.slave\";0;0;0;0;0;0;0\r\n",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\";\"Games:X.slave\";0;0;0;0;0;0;0",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\"Y\";\"Games:X.slave\";0;0;0;0;0;0;0\n",
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"01234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567890123456789012345678901234567\";\"Games:X.slave\";0;0;0;0;0;0;0\n",
		"\n",
		"\r\n" RESTORE_TOOL,
		"\n" RESTORE_TOOL,
		/* The last row is completed with a NUL inside a field. */
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"X\";\"Games:X"
	};
	const size_t rejections = sizeof(rejected) / sizeof(*rejected);
	const size_t tests = rejections + sizeof(invalidRows) / sizeof(*invalidRows);
	for (size_t i = 0; i < tests; i++)
	{
		if (i < rejections)
			writeFixture(restoreFile, rejected[i]);
		else
		{
			/* A malformed row after a valid update row rejects the whole backup. */
			const char *row = invalidRows[i - rejections];
			FILE *file = fopen(restoreFile, "wb");
			assert(file && fputs(BACKUP_MARKER RESTORE_EXACT, file) >= 0);
			assert(fputs(row, file) >= 0);
			if (i == tests - 1)
			{
				static const char tail[] = "\0.slave\";0;0;0;0;0;0;0\n";
				assert(fwrite(tail, 1, sizeof(tail) - 1, file) == sizeof(tail) - 1);
			}
			assert(fclose(file) == 0);
		}
		result = runRestore(&session);
		assert(result.error == ERROR_OBJECT_WRONG_TYPE && !result.updated);
	}
	expectMoves("");
	expectFixture(current, before);
	expectLibrary(RESTORE_BEFORE);

	/* A protected library keeps its rows in memory. */
	writeFixture(restoreFile, backup);
	gameLibraryClear(&liveGameLibrary);
	char protectedFixture[4096];
	int protectedLength = snprintf(protectedFixture, sizeof(protectedFixture), "%sbroken\n", before);
	assert(protectedLength > 0 && (size_t)protectedLength < sizeof(protectedFixture));
	writeFixture(current, protectedFixture);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	result = runRestore(&session);
	assert(!result.error && !result.updated && result.save == SAVED_LIST_WARN_PROTECTED);
	expectLibrary(RESTORE_BEFORE);
	expectMoves("");

	freeNativeRepositories(session.repositories);
	gameLibraryClear(&liveGameLibrary);
	assert(remove(restoreFile) == 0 && remove(current) == 0);
	rowRequests = bufferRequests = 0;
	puts("PASS: restore prefers exact paths, pairs unique moved installations, rejects inexact backups and saves once");
}

/*
 * A backup restores into the rows a later scan and re-add discover, except Recently Played.
 * Saved clears for fields that now have values are dropped.
 */
static void checkGameDataRoundTrip(void)
{
	static const char discovered[] = EMPTY_HEADER
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Semi; \"\"Quoted\"\", Alpha's\";\"Games:Semi; \"\"A\"\"/Alpha's.slave\";3;0;0;0;0;0;0\n"
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Hidden\";\"Games:Hidden/Hidden.slave\";0;0;0;0;0;0;0\n"
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Short\";\"Short.slave\";0;0;0;0;0;0;0\n"
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Tool\";\"Work:Tool\";0;-1;0;0;0;0;0\n";
	static const char restored[] = EMPTY_HEADER
		"\"Custom; \"\"Title\"\"\";\"Arcade\";\"Pub; \"\"Co\"\"\";\"Dev, Ltd\";1992;2;\"AGA\";"
		"\"Semi; \"\"Quoted\"\", Alpha's\";\"Games:Semi; \"\"A\"\"/Alpha's.slave\";3;0;3;5;7;0;0\n"
		"\"\";\"Other\";\"\";\"\";0;0;\"\";\"Hidden\";\"Games:Hidden/Hidden.slave\";0;0;0;1;0;0;0\n"
		BACKUP_SHORT
		"\"\";\"Unknown\";\"Solo\";\"\";0;0;\"\";\"Tool\";\"Work:Tool\";0;-1;1;0;2;0;0\n";
	struct SavedListSession session = {0};
	writeFixture(current, EMPTY_HEADER BACKUP_PUNCTUATED BACKUP_HIDDEN BACKUP_SHORT
		"\"\";\"Unknown\";\"Solo\";\"\";0;0;\"\";\"Tool\";\"Work:Tool\";0;-1;1;0;2;0;0\n");
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	assert(backUp(restoreFile) == 4);
	gameLibraryClear(&liveGameLibrary);
	writeFixture(current, discovered);
	assert(loadSavedList(&session) == SAVED_LIST_READY);
	struct MetadataImportResult result = runRestore(&session);
	assert(!result.error && result.save == SAVED_LIST_SAVED && result.updated == 4);
	expectMoves("BP");
	expectFixture(current, restored);
	gameLibraryClear(&liveGameLibrary);
	assert(remove(restoreFile) == 0 && remove(current) == 0);
	freeNativeRepositories(session.repositories);
	rowRequests = bufferRequests = 0;
	puts("PASS: backup and restore round-trip punctuation, credits, clears, hidden, short and standalone rows");
}

int main(void)
{
	checkStartup();
	checkOpenProtection();
	checkStartupFailures();
	checkUnrepresentableSave();
	checkFraming();
	checkStableTitleRanks();
	checkBuffering();
	checkReplacementFailures();
	checkLockAndRecovery();
	checkInterruptedSaveRecovery();
	checkEditedRowSave();
	checkLocationHeader();
	checkAtomicLocationsAndStandalone();
	checkScanRollback();
	checkMetadataImport();
	checkMixedEditorClears();
	checkEditorImportIntent();
	checkGameDataBackup();
	checkGameDataRestore();
	checkCatalogueGaps();
	checkVersionFallback();
	checkLetterDrawerFallback();
	checkLetterDrawerAgreement();
	checkDigitDrawerFallback();
	checkEmptyLibraryImports();
	checkGameDataRoundTrip();
	return 0;
}
