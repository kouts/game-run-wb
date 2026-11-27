#include <assert.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <proto/dos.h>
#include "gameMetadata.h"
#include "repository.h"
#include "repositoryDraft.h"
#include "libraryGames.h"
#include "strfuncs.h"

struct TestLock {
	char path[512];
	struct dirent **entries;
	int count;
	BOOL isDirectory;
};

static LONG ioError;
static int readyLocks;
static unsigned int nameFromLockCalls;
static BOOL alternateDirectorySpelling;
static BOOL examineDrawerAsLink;
static BPTR testCurrentDirectory;
static struct {
	BPTR initial;
	const char *childPath;
	LONG relativeError, absoluteError;
	unsigned int relativeLocks, absoluteLocks, currentDirChanges;
	BOOL active, syntax;
} relativeTest;

enum LookaheadTestFlags {
	LOOK_REVERSE = 1, LOOK_HIDE_LOWER = 2, LOOK_LINK = 4, LOOK_DOS1 = 8,
	LOOK_BLOCK_CHILD = 16, LOOK_FAIL_METADATA = 32, LOOK_INFO_FAILED = 64,
	LOOK_DOS7 = 128, LOOK_CHILD_BUSY = 256, LOOK_CHILD_REUSE = 512, LOOK_NO_EXTRA_ALLOC = 1024
};
static struct {
	const char *root;
	unsigned int flags, failExNextAt, nextCalls, metadataLocks, probeAt;
	unsigned int infoCalls, childMetadataLocks;
} lookaheadTest;

void checkScanScale(BOOL extended);

static int compareEntries(const struct dirent **left, const struct dirent **right)
{
	return strcmp((*left)->d_name, (*right)->d_name);
}

BPTR Lock(const char *path, LONG mode)
{
	assert(mode == SHARED_LOCK);
	char resolved[640];
	BOOL relative = testCurrentDirectory && !strchr(path, '/') && !strchr(path, ':');
	if (relative)
	{
		const struct TestLock *parent = (const struct TestLock *)testCurrentDirectory;
		assert(snprintf(resolved, sizeof(resolved), "%s/%s", parent->path, path) < (int)sizeof(resolved));
		path = resolved;
	}
	if (relativeTest.active)
	{
		if (!relative)
			assert(testCurrentDirectory == relativeTest.initial);
		if ((relativeTest.childPath && !strcmp(path, relativeTest.childPath)) ||
		    (relativeTest.syntax && (!strcmp(path, "Relative/Syntax/Colon:Child") ||
					     !strcmp(path, "Relative/Syntax/Sub/Child"))))
		{
			if (relative)
			{
				relativeTest.relativeLocks++;
				if (relativeTest.relativeError)
				{
					ioError = relativeTest.relativeError;
					return 0;
				}
			}
			else
			{
				relativeTest.absoluteLocks++;
				if (relativeTest.relativeLocks && relativeTest.relativeError)
					assert(IoErr() == relativeTest.relativeError);
				if (relativeTest.absoluteError)
				{
					ioError = relativeTest.absoluteError;
					return 0;
				}
			}
		}
	}
	if (!strcmp(path, "ScanAlias:"))
		path = "Canonical";
	if (!strcmp(path, "Canonical/GAMETITLE"))
		path = "Canonical/GameTitle";
	if (!strcmp(path, "Repo/Ready"))
		readyLocks++;
	if (lookaheadTest.root)
	{
		size_t length = strlen(lookaheadTest.root);
		if (!strncmp(path, lookaheadTest.root, length) && path[length] == '/')
		{
			const char *entry = path + length + 1;
			if (!strcmp(entry, "gamelaunch.data"))
			{
				if (!lookaheadTest.metadataLocks)
					lookaheadTest.probeAt = lookaheadTest.nextCalls;
				lookaheadTest.metadataLocks++;
			}
			if (!strcmp(entry, "Child/gamelaunch.data"))
				lookaheadTest.childMetadataLocks++;
			if ((lookaheadTest.flags & LOOK_BLOCK_CHILD) && !strcmp(entry, "Child"))
			{
				ioError = ERROR_OBJECT_IN_USE;
				return 0;
			}
		}
	}
	if (!strcmp(path, "Repo/Offline") || !strcmp(path, "Errors/Offline"))
	{
		ioError = ERROR_OBJECT_IN_USE;
		return 0;
	}
	struct stat status;
	if (stat(path, &status))
	{
		ioError = ERROR_OBJECT_NOT_FOUND;
		return 0;
	}
	struct TestLock *lock = malloc(sizeof(*lock));
	assert(lock);
	*lock = (struct TestLock){ .isDirectory = S_ISDIR(status.st_mode) };
	assert(strlcpy(lock->path, path, sizeof(lock->path)) < (int)sizeof(lock->path));
	return (BPTR)lock;
}

void UnLock(BPTR handle)
{
	struct TestLock *lock = (struct TestLock *)handle;
	for (int i = 0; i < lock->count; i++)
		free(lock->entries[i]);
	free(lock->entries);
	free(lock);
}

LONG IoErr(void)
{
	return ioError;
}

LONG SetIoErr(LONG error)
{
	LONG previous = ioError;
	ioError = error;
	return previous;
}

BPTR CurrentDir(BPTR directory)
{
	BPTR previous = testCurrentDirectory;
	testCurrentDirectory = directory;
	if (relativeTest.active)
	{
		relativeTest.currentDirChanges++;
		ioError = ERROR_OBJECT_WRONG_TYPE;
	}
	return previous;
}

BOOL Info(BPTR handle, struct InfoData *info)
{
	assert(((uintptr_t)info & 3) == 0);
	if (lookaheadTest.root)
	{
		const struct TestLock *lock = (const struct TestLock *)handle;
		assert(!strcmp(lock->path, lookaheadTest.root));
		lookaheadTest.infoCalls++;
	}
	info->id_DiskType = lookaheadTest.flags & LOOK_DOS1 ? ID_FFS_DISK :
		lookaheadTest.flags & LOOK_DOS7 ? ID_LONG_FFS_DISK : ID_INTER_FFS_DISK;
	if (lookaheadTest.flags & LOOK_INFO_FAILED)
	{
		ioError = ERROR_OBJECT_WRONG_TYPE;
		return FALSE;
	}
	return TRUE;
}

void *AllocDosObject(ULONG type, void *tags)
{
	assert(type == DOS_FIB && !tags);
	if (scanTestFailAlloc(SCAN_TEST_FIB))
		return NULL;
	return calloc(1, sizeof(struct FileInfoBlock));
}

void FreeDosObject(ULONG type, void *info)
{
	assert(type == DOS_FIB);
	free(info);
}

static int visibleEntry(const struct dirent *entry)
{
	return strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..");
}

BOOL Examine(BPTR handle, struct FileInfoBlock *info)
{
	if (relativeTest.active)
		assert(testCurrentDirectory == relativeTest.initial);
	struct TestLock *lock = (struct TestLock *)handle;
	assert(strlcpy(info->fib_FileName, FilePart(lock->path), sizeof(info->fib_FileName)) <
		(int)sizeof(info->fib_FileName));
	info->fib_DirEntryType = lock->isDirectory ? ST_USERDIR : ST_FILE;
	if (examineDrawerAsLink && !strcmp(lock->path, "Canonical/GameTitle"))
		info->fib_DirEntryType = ST_LINKDIR;
	if (lock->isDirectory)
	{
		assert(!lock->entries);
		lock->count = scandir(lock->path, &lock->entries, visibleEntry, compareEntries);
		assert(lock->count >= 0);
	}
	info->next = 0;
	return TRUE;
}

BOOL ExNext(BPTR handle, struct FileInfoBlock *info)
{
	struct TestLock *lock = (struct TestLock *)handle;
	BOOL observed = lookaheadTest.root && !strcmp(lock->path, lookaheadTest.root);
	if (observed && ++lookaheadTest.nextCalls == lookaheadTest.failExNextAt)
	{
		ioError = ERROR_OBJECT_WRONG_TYPE;
		return FALSE;
	}
	const char *name;
	do
	{
		if (info->next == (unsigned int)lock->count)
		{
			ioError = ERROR_NO_MORE_ENTRIES;
			return FALSE;
		}
		unsigned int index = info->next++;
		if (observed && (lookaheadTest.flags & LOOK_REVERSE))
			index = lock->count - 1 - index;
		name = lock->entries[index]->d_name;
	} while (observed && (lookaheadTest.flags & LOOK_HIDE_LOWER) && !strcmp(name, "gamelaunch.data"));
	char path[640];
	assert(strlcpy(info->fib_FileName, name, sizeof(info->fib_FileName)) <
		(int)sizeof(info->fib_FileName));
	assert(strlcpy(path, lock->path, sizeof(path)) < (int)sizeof(path));
	assert(AddPart(path, name, sizeof(path)));
	struct stat status;
	assert(stat(path, &status) == 0);
	if (alternateDirectorySpelling && !strcmp(path, "Canonical/GameTitle"))
		strcpy(info->fib_FileName, "GAMETITLE");
	info->fib_DirEntryType = S_ISDIR(status.st_mode) ? ST_USERDIR : ST_FILE;
	if (observed && (lookaheadTest.flags & LOOK_LINK) && !strcmp(name, "gamelaunch.data"))
		info->fib_DirEntryType = ST_LINKDIR;
	if (relativeTest.syntax && !strcmp(lock->path, "Relative/Syntax"))
	{
		if (!strcmp(name, "Dummy"))
			strcpy(info->fib_FileName, "Sub/Child");
		if (!strcmp(name, "Sub"))
			info->fib_DirEntryType = ST_FILE;
	}
	return TRUE;
}

BOOL NameFromLock(BPTR handle, char *buffer, LONG size)
{
	struct TestLock *lock = (struct TestLock *)handle;
	nameFromLockCalls++;
	if (strlcpy(buffer, lock->path, size) < size)
		return TRUE;
	ioError = ERROR_LINE_TOO_LONG;
	return FALSE;
}

BOOL AddPart(char *path, const char *part, LONG size)
{
	size_t length = strlen(path);
	if (length + strlen(part) + 2 > (size_t)size)
		return FALSE;
	path[length++] = '/';
	strcpy(path + length, part);
	return TRUE;
}

const char *FilePart(const char *path)
{
	const char *name = strrchr(path, '/');
	return name ? name + 1 : path;
}

static void checkSmartSpaces(void)
{
	const struct { const char *input, *title; } cases[] = {
		{ "", "" },
		{ "X", "X" },
		{ "aB", "aB" },
		{ "KickOff2", "Kick Off 2" },
		{ "A10TankKiller2Disk", "A10 Tank Killer 2 Disk" },
		{ "XMLParser2D", "XMLParser 2 D" },
		{ "A1Z", "A1 Z" },
		{ "X1AB23CD", "X1 AB 23 CD" },
		{ "12345", "12345" },
		{ "99RedBalloons", "99 Red Balloons" },
		{ "Alien Breed2", "Alien Breed2" },
		{ "Alien\tBreed2", "Alien\tBreed2" },
		{ "AlienBreed2\n", "AlienBreed2\n" },
		{ " AlienBreed2", " Alien Breed 2" },
		{ "\tAlienBreed2", "\tAlien Breed 2" },
		{ "  AlienBreed2", "  AlienBreed2" },
		{ "A\351B", "A\351 B" },
	};
	char title[GAME_TITLE_CAPACITY];
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		formatDirectoryTitle(title, sizeof(title), cases[i].input);
		assert(!strcmp(title, cases[i].title));
	}

	char longName[260];
	for (size_t i = 0; i < sizeof(longName) - 1; i++)
		longName[i] = i % 2 ? 'a' : 'A';
	longName[sizeof(longName) - 1] = '\0';
	memset(title, '#', sizeof(title));
	formatDirectoryTitle(title, sizeof(title), longName);
	assert(title[sizeof(title) - 1] == '\0');
	for (size_t i = 0; i < sizeof(title) - 1; i++)
		assert(title[i] == "Aa "[i % 3]);

	char small[] = "########";
	formatDirectoryTitle(small, 7, longName);
	assert(!strcmp(small, "Aa Aa ") && small[7] == '#');
	longName[180] = '\t';
	formatDirectoryTitle(small, 7, longName);
	assert(!strcmp(small, "AaAaAa") && small[7] == '#');
	formatDirectoryTitle(small, 0, "Demo");
	formatDirectoryTitle(small, -1, "Demo");
	assert(!strcmp(small, "AaAaAa"));
	formatDirectoryTitle(small, 1, "Demo");
	assert(!small[0] && small[1] == 'a');

	assert(mkdir("A10TankKiller2Disk", 0700) == 0);
	FILE *slave = fopen("A10TankKiller2Disk/Test.slave", "wb");
	assert(slave && fclose(slave) == 0);
	struct NativeSettings settings = { .scan.drawerTitles = TRUE };
	assert(scanRepositories(NULL, "A10TankKiller2Disk", &settings, NULL).error == 0);
	const struct GameRecord *game = liveGameLibrary.first;
	assert(game && !game->next && !strcmp(game->title, "A10 Tank Killer 2 Disk"));
	gameLibraryClear(&liveGameLibrary);
}

static void writeLookaheadFile(const char *path, const char *content)
{
	FILE *file = fopen(path, "wb");
	assert(file && fputs(content, file) >= 0 && fclose(file) == 0);
}

static void checkMetadataLookahead(void)
{
	const char *drawers[] = { "LookPlain", "LookMeta", "LookMissing", "LookAlias", "LookCase",
		"LookDrawer", "LookEmpty", "LookLimit", "LookVoid", "LookWrapper" };
	for (size_t i = 0; i < sizeof(drawers) / sizeof(drawers[0]); i++)
	{
		assert(mkdir(drawers[i], 0700) == 0);
		if (strcmp(drawers[i], "LookVoid") && strcmp(drawers[i], "LookWrapper"))
		{
			char path[64];
			snprintf(path, sizeof(path), "%s/A.slave", drawers[i]);
			writeLookaheadFile(path, "");
		}
	}
	assert(mkdir("LookPlain/Child", 0700) == 0);
	writeLookaheadFile("LookPlain/Child/B.slave", "");
	writeLookaheadFile("LookPlain/Z.slave", "");
	assert(mkdir("LookMeta/Child", 0700) == 0);
	writeLookaheadFile("LookMeta/Child/B.slave", "");
	writeLookaheadFile("LookMeta/Tool", "");
	writeLookaheadFile("LookMeta/gamelaunch.data", "title=Shared\nexe=Tool\n");
	writeLookaheadFile("LookMissing/gamelaunch.data", "title=Shared\nexe=Missing\n");
	writeLookaheadFile("LookAlias/GAMELAUNCH.DATA", "title=Alias\nexe=Tool\n");
	writeLookaheadFile("LookAlias/Tool", "");
	/* Simulate a case-insensitive alias by hiding its lowercase host link from ExNext. */
	assert(symlink("GAMELAUNCH.DATA", "LookAlias/gamelaunch.data") == 0);
	writeLookaheadFile("LookCase/GAMELAUNCH.DATA", "title=Wrong\n");
	assert(mkdir("LookDrawer/gamelaunch.data", 0700) == 0);
	writeLookaheadFile("LookDrawer/gamelaunch.data/Nested.slave", "");
	writeLookaheadFile("LookEmpty/gamelaunch.data", "");
	writeLookaheadFile("LookLimit/B.slave", "");
	writeLookaheadFile("LookLimit/C.slave", "");
	writeLookaheadFile("LookLimit/D.slave", "");
	assert(mkdir("LookWrapper/Child", 0700) == 0);
	writeLookaheadFile("LookWrapper/Child/B.slave", "");

	const struct {
		const char *root, *label, *rows;
		unsigned int flags, failNext, locks, probeAt, nextCalls;
		LONG error;
	} cases[] = {
		{ "LookVoid", "empty drawer", "", 0, 0, 0, 0, 1, 0 },
		{ "LookPlain", "plain", "A.slave|LookPlain|0\nChild/B.slave|Child|0\nZ.slave|LookPlain|1\n",
		  LOOK_CHILD_BUSY | LOOK_NO_EXTRA_ALLOC, 0, 0, 0, 4, 0 },
		{ "LookPlain", "plain reverse", "Z.slave|LookPlain|0\nChild/B.slave|Child|0\nA.slave|LookPlain|1\n",
		  LOOK_REVERSE | LOOK_CHILD_BUSY | LOOK_DOS7 | LOOK_NO_EXTRA_ALLOC, 0, 0, 0, 4, 0 },
		{ "LookMeta", "metadata last", "A.slave|Shared|0\nChild/B.slave|Child|0\nTool|Shared|0\n",
		  0, 0, 1, 4, 5, 0 },
		{ "LookMeta", "metadata first", "Tool|Shared|0\nChild/B.slave|Child|0\nA.slave|Shared|1\n",
		  LOOK_REVERSE, 0, 1, 1, 5, 0 },
		{ "LookMissing", "missing exe", "A.slave|Shared|0\n", 0, 0, 1, 2, 3, 0 },
		{ "LookAlias", "uppercase alias", "A.slave|Alias|0\n", LOOK_HIDE_LOWER, 0, 1, 2, 4, 0 },
		{ "LookCase", "uppercase lock miss", "A.slave|LookCase|0\n", 0, 0, 1, 2, 3, 0 },
		{ "LookDrawer", "metadata drawer", "A.slave|LookDrawer|0\ngamelaunch.data/Nested.slave|gamelaunch.data|0\n",
		  0, 0, 2, 2, 3, 0 },
		{ "LookDrawer", "metadata link", "A.slave|LookDrawer|0\n", LOOK_LINK, 0, 1, 2, 3, 0 },
		{ "LookEmpty", "empty metadata", "A.slave|LookEmpty|0\n", 0, 0, 1, 2, 3, 0 },
		{ "LookMeta", "listing error", "A.slave|Shared|0\nChild/B.slave|Child|0\n",
		  0, 3, 1, 3, 3, ERROR_OBJECT_WRONG_TYPE },
		{ "LookMeta", "child error wins", "A.slave|Shared|0\n",
		  LOOK_BLOCK_CHILD, 3, 1, 3, 3, ERROR_OBJECT_IN_USE },
		{ "LookMeta", "metadata allocation fails before rows", "",
		  LOOK_FAIL_METADATA, 3, 1, 3, 3, ERROR_NO_FREE_STORE },
		{ "LookLimit", "prefix limit", "A.slave|LookLimit|0\nB.slave|LookLimit|1\nC.slave|LookLimit|2\nD.slave|LookLimit|3\n",
		  0, 0, 1, 4, 5, 0 },
		{ "LookMeta", "DOS1 unlisted lock succeeds", "A.slave|Shared|0\nChild/B.slave|Child|0\n",
		  LOOK_DOS1 | LOOK_HIDE_LOWER, 0, 1, 0, 4, 0 },
		{ "LookMeta", "Info failure unlisted lock succeeds", "A.slave|Shared|0\nChild/B.slave|Child|0\n",
		  LOOK_INFO_FAILED | LOOK_HIDE_LOWER, 0, 1, 0, 4, 0 },
		{ "LookWrapper", "final child reuses prefix", "Child/B.slave|Child|0\n",
		  LOOK_CHILD_REUSE | LOOK_NO_EXTRA_ALLOC, 0, 0, 0, 2, 0 },
	};

	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		memset(&lookaheadTest, 0, sizeof(lookaheadTest));
		lookaheadTest.root = cases[i].root;
		lookaheadTest.flags = cases[i].flags;
		lookaheadTest.failExNextAt = cases[i].failNext;
		if (cases[i].flags & LOOK_FAIL_METADATA)
			scanTestSetAllocFailure(SCAN_TEST_GAME, 0, 2);
		struct NativeSettings settings = { .scan.metadataTitles = TRUE, .scan.drawerTitles = TRUE, .scan.literalSpacing = TRUE };
		unsigned int mallocBefore = scanTestMallocCalls();
		struct RepositoryScanResult result = scanRepositories(NULL, cases[i].root, &settings, NULL);
		unsigned int allocations = scanTestMallocCalls() - mallocBefore;
		printf("%s: root ExNext=%u, metadata locks=%u, first lock after ExNext=%u, child locks=%u, Info=%u, malloc=%u, error=%ld\n",
			cases[i].label, lookaheadTest.nextCalls, lookaheadTest.metadataLocks,
			lookaheadTest.probeAt, lookaheadTest.childMetadataLocks, lookaheadTest.infoCalls,
			allocations, (long)result.error);
		assert(result.error == cases[i].error);
		assert(result.save == (result.error == ERROR_NO_FREE_STORE ? REPOSITORY_SAVE_SKIP : REPOSITORY_SAVE_REQUEST));
		assert(lookaheadTest.infoCalls == 1 && lookaheadTest.metadataLocks == cases[i].locks &&
			lookaheadTest.probeAt == cases[i].probeAt && lookaheadTest.nextCalls == cases[i].nextCalls);
		if (cases[i].flags & (LOOK_CHILD_BUSY | LOOK_CHILD_REUSE))
			assert(lookaheadTest.childMetadataLocks == ((cases[i].flags & LOOK_CHILD_BUSY) != 0));
		if (cases[i].flags & LOOK_NO_EXTRA_ALLOC)
			assert(allocations == 4); /* One lock and one names block per visited drawer. */
		char rows[320] = "";
		size_t size = 0;
		for (const struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
		{
			assert(!strncmp(game->path, cases[i].root, strlen(cases[i].root)));
			int used = snprintf(rows + size, sizeof(rows) - size, "%s|%s|%d\n",
				game->path + strlen(cases[i].root) + 1, game->title, game->instance);
			assert(used >= 0 && (size_t)used < sizeof(rows) - size);
			size += used;
		}
		assert(!strcmp(rows, cases[i].rows));
		gameLibraryClear(&liveGameLibrary);
	}
	memset(&lookaheadTest, 0, sizeof(lookaheadTest));
	lookaheadTest.root = "LookVoid";
	struct NativeSettings metadataDisabled = {0};
	assert(scanRepositories(NULL, lookaheadTest.root, &metadataDisabled, NULL).error == 0);
	assert(lookaheadTest.infoCalls == 0 && lookaheadTest.metadataLocks == 0 && lookaheadTest.nextCalls == 1);
	memset(&lookaheadTest, 0, sizeof(lookaheadTest));
}

static void checkRelativeChildLocks(void)
{
	assert(mkdir("Relative", 0700) == 0);
	assert(mkdir("Relative/Prior", 0700) == 0);
	assert(mkdir("Relative/Root", 0700) == 0);
	assert(mkdir("Relative/Root/Child", 0700) == 0);
	writeLookaheadFile("Relative/Root/Child/A.slave", "");
	BPTR prior = Lock("Relative/Prior", SHARED_LOCK);
	assert(prior && CurrentDir(prior) == 0);
	struct NativeSettings settings = { .scan.drawerTitles = TRUE, .scan.literalSpacing = TRUE };
	const struct { LONG relativeError, absoluteError; } cases[] = {
		{ 0, 0 },
		{ ERROR_LINE_TOO_LONG, 0 },
		{ ERROR_LINE_TOO_LONG, ERROR_OBJECT_IN_USE },
		{ ERROR_OBJECT_IN_USE, ERROR_OBJECT_IN_USE },
	};
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		memset(&relativeTest, 0, sizeof(relativeTest));
		relativeTest.active = TRUE;
		relativeTest.initial = prior;
		relativeTest.childPath = "Relative/Root/Child";
		relativeTest.relativeError = cases[i].relativeError;
		relativeTest.absoluteError = cases[i].absoluteError;
		/* Entry failure comes first and must outrank the eventual listing error. */
		if (cases[i].absoluteError)
		{
			memset(&lookaheadTest, 0, sizeof(lookaheadTest));
			lookaheadTest.root = "Relative/Root";
			lookaheadTest.failExNextAt = 2;
		}
		LONG error = scanRepositories(NULL, "Relative/Root", &settings, NULL).error;
		assert(error == cases[i].absoluteError && testCurrentDirectory == prior);
		assert(relativeTest.relativeLocks == 1 && relativeTest.currentDirChanges == 2);
		assert(relativeTest.absoluteLocks == (cases[i].relativeError ? 1 : 0));
		const struct GameRecord *game = liveGameLibrary.first;
		if (error)
			assert(!game);
		else
			assert(game && !game->next && !strcmp(game->path, "Relative/Root/Child/A.slave"));
		gameLibraryClear(&liveGameLibrary);
		memset(&lookaheadTest, 0, sizeof(lookaheadTest));
	}
	memset(&relativeTest, 0, sizeof(relativeTest));
	assert(mkdir("Relative/Syntax", 0700) == 0);
	assert(mkdir("Relative/Syntax/Colon:Child", 0700) == 0);
	assert(mkdir("Relative/Syntax/Sub", 0700) == 0);
	assert(mkdir("Relative/Syntax/Sub/Child", 0700) == 0);
	assert(mkdir("Relative/Syntax/Dummy", 0700) == 0);
	writeLookaheadFile("Relative/Syntax/Colon:Child/B.slave", "");
	writeLookaheadFile("Relative/Syntax/Sub/Child/C.slave", "");
	relativeTest.active = relativeTest.syntax = TRUE;
	relativeTest.initial = prior;
	assert(scanRepositories(NULL, "Relative/Syntax", &settings, NULL).error == 0);
	assert(relativeTest.relativeLocks == 0 && relativeTest.currentDirChanges == 0 &&
		relativeTest.absoluteLocks == 2 && testCurrentDirectory == prior);
	const struct GameRecord *game = liveGameLibrary.first;
	assert(game && !strcmp(game->path, "Relative/Syntax/Colon:Child/B.slave"));
	assert(game->next && !game->next->next && !strcmp(game->next->path, "Relative/Syntax/Sub/Child/C.slave"));
	gameLibraryClear(&liveGameLibrary);
	memset(&relativeTest, 0, sizeof(relativeTest));
	assert(CurrentDir(0) == prior);
	UnLock(prior);
	puts("PASS: relative child Lock, absolute fallback, syntax rejection, restoration and first error");
}

static void writeSlave(unsigned int version, BOOL magic, unsigned int offset, const char *title)
{
	unsigned char header[72] = { 0 };
	memcpy(header + 36, magic ? "WHDLOADS" : "Invalid!", 8);
	header[44] = version >> 8;
	header[45] = version & 255;
	header[68] = offset >> 8;
	header[69] = offset & 255;
	FILE *file = fopen("Repo/Ready/Game.slave", "wb");
	assert(file);
	assert(fwrite(header, 1, sizeof(header), file) == sizeof(header));
	assert(fwrite(title, 1, strlen(title) + 1, file) == strlen(title) + 1);
	assert(fclose(file) == 0);
}

static void checkSlaveTitle(unsigned int version, BOOL magic, unsigned int offset,
	const char *stored, const char *expected)
{
	writeSlave(version, magic, offset, stored);
	struct NativeSettings settings = { 0 };
	assert(scanRepositories(NULL, "Repo/Ready", &settings, NULL).error == 0);
	const struct GameRecord *game = liveGameLibrary.first;
	assert(game && !game->next && !strcmp(game->title, expected));
	gameLibraryClear(&liveGameLibrary);
}

static void checkMetadataAndRetry(void)
{
	struct NativeSettings settings = { .scan.metadataTitles = TRUE, .scan.drawerTitles = TRUE };
	assert(scanRepositories(NULL, "Repo/Ready", &settings, NULL).error == 0);
	const struct GameRecord *untagged = liveGameLibrary.first;
	assert(untagged && !untagged->next && !strcmp(untagged->title, "Ready"));
	gameLibraryClear(&liveGameLibrary);

	FILE *file = fopen("Repo/Ready/gamelaunch.data", "w");
	assert(file);
	assert(fputs("title=Metadata Title\r\ngenre=Platform\r\nchipset=ECS\r\n"
	             "year=abc\r\nplayers=2\r\nexe=invalid.slave\r\ntitle=", file) != EOF);
	for (int i = 0; i < 400; i++)
		assert(fputc('x', file) != EOF);
	assert(fputs("\n", file) != EOF && fclose(file) == 0);

	assert(scanRepositories(NULL, "Repo", &settings, NULL).error == ERROR_OBJECT_IN_USE);
	struct GameRecord *game = liveGameLibrary.first;
	assert(game && !game->next && !strcmp(game->title, "Metadata Title"));
	assert(!strcmp(game->path, "Repo/Ready/Game.slave"));
	assert(!strcmp(game->genre, "Platform") && !strcmp(game->chipset, "ECS"));
	assert(game->year == 0 && game->players == 2);

	game->favourite = 1;
	game->playCount = 8;
	game->hidden = 1;
	game->recentlyPlayed = 1;
	game->year = 1994;
	game->players = 3;
	strcpy(game->customTitle, "Custom Title");
	strcpy(game->title, "Old Title");
	assert(scanRepositories(NULL, "Repo/Ready", &settings, NULL).error == 0);
	assert(liveGameLibrary.first == game && !game->next);
	assert(!strcmp(game->title, "Metadata Title") && !strcmp(game->customTitle, "Custom Title"));
	assert(game->favourite == 1 && game->playCount == 8 && game->hidden == 1);
	assert(game->recentlyPlayed == 1 && game->year == 1994 && game->players == 3);

	settings.scan.metadataTitles = FALSE;
	settings.scan.lastTitleMode = nativeScanSetup(&settings);
	assert(scanRepositories(NULL, "Repo/Ready", &settings, NULL).error == 0);
	assert(!strcmp(game->title, "Metadata Title"));
	settings.scan.lastTitleMode = 7;
	assert(scanRepositories(NULL, "Repo/Ready", &settings, NULL).error == 0);
	assert(!strcmp(game->title, "Ready") && !game->next);
	gameLibraryClear(&liveGameLibrary);
}

struct DrawerProgress
{
	const char *const *names;
	size_t count, seen;
};

static void recordDrawer(void *context, const char *name)
{
	struct DrawerProgress *progress = context;
	assert(progress->seen < progress->count);
	assert(!strcmp(name, progress->names[progress->seen++]));
	SetIoErr(ERROR_LINE_TOO_LONG);
}

static void checkScanOutcomes(void)
{
	struct RepositoryDirectory ready = { .path = "Repo/Ready" };
	struct RepositoryDirectory unavailable = { .path = "Repo/Offline", .next = &ready };
	struct NativeSettings settings = { .scan.drawerTitles = TRUE, .scan.lastTitleMode = 7 };
	const char *const names[] = { "Ready" };
	struct DrawerProgress progress = { .names = names, .count = 1 };
	const struct RepositoryScanProgress hook = { recordDrawer, &progress };

	struct RepositoryScanResult result = scanRepositories(&unavailable, NULL, &settings, &hook);
	assert(result.error == ERROR_OBJECT_IN_USE && result.save == REPOSITORY_SAVE_REQUEST);
	assert(progress.seen == progress.count);
	assert(settings.scan.lastTitleMode == 7 && liveGameLibrary.first);
	gameLibraryClear(&liveGameLibrary);

	struct RepositoryDirectory following = { .path = "Repo/Ready" };
	ready.next = &following;
	readyLocks = 0;
	scanTestSetAllocFailure(SCAN_TEST_FIB, 0, 2);
	result = scanRepositories(&ready, NULL, &settings, &hook);
	assert(result.error == ERROR_NO_FREE_STORE && result.save == REPOSITORY_SAVE_SKIP);
	assert(settings.scan.lastTitleMode == 7 && !liveGameLibrary.first && readyLocks == 1);

	result = scanRepositories(NULL, "Repo/Ready", &settings, NULL);
	assert(result.error == 0 && result.save == REPOSITORY_SAVE_REQUEST);
	assert(settings.scan.lastTitleMode == nativeScanSetup(&settings) && liveGameLibrary.first);
	assert(!strcmp(liveGameLibrary.first->title, "Ready"));
	settings.scan.metadataTitles = TRUE;
	result = scanRepositories(NULL, "Repo/Ready", &settings, NULL);
	assert(result.error == 0 && result.save == REPOSITORY_SAVE_REQUEST);
	assert(!strcmp(liveGameLibrary.first->title, "Metadata Title"));
	gameLibraryClear(&liveGameLibrary);
	settings.scan.metadataTitles = FALSE;
	assert(scanRepositories(NULL, "Repo/Ready", &settings, NULL).error == 0);
	strcpy(liveGameLibrary.first->title, "Edited");
	assert(scanRepositories(NULL, "Repo/Ready", &settings, NULL).error == 0);
	assert(!strcmp(liveGameLibrary.first->title, "Edited"));
	settings.scan.literalSpacing = TRUE;
	assert(scanRepositories(NULL, "Repo/Ready", &settings, NULL).error == 0);
	assert(!strcmp(liveGameLibrary.first->title, "Ready"));
	gameLibraryClear(&liveGameLibrary);
}

static void checkCanonicalChildPaths(void)
{
	assert(mkdir("Canonical", 0700) == 0);
	assert(mkdir("Canonical/GameTitle", 0700) == 0);
	assert(mkdir("Canonical/GameTitle/Deep", 0700) == 0);
	FILE *slave = fopen("Canonical/GameTitle/Deep/Test.slave", "wb");
	assert(slave && fclose(slave) == 0);
	struct NativeSettings settings = { .scan.drawerTitles = TRUE, .scan.literalSpacing = TRUE };
	const char *const names[] = { "Canonical", "GameTitle", "Deep" };
	const struct {
		BOOL alternateSpelling, linkType;
		unsigned int expectedCalls;
	} cases[] = {{ FALSE, FALSE, 1 }, { TRUE, FALSE, 2 }, { FALSE, TRUE, 2 }};
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		alternateDirectorySpelling = cases[i].alternateSpelling;
		examineDrawerAsLink = cases[i].linkType;
		nameFromLockCalls = 0;
		struct DrawerProgress progress = { .names = names, .count = sizeof(names) / sizeof(names[0]) };
		const struct RepositoryScanProgress hook = { recordDrawer, &progress };
		assert(scanRepositories(NULL, "ScanAlias:", &settings, &hook).error == 0);
		assert(progress.seen == progress.count);
		const struct GameRecord *game = liveGameLibrary.first;
		assert(game && !game->next && !strcmp(game->path, "Canonical/GameTitle/Deep/Test.slave"));
		assert(!strcmp(game->title, "Deep"));
		assert(nameFromLockCalls == cases[i].expectedCalls);
		gameLibraryClear(&liveGameLibrary);
	}
	alternateDirectorySpelling = FALSE;
	examineDrawerAsLink = FALSE;
}

static void checkProgressPreservesDosError(void)
{
	lookaheadTest.root = "LookVoid";
	struct NativeSettings settings = { .scan.metadataTitles = TRUE };
	const char *const names[] = { "LookVoid" };
	struct DrawerProgress progress = { .names = names, .count = 1 };
	const struct RepositoryScanProgress hook = { recordDrawer, &progress };
	assert(scanRepositories(NULL, lookaheadTest.root, &settings, &hook).error == 0);
	assert(progress.seen == progress.count && IoErr() == ERROR_NO_MORE_ENTRIES);
	memset(&lookaheadTest, 0, sizeof(lookaheadTest));
}

static void writeBoundaryLine(FILE *file, const char *key)
{
	assert(fputs(key, file) >= 0);
	for (size_t i = strlen(key); i < GAME_PATH_CAPACITY + 6; i++)
		assert(fputc('X', file) != EOF);
	assert(fputs("\r\n", file) >= 0);
}

static void checkSharedMetadata(void)
{
	FILE *file = fopen("shared.data", "wb");
	assert(file);
	assert(fputs("title=Early\r\ntitle=Later\r\nTitle=Wrong\r\ntitle=\r\nmissing\n"
		"exe=Tool\nexe=Other.SlAvE\nplayers=o9\nplayers=3\nplayers=4fail\n"
		"year=0002147483647\nyear=2147483648\nyear=9999999999999999999999\nyear=+1\n"
		"by=Early Publisher\r\nby=Good Publisher\r\nby=\r\nlemon=123\nlemon=oops\n"
		"hol=1234567890123456\nhol=42\nPouet=1\n", file) >= 0);
	writeBoundaryLine(file, "title=");
	writeBoundaryLine(file, "by=");
	assert(fputs("pouet=27", file) >= 0 && fclose(file) == 0);

	struct GameRecord game = {0};
	struct GameInfoMetadata info = {0};
	readGameScanMetadata("shared.data", &game);
	readGameInfoMetadata("shared.data", &info);
	assert(strlen(game.title) == sizeof(game.title) - 1 && game.title[0] == 'X');
	assert(!strcmp(game.path, "Tool") && game.players == 3);
	assert(game.year == 2147483647);
	assert(!strcmp(info.publisher, "Good Publisher"));
	assert(!strcmp(info.linkIds[0], "123") && !strcmp(info.linkIds[1], "42") &&
		!strcmp(info.linkIds[2], "27"));
}

int main(int argc, char **argv)
{
	assert(argc == 1 || (argc == 2 && !strcmp(argv[1], "--scan-scale")));
	checkSmartSpaces();
	checkMetadataLookahead();
	checkRelativeChildLocks();
	checkSlaveTitle(9, TRUE, 40, "Old header", "Ready");
	checkSlaveTitle(10, FALSE, 40, "Wrong magic", "Ready");
	checkSlaveTitle(10, TRUE, 2048, "Past EOF", "Ready");
	checkSlaveTitle(10, TRUE, 40, "NUL title", "NUL title");
	checkSlaveTitle(10, TRUE, 40, "LF title\nIgnored", "LF title");
	char longTitle[201], expected[GAME_TITLE_CAPACITY];
	memset(longTitle, 'X', sizeof(longTitle) - 1);
	longTitle[sizeof(longTitle) - 1] = '\0';
	strlcpy(expected, longTitle, sizeof(expected));
	checkSlaveTitle(10, TRUE, 40, longTitle, expected);
	checkMetadataAndRetry();
	checkScanOutcomes();
	checkCanonicalChildPaths();
	checkProgressPreservesDosError();
	checkSharedMetadata();
	checkScanScale(argc == 2);
	puts("PASS: repository error recovery, scan options, metadata, and WHDLoad title parsing");
	return 0;
}
