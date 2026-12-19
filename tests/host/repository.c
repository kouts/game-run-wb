#include <assert.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <proto/dos.h>
#include "library-records-file.h"
#include "repository.h"
#include "repositoryDraft.h"
#include "libraryGames.h"
#include "textUtilities.h"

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
static BOOL omitDrawerName;
static BPTR testCurrentDirectory;
static struct {
	BPTR initial;
	const char *childPath;
	LONG relativeError, absoluteError;
	unsigned int relativeLocks, absoluteLocks, currentDirChanges;
	BOOL active, syntax;
} relativeTest;

static struct {
	const char *drawer;
	unsigned int failAt, calls;
	BOOL reverse;
} listingTest;
static unsigned int retiredMetadataLocks, retiredMetadataOpens;
static unsigned int slaveOpens;
static const char *scanAliasTarget = "Canonical";

void checkScanScale(BOOL extended);

static enum SavedListSaveResult saveResult = SAVED_LIST_SAVED;
static unsigned int saves;

enum SavedListSaveResult saveRepositoryScan(struct SavedListSession *session, struct RepositoryDraft *draft)
{
	assert(session && draft);
	saves++;
	return saveResult;
}

static struct RepositoryScanResult scanTestRepositories(struct RepositoryDirectory *first,
	const struct RepositoryScanProgress *progress)
{
	struct SavedListSession session = {0};
	struct RepositoryDraft draft = { .first = first };
	struct RepositoryScanResult result = scanAndSaveRepositories(&session, &draft, progress);
	assert(draft.first == first);
	return result;
}

struct RepositoryScanResult scanTestRoot(const char *path, const struct RepositoryScanProgress *progress)
{
	struct RepositoryDirectory root = {0};
	assert(strlen(path) < sizeof(root.path));
	strcpy(root.path, path);
	return scanTestRepositories(&root, progress);
}

static int compareEntries(const struct dirent **left, const struct dirent **right)
{
	return strcmp((*left)->d_name, (*right)->d_name);
}

static BOOL isRetiredMetadataPath(const char *path)
{
	const char *name = FilePart(path);
	return !strcasecmp(name, "game-metadata.txt") || !strcasecmp(name, "RetiredTool");
}

FILE *scanTestOpenFile(const char *path, const char *mode)
{
	if (isRetiredMetadataPath(path))
		retiredMetadataOpens++;
	return (fopen)(path, mode);
}

BPTR Open(const char *path, LONG mode)
{
	if (mode != MODE_OLDFILE)
		return 0;
	if (strstr(path, ".slave"))
		slaveOpens++;
	return (BPTR)(fopen)(path, "rb");
}

BOOL Close(BPTR file)
{
	return fclose((FILE *)file) == 0;
}

LONG Seek(BPTR file, LONG offset, LONG origin)
{
	int whence = origin == OFFSET_BEGINNING ? SEEK_SET : origin == OFFSET_CURRENT ? SEEK_CUR : SEEK_END;
	long previous = ftell((FILE *)file);
	return previous >= 0 && fseek((FILE *)file, offset, whence) == 0 ? previous : -1;
}

LONG Read(BPTR file, void *buffer, LONG length)
{
	return (LONG)fread(buffer, 1, (size_t)length, (FILE *)file);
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
		path = scanAliasTarget;
	if (!strcmp(path, "Canonical/GAMETITLE"))
		path = "Canonical/GameTitle";
	if (!strcmp(path, "Repo/Ready"))
		readyLocks++;
	if (isRetiredMetadataPath(path))
		retiredMetadataLocks++;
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
	assert(copyText(lock->path, path, sizeof(lock->path)) < (int)sizeof(lock->path));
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
	assert(copyText(info->fib_FileName, FilePart(lock->path), sizeof(info->fib_FileName)) <
		(int)sizeof(info->fib_FileName));
	if (omitDrawerName && lock->isDirectory)
		info->fib_FileName[0] = '\0';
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
	BOOL observed = listingTest.drawer && !strcmp(lock->path, listingTest.drawer);
	if (observed && ++listingTest.calls == listingTest.failAt)
	{
		ioError = ERROR_OBJECT_WRONG_TYPE;
		return FALSE;
	}
	if (info->next == (unsigned int)lock->count)
	{
		ioError = ERROR_NO_MORE_ENTRIES;
		return FALSE;
	}
	unsigned int index = info->next++;
	if (observed && listingTest.reverse)
		index = lock->count - 1 - index;
	const char *name = lock->entries[index]->d_name;
	char path[640];
	assert(copyText(info->fib_FileName, name, sizeof(info->fib_FileName)) <
		(int)sizeof(info->fib_FileName));
	assert(copyText(path, lock->path, sizeof(path)) < (int)sizeof(path));
	assert(AddPart(path, name, sizeof(path)));
	struct stat status;
	assert(stat(path, &status) == 0);
	if (alternateDirectorySpelling && !strcmp(path, "Canonical/GameTitle"))
		strcpy(info->fib_FileName, "GAMETITLE");
	info->fib_DirEntryType = S_ISDIR(status.st_mode) ? ST_USERDIR : ST_FILE;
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
	if (copyText(buffer, lock->path, size) < size)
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
	struct RepositoryScanResult result = scanTestRoot("A10TankKiller2Disk", NULL);
	assert(result.error == 0 && result.added == 1);
	const struct GameRecord *game = liveGameLibrary.first;
	assert(game && !game->next && !strcmp(game->title, "A10 Tank Killer 2 Disk"));
	gameLibraryClear(&liveGameLibrary);

	omitDrawerName = TRUE;
	result = scanTestRoot("A10TankKiller2Disk", NULL);
	omitDrawerName = FALSE;
	assert(result.error == 0 && result.added == 1);
	game = liveGameLibrary.first;
	assert(game && !game->next && !strcmp(game->title, "Test.slave"));
	gameLibraryClear(&liveGameLibrary);
}

static void writeFixtureFile(const char *path, const char *content)
{
	FILE *file = fopen(path, "wb");
	assert(file && fputs(content, file) >= 0 && fclose(file) == 0);
}

static void checkTraversalOrder(void)
{
	assert(mkdir("Traversal", 0700) == 0);
	assert(mkdir("Traversal/Child", 0700) == 0);
	writeFixtureFile("Traversal/A.slave", "");
	writeFixtureFile("Traversal/Child/B.slave", "");
	writeFixtureFile("Traversal/Z.slave", "");

	const struct {
		const char *first, *last;
		BOOL reverse;
		unsigned int failAt;
		LONG error;
	} cases[] = {
		{ "Traversal/A.slave", "Traversal/Z.slave", FALSE, 0, 0 },
		{ "Traversal/Z.slave", "Traversal/A.slave", TRUE, 0, 0 },
		{ "Traversal/A.slave", NULL, FALSE, 3, ERROR_OBJECT_WRONG_TYPE },
	};
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		listingTest.drawer = "Traversal";
		listingTest.reverse = cases[i].reverse;
		listingTest.failAt = cases[i].failAt;
		listingTest.calls = 0;
		struct RepositoryScanResult result = scanTestRoot("Traversal", NULL);
		assert(result.error == cases[i].error && result.save == SAVED_LIST_SAVED);
		assert(result.added == (cases[i].last ? 3 : 2));
		assert(listingTest.calls == (cases[i].failAt ? cases[i].failAt : 4));
		const struct GameRecord *game = liveGameLibrary.first;
		assert(game && !strcmp(game->path, cases[i].first));
		const char *firstTitle = cases[i].last ?
			(!strcmp(cases[i].first, "Traversal/A.slave") ? "A" : "Z") : "Traversal";
		assert(!strcmp(game->title, firstTitle) && game->instance == 0);
		game = game->next;
		assert(game && !strcmp(game->path, "Traversal/Child/B.slave"));
		assert(!strcmp(game->title, "Child") && game->instance == 0);
		if (cases[i].last)
		{
			game = game->next;
			assert(game && !strcmp(game->path, cases[i].last));
			const char *lastTitle = !strcmp(cases[i].last, "Traversal/A.slave") ? "A" : "Z";
			assert(!strcmp(game->title, lastTitle) && game->instance == 0);
		}
		assert(!game->next);
		gameLibraryClear(&liveGameLibrary);
	}
	memset(&listingTest, 0, sizeof(listingTest));
}

static void checkRelativeChildLocks(void)
{
	assert(mkdir("Relative", 0700) == 0);
	assert(mkdir("Relative/Prior", 0700) == 0);
	assert(mkdir("Relative/Root", 0700) == 0);
	assert(mkdir("Relative/Root/Child", 0700) == 0);
	writeFixtureFile("Relative/Root/Child/A.slave", "");
	BPTR prior = Lock("Relative/Prior", SHARED_LOCK);
	assert(prior && CurrentDir(prior) == 0);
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
			memset(&listingTest, 0, sizeof(listingTest));
			listingTest.drawer = "Relative/Root";
			listingTest.failAt = 2;
		}
		LONG error = scanTestRoot("Relative/Root", NULL).error;
		assert(error == cases[i].absoluteError && testCurrentDirectory == prior);
		assert(relativeTest.relativeLocks == 1 && relativeTest.currentDirChanges == 2);
		assert(relativeTest.absoluteLocks == (cases[i].relativeError ? 1 : 0));
		const struct GameRecord *game = liveGameLibrary.first;
		if (error)
			assert(!game);
		else
			assert(game && !game->next && !strcmp(game->path, "Relative/Root/Child/A.slave"));
		gameLibraryClear(&liveGameLibrary);
		memset(&listingTest, 0, sizeof(listingTest));
	}
	memset(&relativeTest, 0, sizeof(relativeTest));
	assert(mkdir("Relative/Syntax", 0700) == 0);
	assert(mkdir("Relative/Syntax/Colon:Child", 0700) == 0);
	assert(mkdir("Relative/Syntax/Sub", 0700) == 0);
	assert(mkdir("Relative/Syntax/Sub/Child", 0700) == 0);
	assert(mkdir("Relative/Syntax/Dummy", 0700) == 0);
	writeFixtureFile("Relative/Syntax/Colon:Child/B.slave", "");
	writeFixtureFile("Relative/Syntax/Sub/Child/C.slave", "");
	relativeTest.active = relativeTest.syntax = TRUE;
	relativeTest.initial = prior;
	assert(scanTestRoot("Relative/Syntax", NULL).error == 0);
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

static void writeSlave(const char *path, const char *title)
{
	unsigned char header[72] = { 0 };
	memcpy(header + 36, "WHDLOADS", 8);
	header[45] = 10;
	header[69] = 40;
	FILE *file = fopen(path, "wb");
	assert(file);
	assert(fwrite(header, 1, sizeof(header), file) == sizeof(header));
	assert(fwrite(title, 1, strlen(title) + 1, file) == strlen(title) + 1);
	assert(fclose(file) == 0);
}

static void checkTitleAt(const char *path, const char *title, int instance)
{
	const struct GameRecord *game = gameLibraryFindPath(&liveGameLibrary, path);
	assert(game && !strcmp(game->title, title) && game->instance == instance);
}

static void checkHeaderTitleCollisions(void)
{
	assert(mkdir("OrdinaryScan", 0700) == 0);
	writeSlave("OrdinaryScan/Only.slave", "Must Not Be Read");
	slaveOpens = 0;
	struct GameRecord *game = scanTestRoot("OrdinaryScan", NULL).added ? liveGameLibrary.first : NULL;
	assert(game && !game->next && !strcmp(game->title, "Ordinary Scan") && slaveOpens == 0);
	gameLibraryClear(&liveGameLibrary);

	assert(mkdir("TitleCollisions", 0700) == 0);
	assert(mkdir("TitleCollisions/Distinct", 0700) == 0);
	writeSlave("TitleCollisions/Distinct/One.slave", "First Header Title");
	writeSlave("TitleCollisions/Distinct/Two.slave", "Second Header Title");
	writeSlave("TitleCollisions/Distinct/Three.slave", "Third Header Title");
	assert(mkdir("TitleCollisions/Repeated", 0700) == 0);
	writeSlave("TitleCollisions/Repeated/First.slave", "Repeated Header");
	writeSlave("TitleCollisions/Repeated/Second.slave", "Repeated Header");
	assert(mkdir("TitleCollisions/Malformed", 0700) == 0);
	writeFixtureFile("TitleCollisions/Malformed/BadHeader.slave", "not a WHDLoad slave header");
	writeSlave("TitleCollisions/Malformed/Valid.slave", "Valid Header");
	assert(mkdir("TitleCollisions/OtherOne", 0700) == 0);
	writeSlave("TitleCollisions/OtherOne/Game.slave", "");
	assert(mkdir("TitleCollisions/OtherTwo", 0700) == 0);
	writeSlave("TitleCollisions/OtherTwo/Game.slave", "");
	assert(mkdir("TitleCollisions/GroupOne", 0700) == 0);
	assert(mkdir("TitleCollisions/GroupOne/Alpha", 0700) == 0);
	writeSlave("TitleCollisions/GroupOne/Alpha/One.slave", "");
	assert(mkdir("TitleCollisions/GroupTwo", 0700) == 0);
	assert(mkdir("TitleCollisions/GroupTwo/Alpha", 0700) == 0);
	writeSlave("TitleCollisions/GroupTwo/Alpha/Two.slave", "");

	slaveOpens = 0;
	struct RepositoryScanResult result = scanTestRoot("TitleCollisions", NULL);
	assert(result.error == 0 && result.save == SAVED_LIST_SAVED && result.added == 11);
	/* Header reads happen only inside same-drawer title collisions. */
	assert(slaveOpens == 7);
	checkTitleAt("TitleCollisions/Distinct/One.slave", "First Header Title", 0);
	checkTitleAt("TitleCollisions/Distinct/Two.slave", "Second Header Title", 0);
	checkTitleAt("TitleCollisions/Distinct/Three.slave", "Third Header Title", 0);
	checkTitleAt("TitleCollisions/Repeated/First.slave", "First", 0);
	checkTitleAt("TitleCollisions/Repeated/Second.slave", "Second", 0);
	checkTitleAt("TitleCollisions/Malformed/BadHeader.slave", "Bad Header", 0);
	checkTitleAt("TitleCollisions/Malformed/Valid.slave", "Valid Header", 0);
	checkTitleAt("TitleCollisions/OtherOne/Game.slave", "Other One", 0);
	checkTitleAt("TitleCollisions/OtherTwo/Game.slave", "Other Two", 0);
	checkTitleAt("TitleCollisions/GroupOne/Alpha/One.slave", "Alpha", 0);
	checkTitleAt("TitleCollisions/GroupTwo/Alpha/Two.slave", "Alpha", 1);
	gameLibraryClear(&liveGameLibrary);
}

static struct GameRecord *scanRetiredMetadataFixture(ULONG added)
{
	struct RepositoryScanResult result = scanTestRoot("RetiredMetadata", NULL);
	assert(result.error == 0 && result.save == SAVED_LIST_SAVED);
	assert(result.added == added);
	assert(retiredMetadataLocks == 0 && retiredMetadataOpens == 0);
	struct GameRecord *game = liveGameLibrary.first;
	assert(game && !game->next && !strcmp(game->path, "RetiredMetadata/Game.slave"));
	return game;
}

static const struct GameRecord *substituteGameDraft(const struct GameRecord *game, void *context)
{
	(void)game;
	return context;
}

static struct GameRecord *reloadEditedGame(const struct GameRecord *draft, const char *publisher,
	const char *developer, unsigned char cleared)
{
	FILE *file = tmpfile();
	assert(file);
	struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_WRITE);
	struct GameMetadata *metadata = copyGameMetadata(publisher, developer, cleared);
	assert(metadata);
	struct GameRecord row = *draft;
	row.metadata = metadata;
	assert(writeLibraryLocations(stream, NULL) && writeLibraryRecordsWith(stream, substituteGameDraft, &row));
	free(metadata);
	releaseFileStream(stream);

	gameLibraryClear(&liveGameLibrary);
	rewind(file);
	BOOL skipped = FALSE;
	assert(readLibraryRecordsFile(file, &skipped) == 0 && !skipped);
	assert(fclose(file) == 0);
	assert(liveGameLibrary.first && !liveGameLibrary.first->next);
	return liveGameLibrary.first;
}

static void checkSavedSiblingTitleCollision(void)
{
	assert(mkdir("SavedSibling", 0700) == 0);
	writeSlave("SavedSibling/Original.slave", "Original Header");
	assert(scanTestRoot("SavedSibling", NULL).added == 1);
	struct GameRecord saved = *liveGameLibrary.first;
	strcpy(saved.customTitle, "My Title");
	saved.hidden = 1;
	struct GameRecord *original = reloadEditedGame(&saved, "", "", GAME_CLEAR_YEAR);

	writeSlave("SavedSibling/NewIntro.slave", "Saved Sibling");
	slaveOpens = 0;
	struct RepositoryScanResult result = scanTestRoot("SavedSibling", NULL);
	assert(result.error == 0 && result.save == SAVED_LIST_SAVED && result.added == 1);
	assert(slaveOpens == 1);
	checkTitleAt("SavedSibling/Original.slave", "Saved Sibling", 0);
	checkTitleAt("SavedSibling/NewIntro.slave", "New Intro", 0);
	assert(gameIsActive(original) && original->hidden && !strcmp(original->customTitle, "My Title"));
	assert(original->metadata->cleared == GAME_CLEAR_YEAR);

	slaveOpens = 0;
	result = scanTestRoot("SavedSibling", NULL);
	assert(result.error == 0 && !result.added && slaveOpens == 0);
	checkTitleAt("SavedSibling/Original.slave", "Saved Sibling", 0);
	checkTitleAt("SavedSibling/NewIntro.slave", "New Intro", 0);
	assert(gameIsActive(original) && original->hidden && !strcmp(original->customTitle, "My Title"));
	gameLibraryClear(&liveGameLibrary);
}

static void checkClearedGame(const struct GameRecord *game)
{
	assert(!game->customTitle[0] && !strcmp(game->genre, "Unknown") &&
		!*gamePublisher(game));
	assert(!game->year && !game->players && !game->chipset[0]);
}

static void checkRetiredMetadataAndRescanEdits(void)
{
	assert(mkdir("RetiredMetadata", 0700) == 0);
	writeSlave("RetiredMetadata/Game.slave", "Slave Title");
	writeFixtureFile("RetiredMetadata/RetiredTool", "");
	writeFixtureFile("RetiredMetadata/game-metadata.txt",
		"title=Sidecar Title\ngenre=Platform\nchipset=ECS\nyear=1990\nplayers=2\nby=Sidecar Publisher\nexe=RetiredTool\n");
	retiredMetadataLocks = retiredMetadataOpens = 0;

	struct GameRecord *game = scanRetiredMetadataFixture(1);
	assert(!strcmp(game->title, "Retired Metadata"));
	checkClearedGame(game);
	/* Model a row that was saved before drawer-based naming became the sole rule. */
	strcpy(game->title, "Slave Title");
	struct GameRecord edit = *game;
	strcpy(edit.customTitle, "Custom Title");
	strcpy(edit.genre, "Puzzle");
	edit.year = 1994;
	edit.players = 3;
	strcpy(edit.chipset, "AGA");
	edit.favourite = edit.hidden = edit.recentlyPlayed = 1;
	edit.playCount = 8;
	game = reloadEditedGame(&edit, "Manual Publisher", "Manual Developer", 0);

	assert(scanRetiredMetadataFixture(0) == game);
	assert(!strcmp(game->title, "Slave Title"));
	assert(!strcmp(game->customTitle, "Custom Title") && !strcmp(game->genre, "Puzzle"));
	const struct GameMetadata *metadata = game->metadata;
	assert(!strcmp(metadataPublisher(metadata), "Manual Publisher"));
	assert(!strcmp(metadataDeveloper(metadata), "Manual Developer") && !metadata->cleared);
	assert(game->year == 1994 && game->players == 3 && !strcmp(game->chipset, "AGA"));
	assert(game->favourite && game->hidden && game->recentlyPlayed && game->playCount == 8);

	edit = *game;
	edit.customTitle[0] = edit.genre[0] = edit.chipset[0] = '\0';
	edit.year = edit.players = 0;
	unsigned char cleared = GAME_CLEAR_ALL & ~GAME_CLEAR_DEVELOPER;
	game = reloadEditedGame(&edit, "", "Manual Developer", cleared);
	assert(scanRetiredMetadataFixture(0) == game);
	assert(!strcmp(game->title, "Slave Title"));
	checkClearedGame(game);
	metadata = game->metadata;
	assert(!strcmp(metadataDeveloper(metadata), "Manual Developer") && metadata->cleared == cleared);
	assert(game->favourite && game->hidden && game->recentlyPlayed && game->playCount == 8);

	FILE *snapshot = tmpfile();
	assert(snapshot && writeLibraryRecordsFile(snapshot));
	gameLibraryClear(&liveGameLibrary);
	rewind(snapshot);
	BOOL skipped = FALSE;
	assert(readLibraryRecordsFile(snapshot, &skipped) == 0 && !skipped && fclose(snapshot) == 0);
	game = liveGameLibrary.first;
	checkClearedGame(game);
	metadata = game->metadata;
	assert(!strcmp(metadataDeveloper(metadata), "Manual Developer") && metadata->cleared == cleared);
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
	writeFixtureFile("Repo/Ready/Game.slave", "");
	struct RepositoryDirectory ready = { .path = "Repo/Ready" };
	struct RepositoryDirectory unavailable = { .path = "Repo/Offline", .next = &ready };
	const char *const names[] = { "Ready" };
	struct DrawerProgress progress = { .names = names, .count = 1 };
	const struct RepositoryScanProgress hook = { recordDrawer, &progress };

	struct RepositoryScanResult result = scanTestRepositories(&unavailable, &hook);
	assert(result.error == ERROR_OBJECT_IN_USE && result.save == SAVED_LIST_SAVED);
	assert(progress.seen == progress.count);
	assert(result.added == 1 && liveGameLibrary.first);
	gameLibraryClear(&liveGameLibrary);

	struct RepositoryDirectory following = { .path = "Repo/Ready" };
	ready.next = &following;
	readyLocks = 0;
	scanTestSetAllocFailure(SCAN_TEST_FIB, 0, 2);
	result = scanTestRepositories(&ready, &hook);
	assert(result.error == ERROR_NO_FREE_STORE && result.save == SAVED_LIST_SAVED);
	assert(result.added == 0 && !liveGameLibrary.first && readyLocks == 1);

	assert(mkdir("Repo/Ready/Sub", 0700) == 0);
	writeFixtureFile("Repo/Ready/Sub/Game.slave", "");
	strcpy(following.path, "Repo/Ready/Sub");
	result = scanTestRepositories(&ready, NULL);
	assert(result.error == 0 && result.save == SAVED_LIST_SAVED);
	assert(result.added == 2 && liveGameLibrary.first && liveGameLibrary.first->next);
	assert(!liveGameLibrary.first->next->next);
	result = scanTestRepositories(&ready, NULL);
	assert(result.error == 0 && result.save == SAVED_LIST_SAVED && result.added == 0);
	assert(!strcmp(liveGameLibrary.first->title, "Sub"));
	gameLibraryClear(&liveGameLibrary);
}

static void checkCanonicalChildPaths(void)
{
	assert(mkdir("Canonical", 0700) == 0);
	assert(mkdir("Canonical/GameTitle", 0700) == 0);
	assert(mkdir("Canonical/GameTitle/Deep", 0700) == 0);
	FILE *slave = fopen("Canonical/GameTitle/Deep/Test.slave", "wb");
	assert(slave && fclose(slave) == 0);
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
		assert(scanTestRoot("ScanAlias:", &hook).error == 0);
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

/* Scanned names keep a literal quote and semicolon, and a line break fails the write before it is published. */
static void checkQuotedScanPath(void)
{
	assert(mkdir("Quote\";Semi", 0700) == 0);
	writeFixtureFile("Quote\";Semi/A\";B.slave", "");
	assert(scanTestRoot("Quote\";Semi", NULL).error == 0);
	const struct GameRecord *game = liveGameLibrary.first;
	assert(game && !game->next && !strcmp(game->path, "Quote\";Semi/A\";B.slave"));
	char expected[512], title[2 * GAME_TITLE_CAPACITY], *out = title;
	for (const char *in = game->title; *in; *out++ = *in++)
		if (*in == '"')
			*out++ = '"';
	*out = '\0';
	snprintf(expected, sizeof(expected), LIBRARY_SNAPSHOT_MARKER "\n@\n"
		"\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"%s\";\"Quote\"\";Semi/A\"\";B.slave\";0;0;0;0;0;0;0\n", title);
	FILE *file = tmpfile();
	char actual[512];
	assert(file && writeLibraryRecordsFile(file) && fseek(file, 0, SEEK_SET) == 0);
	size_t length = fread(actual, 1, sizeof(actual) - 1, file);
	actual[length] = '\0';
	assert(!strcmp(actual, expected));
	gameLibraryClear(&liveGameLibrary);
	assert(fseek(file, 0, SEEK_SET) == 0);
	BOOL skipped = FALSE;
	assert(readLibraryRecordsFile(file, &skipped) == 0 && !skipped && fclose(file) == 0);
	assert(liveGameLibrary.first && !strcmp(liveGameLibrary.first->path, "Quote\";Semi/A\";B.slave"));
	gameLibraryClear(&liveGameLibrary);

	/* The scanner refuses a line break in the location itself; one in a child drawer reaches the writer. */
	assert(mkdir("Line\nBreak", 0700) == 0 && mkdir("LineRoot", 0700) == 0 && mkdir("LineRoot/A\nB", 0700) == 0);
	writeFixtureFile("Line\nBreak/Game.slave", "");
	writeFixtureFile("LineRoot/A\nB/Game.slave", "");
	assert(scanTestRoot("Line\nBreak", NULL).error == ERROR_INVALID_COMPONENT_NAME && !liveGameLibrary.first);
	assert(scanTestRoot("LineRoot", NULL).error == 0);
	game = liveGameLibrary.first;
	assert(game && !game->next && !strcmp(game->path, "LineRoot/A\nB/Game.slave"));
	file = tmpfile();
	assert(file && !writeLibraryRecordsFile(file) && fclose(file) == 0);
	gameLibraryClear(&liveGameLibrary);
}

static void checkProgressPreservesDosError(void)
{
	assert(mkdir("Empty", 0700) == 0);
	const char *const names[] = { "Empty" };
	struct DrawerProgress progress = { .names = names, .count = 1 };
	const struct RepositoryScanProgress hook = { recordDrawer, &progress };
	struct RepositoryScanResult result = scanTestRoot("Empty", &hook);
	assert(result.error == 0 && result.added == 0);
	assert(progress.seen == progress.count && IoErr() == ERROR_NO_MORE_ENTRIES);
	assert(!liveGameLibrary.first);
}

static struct GameRecord *syncGame(const char *path, enum GameMembership membership)
{
	struct GameRecord *game = calloc(1, sizeof(*game));
	assert(game);
	assert(copyText(game->path, path, sizeof(game->path)) < (int)sizeof(game->path));
	game->deleted = membership;
	gameLibraryAppend(&liveGameLibrary, game);
	return game;
}

static void checkReconciliation(void)
{
	assert(mkdir("Sync", 0700) == 0 && mkdir("Sync/Games", 0700) == 0);
	assert(mkdir("Sync/Games/Sub", 0700) == 0 && mkdir("Sync/Games2", 0700) == 0);
	writeFixtureFile("Sync/Games/Sub/A.slave", "");
	writeFixtureFile("Sync/Games2/A.slave", "");
	struct GameRecord *removed = syncGame("Sync/Games/Missing.slave", GAME_SCANNED);
	struct GameRecord *overlap = syncGame("Sync/Games/Sub/A.slave", GAME_SCANNED);
	struct GameRecord *sibling = syncGame("Sync/Games2/A.slave", GAME_SCANNED);
	struct GameRecord *manual = syncGame("Sync/Games/Manual.slave", GAME_STANDALONE);
	struct GameRecord *offline = syncGame("DH1:Games/Retained.slave", GAME_SCANNED);
	struct GameRecord *other = syncGame("DH1:Games2/Removed.slave", GAME_SCANNED);
	struct RepositoryDirectory matching = { .path = "Sync/Games/Sub", .resolved = "Sync/Games/Sub" };
	struct RepositoryDirectory similar = { .next = &matching, .path = "Sync/Games2", .resolved = "Sync/Games2" };
	struct RepositoryDirectory unavailable = { .next = &similar, .path = "Repo/Offline", .resolved = "dh1:gaMES" };

	saveResult = SAVED_LIST_SAVE_FAILED;
	struct RepositoryScanResult result = scanTestRepositories(&unavailable, NULL);
	assert(result.error == ERROR_OBJECT_IN_USE && result.save == SAVED_LIST_SAVE_FAILED);
	assert(gameIsActive(removed) && gameIsActive(other) && gameIsActive(offline));
	saveResult = SAVED_LIST_SAVED;

	result = scanTestRepositories(&unavailable, NULL);
	assert(result.error == ERROR_OBJECT_IN_USE && result.save == SAVED_LIST_SAVED && result.added == 0);
	assert(removed->deleted == GAME_SCAN_UNSEEN && other->deleted == GAME_SCAN_UNSEEN);
	assert(!gameIsActive(removed) && !gameIsActive(other) && liveGameLibrary.first == removed);
	assert(gameIsActive(overlap) && gameIsActive(sibling) && gameIsActive(offline) && gameIsStandalone(manual));
	forgetRemovedGames();
	assert(liveGameLibrary.first == overlap && overlap->next == sibling && sibling->next == manual);
	assert(manual->next == offline && !offline->next && liveGameLibrary.last == offline);

	unsigned int before = saves;
	result = scanTestRepositories(&unavailable, NULL);
	assert(result.error == ERROR_OBJECT_IN_USE && result.added == 0 && saves == before);

	result = scanTestRepositories(NULL, NULL);
	assert(result.error == 0 && result.save == SAVED_LIST_SAVED && result.added == 0);
	forgetRemovedGames();
	assert(liveGameLibrary.first == manual && !manual->next && liveGameLibrary.last == manual);
	gameLibraryClear(&liveGameLibrary);
}

static void checkAssignRetargetAndRollback(void)
{
	assert(mkdir("SyncOld", 0700) == 0 && mkdir("SyncNew", 0700) == 0);
	writeFixtureFile("SyncNew/A.slave", "");
	writeFixtureFile("SyncNew/B.slave", "");
	struct GameRecord *old = syncGame("SyncOld/Missing.slave", GAME_SCANNED);
	struct RepositoryDirectory alias = { .path = "ScanAlias:" };
	scanAliasTarget = "SyncOld";
	listingTest.drawer = "SyncOld";
	listingTest.failAt = 1;

	/* A new assign covering the previously saved drawer fails before any
	 * discoveries. The known canonical drawer still protects old entries.
	 */
	struct RepositoryScanResult result = scanTestRepositories(&alias, NULL);
	assert(result.error == ERROR_OBJECT_WRONG_TYPE && result.added == 0);
	assert(gameIsActive(old) && !strcmp(alias.resolved, "SyncOld"));

	scanAliasTarget = "SyncNew";
	listingTest.drawer = "SyncNew";
	listingTest.calls = 0;
	listingTest.failAt = 3;
	unsigned int before = saves;
	result = scanTestRepositories(&alias, NULL);
	assert(result.error == ERROR_OBJECT_WRONG_TYPE && result.added == 0 && saves == before);
	assert(gameIsActive(old) && liveGameLibrary.last == old && !old->next && !strcmp(alias.resolved, "SyncOld"));

	scanAliasTarget = "OfflineAssign";
	listingTest.drawer = NULL;
	assert(scanTestRepositories(&alias, NULL).error == ERROR_OBJECT_NOT_FOUND && gameIsActive(old));

	scanAliasTarget = "SyncNew";
	saveResult = SAVED_LIST_SAVE_FAILED;
	result = scanTestRepositories(&alias, NULL);
	assert(!result.error && result.added == 0 && result.save == SAVED_LIST_SAVE_FAILED);
	assert(liveGameLibrary.first == old && !old->next && liveGameLibrary.last == old && gameIsActive(old));

	/* Retry uses the committed coverage. A successful complete traversal
	 * switches the assign and forgets the old row after the caller reloads.
	 */
	strcpy(alias.resolved, "SyncOld");
	saveResult = SAVED_LIST_SAVED;
	result = scanTestRepositories(&alias, NULL);
	assert(!result.error && result.added == 2 && result.save == SAVED_LIST_SAVED);
	assert(old->deleted == GAME_SCAN_UNSEEN && liveGameLibrary.first == old);
	forgetRemovedGames();
	const struct GameRecord *first = liveGameLibrary.first;
	assert(first && !strcmp(first->path, "SyncNew/A.slave") && gameIsActive(first));
	assert(first->next && first->next == liveGameLibrary.last && gameIsActive(first->next));
	assert(!strcmp(alias.resolved, "SyncNew"));
	gameLibraryClear(&liveGameLibrary);
	scanAliasTarget = "Canonical";
	memset(&listingTest, 0, sizeof(listingTest));
}

static void checkFailedRetargetCoverage(void)
{
	assert(mkdir("RetargetOld", 0700) == 0 && mkdir("RetargetNew", 0700) == 0);
	assert(mkdir("RetargetNew/Keep", 0700) == 0);
	writeFixtureFile("RetargetOld/A.slave", "");
	writeFixtureFile("RetargetNew/A.slave", "");
	writeFixtureFile("RetargetNew/Keep/B.slave", "");

	struct RepositoryDirectory alias = { .path = "ScanAlias:" };
	struct RepositoryDirectory removed = { .next = &alias, .path = "RetargetNew" };
	struct RepositoryDirectory keep = { .next = &removed, .path = "RetargetNew/Keep" };
	scanAliasTarget = "RetargetOld";
	struct RepositoryScanResult result = scanTestRepositories(&keep, NULL);
	assert(!result.error && result.added == 3 && result.save == SAVED_LIST_SAVED);

	const struct GameRecord *old = gameLibraryFindPath(&liveGameLibrary, "RetargetOld/A.slave");
	const struct GameRecord *new = gameLibraryFindPath(&liveGameLibrary, "RetargetNew/A.slave");
	const struct GameRecord *overlap = gameLibraryFindPath(&liveGameLibrary, "RetargetNew/Keep/B.slave");
	assert(old && new && overlap && gameIsActive(old) && gameIsActive(new) && gameIsActive(overlap));

	/* Remove the old independent location for the proposed target. The assign
	 * finds both games there before its traversal fails.
	 */
	keep.next = &alias;
	scanAliasTarget = "RetargetNew";
	listingTest.drawer = "RetargetNew";
	listingTest.failAt = 3;
	result = scanTestRepositories(&keep, NULL);
	assert(result.error == ERROR_OBJECT_WRONG_TYPE && result.added == 0 && result.save == SAVED_LIST_SAVED);
	assert(listingTest.calls == 3 && !strcmp(alias.resolved, "RetargetOld"));
	assert(gameIsActive(old) && new->deleted == GAME_SCAN_UNSEEN && gameIsActive(overlap));
	forgetRemovedGames();
	assert(liveGameLibrary.first == old && old->next == overlap && liveGameLibrary.last == overlap);

	gameLibraryClear(&liveGameLibrary);
	scanAliasTarget = "Canonical";
	memset(&listingTest, 0, sizeof(listingTest));
}

int main(int argc, char **argv)
{
	assert(argc == 1 || (argc == 2 && !strcmp(argv[1], "--scan-scale")));
	checkSmartSpaces();
	checkTraversalOrder();
	checkRelativeChildLocks();
	checkRetiredMetadataAndRescanEdits();
	checkHeaderTitleCollisions();
	checkSavedSiblingTitleCollision();
	checkScanOutcomes();
	checkCanonicalChildPaths();
	checkQuotedScanPath();
	checkProgressPreservesDosError();
	checkReconciliation();
	checkAssignRetargetAndRollback();
	checkFailedRetargetCoverage();
	checkScanScale(argc == 2);
	puts("PASS: repository error recovery, append counts, drawer titles and saved edits");
	return 0;
}
