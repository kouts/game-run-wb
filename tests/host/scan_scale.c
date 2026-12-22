#include <assert.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <proto/dos.h>
#include "repository.h"
#include "library_records_file.h"
#include "library_games.h"

struct RepositoryScanResult scanTestRoot(const char *path, const struct RepositoryScanProgress *progress);

static uint64_t comparisons;
uint64_t scanTitleVisits;
static struct {
	enum ScanTestAllocation kind;
	unsigned int skip, remaining;
} requiredFailure;

int scanCountedStrcmp(const char *left, const char *right)
{
	comparisons++;
	return (strcmp)(left, right);
}

void *scanTestCalloc(size_t count, size_t size)
{
	if (count == 1 && size == sizeof(struct GameRecord) && scanTestFailAlloc(SCAN_TEST_GAME))
		return NULL;
	return (calloc)(count, size);
}

void *scanTestMalloc(size_t size)
{
	if (size > 2 * GAME_PATH_CAPACITY + GAME_TITLE_CAPACITY && scanTestFailAlloc(SCAN_TEST_DRAWER))
		return NULL;
	return (malloc)(size);
}

void scanTestSetAllocFailure(enum ScanTestAllocation kind, unsigned int skip, unsigned int failures)
{
	assert(requiredFailure.remaining == 0);
	requiredFailure.kind = kind;
	requiredFailure.skip = skip;
	requiredFailure.remaining = failures;
}

int scanTestFailAlloc(enum ScanTestAllocation kind)
{
	if (requiredFailure.kind != kind || !requiredFailure.remaining)
		return 0;
	if (requiredFailure.skip)
	{
		requiredFailure.skip--;
		return 0;
	}
	requiredFailure.remaining--;
	return 1;
}

static void writeFixtureFile(const char *path, const char *content)
{
	FILE *file = fopen(path, "wb");
	assert(file);
	assert(fputs(content, file) >= 0);
	assert(fclose(file) == 0);
}

static void writeEntry(const char *drawer, const char *name, const char *content)
{
	char path[512];
	assert(snprintf(path, sizeof(path), "%s/%s", drawer, name) < (int)sizeof(path));
	writeFixtureFile(path, content);
}

#define SNAPSHOT_HEADER CSV_FIXTURE_MARKER "\n@\n"

static void snapshot(const char *name, unsigned int entries)
{
	char path[64];
	snprintf(path, sizeof(path), "%s-%u.csv", name, entries);
	FILE *file = fopen(path, "wb");
	assert(file);
	assert(writeLibraryRecordsFile(file));
	assert(fclose(file) == 0);
}

static LONG scan(const char *root, const char *label, unsigned int entries, ULONG expectedAdded)
{
	comparisons = 0;
	struct RepositoryScanResult result = scanTestRoot(root, NULL);
	printf("%s entries=%u comparisons=%" PRIu64 "\n", label, entries, comparisons);
	assert(result.save == SAVED_LIST_SAVED && result.added == expectedAdded);
	return result.error;
}

static unsigned int gameCount(void)
{
	unsigned int count = 0;
	for (const struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
		count++;
	return count;
}

/* Every drawer and game costs a few comparisons, however many games the library has. */
static void checkComparisons(unsigned int entries)
{
	assert(comparisons <= (uint64_t)10 * entries);
}

static void checkWorstCase(unsigned int entries)
{
	char root[32];
	snprintf(root, sizeof(root), "Worst-%u", entries);
	assert(mkdir(root, 0700) == 0);
	for (unsigned int i = 0; i < entries; i++)
	{
		char drawer[64];
		snprintf(drawer, sizeof(drawer), "%s/Game%05u", root, i);
		assert(mkdir(drawer, 0700) == 0);
		writeEntry(drawer, "Game.slave", "");
	}
	assert(scan(root, "worst-first", entries, entries) == 0);
	checkComparisons(entries);
	assert(gameCount() == entries);
	snapshot("worst-first", entries);
	gameLibraryClear(&liveGameLibrary);
}

static void buildMixedTree(const char *root, unsigned int entries)
{
	char drawer[80];
	assert(mkdir(root, 0700) == 0);
	const char *const titles[] = { "Shared", "Shared", "shared" };
	for (size_t i = 0; i < sizeof(titles) / sizeof(titles[0]); i++)
	{
		snprintf(drawer, sizeof(drawer), "%s/0%zu", root, i);
		assert(mkdir(drawer, 0700) == 0);
		snprintf(drawer, sizeof(drawer), "%s/0%zu/%s", root, i, titles[i]);
		assert(mkdir(drawer, 0700) == 0);
	}
	snprintf(drawer, sizeof(drawer), "%s/00/Shared", root);
	writeEntry(drawer, "A.slave", "");
	writeEntry(drawer, "B.slave", "");
	snprintf(drawer, sizeof(drawer), "%s/01/Shared", root);
	writeEntry(drawer, "Run.slave", "");
	snprintf(drawer, sizeof(drawer), "%s/02/shared", root);
	writeEntry(drawer, "Run.slave", "");
	snprintf(drawer, sizeof(drawer), "%s/00/Shared/Data", root);
	assert(mkdir(drawer, 0700) == 0);
	writeEntry(drawer, "Skip.slave", "");
	snprintf(drawer, sizeof(drawer), "%s/01/Shared/data", root);
	assert(mkdir(drawer, 0700) == 0);
	writeEntry(drawer, "Skip.slave", "");

	const char buckets[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
	for (const char *bucket = buckets; *bucket; bucket++)
	{
		snprintf(drawer, sizeof(drawer), "%s/Bucket-%c", root, *bucket);
		assert(mkdir(drawer, 0700) == 0);
	}
	for (unsigned int i = 4; i < entries; i++)
	{
		/* Every twentieth game uses the preceding game's drawer name in a different bucket. */
		unsigned int title = i && i % 20 == 0 ? i - 1 : i;
		snprintf(drawer, sizeof(drawer), "%s/Bucket-%c/%cGame%05u", root, buckets[i % 36],
			buckets[title % 36], title);
		assert(mkdir(drawer, 0700) == 0);
		writeEntry(drawer, "Game.slave", "");
	}
}

static void loadRescanInput(const char *root, unsigned int entries)
{
	FILE *input = tmpfile();
	assert(input);
	assert(fputs(SNAPSHOT_HEADER, input) >= 0);
	assert(fprintf(input,
		"\"Custom\";\"Puzzle\";\"Manual Publisher\";\"\";1994;3;\"OCS\";\"Old\";\"%s/00/Shared/A.slave\";17;1;1;1;8;1;0\n"
		"\"Duplicate\";\"Second\";\"\";\"\";0;0;\"AGA\";\"Shared\";\"%s/00/Shared/A.slave\";90;0;0;0;0;0;0\n"
		"\"\";\"Case\";\"\";\"\";0;0;\"\";\"Shared\";\"%s/00/Shared/a.slave\";5;0;0;0;0;0;0\n"
		"\"\";\"Missing\";\"\";\"\";0;0;\"\";\"Shared\";\"%s/Missing.slave\";2;0;0;0;0;0;0\n",
		root, root, root, root) > 0);
	char file[64], row[700];
	snprintf(file, sizeof(file), "mixed-first-%u.csv", entries);
	FILE *initial = fopen(file, "rb");
	assert(initial);
	/* Skip the header and the four rows already given above. */
	for (unsigned int i = 0; i < 2 + 4; i++)
		assert(fgets(row, sizeof(row), initial));
	for (unsigned int i = 0; i < (entries - 4) * 3 / 4; i++)
	{
		assert(fgets(row, sizeof(row), initial));
		assert(fputs(row, input) >= 0);
	}
	assert(fclose(initial) == 0);
	rewind(input);
	BOOL skipped = FALSE;
	assert(readLibraryRecordsFile(input, &skipped) == 0 && !skipped);
	assert(fclose(input) == 0);
}

static const struct GameRecord *findGame(const char *root, const char *suffix)
{
	char path[GAME_PATH_CAPACITY];
	snprintf(path, sizeof(path), "%s/%s", root, suffix);
	for (const struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
		if (!strcmp(game->path, path))
			return game;
	return NULL;
}

static void loadSavedRow(const char *row)
{
	FILE *input = tmpfile();
	assert(input);
	assert(fputs(SNAPSHOT_HEADER, input) >= 0 && fputs(row, input) >= 0);
	rewind(input);
	BOOL skipped = FALSE;
	assert(readLibraryRecordsFile(input, &skipped) == 0 && !skipped);
	assert(fclose(input) == 0);
}

static void checkSavedTitleInstances(void)
{
	assert(mkdir("SavedTitles", 0700) == 0);
	assert(mkdir("SavedTitles/00", 0700) == 0);
	assert(mkdir("SavedTitles/00/Old", 0700) == 0);
	writeEntry("SavedTitles/00/Old", "Before.slave", "");
	assert(mkdir("SavedTitles/01", 0700) == 0);
	assert(mkdir("SavedTitles/01/New", 0700) == 0);
	writeEntry("SavedTitles/01/New", "Existing.slave", "");
	assert(mkdir("SavedTitles/02", 0700) == 0);
	assert(mkdir("SavedTitles/02/Old", 0700) == 0);
	writeEntry("SavedTitles/02/Old", "After.slave", "");
	assert(mkdir("SavedTitles/03", 0700) == 0);
	assert(mkdir("SavedTitles/03/New", 0700) == 0);
	writeEntry("SavedTitles/03/New", "After.slave", "");
	writeEntry("SavedTitles", "StandaloneTool", "");

	loadSavedRow("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Old\";\"SavedTitles/01/New/Existing.slave\";17;0;0;0;0;0;0\n");
	loadSavedRow("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Standalone Title\";\"SavedTitles/StandaloneTool\";0;0;0;0;0;0;0\n");
	assert(scan("SavedTitles", "saved-title-instances", 5, 3) == 0);
	assert(gameCount() == 5);
	const struct GameRecord *game = findGame("SavedTitles", "01/New/Existing.slave");
	assert(game && game->instance == 17 && !strcmp(game->title, "Old"));
	game = findGame("SavedTitles", "StandaloneTool");
	assert(game && !strcmp(game->title, "Standalone Title"));
	game = findGame("SavedTitles", "00/Old/Before.slave");
	assert(game && game->instance == 1);
	game = findGame("SavedTitles", "02/Old/After.slave");
	assert(game && game->instance == 2);
	game = findGame("SavedTitles", "03/New/After.slave");
	assert(game && game->instance == 0);
	snapshot("saved-title-instances", 5);
	gameLibraryClear(&liveGameLibrary);
}

static void checkTitleHashCollision(void)
{
	/* AQ and QA hash to the same bucket with different full hashes. */
	assert(mkdir("QA", 0700) == 0);
	writeEntry("QA", "A.slave", "");
	writeEntry("QA", "B.slave", "");
	loadSavedRow("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"AQ\";\"QA/A.slave\";17;0;0;0;0;0;0\n");

	assert(scan("QA", "title-hash-collision", 2, 1) == 0);
	const struct GameRecord *first = liveGameLibrary.first;
	assert(first && !strcmp(first->title, "AQ") && first->instance == 17);
	assert(first->next && !strcmp(first->next->title, "QA") && first->next->instance == 0 && !first->next->next);
	gameLibraryClear(&liveGameLibrary);
}

static void checkRediscoveredTitleInstance(void)
{
	char root[32], one[64], away[64], two[64];
	strcpy(root, "Rediscover");
	snprintf(one, sizeof(one), "%s/One", root);
	snprintf(two, sizeof(two), "%s/Two", root);
	snprintf(away, sizeof(away), "%s-One", root);
	assert(mkdir(root, 0700) == 0 && mkdir(one, 0700) == 0 && mkdir(two, 0700) == 0);
	strcat(one, "/Alpha");
	strcat(two, "/Alpha");
	assert(mkdir(one, 0700) == 0 && mkdir(two, 0700) == 0);
	writeEntry(one, "One.slave", "");
	writeEntry(two, "Two.slave", "");
	assert(scan(root, "rediscover-first", 2, 2) == 0);
	assert(findGame(root, "One/Alpha/One.slave")->instance == 0);
	assert(findGame(root, "Two/Alpha/Two.slave")->instance == 1);

	strcpy(one, root);
	strcat(one, "/One");
	assert(rename(one, away) == 0);
	assert(scan(root, "rediscover-removed", 1, 0) == 0);
	forgetRemovedGames();
	assert(gameCount() == 1 && findGame(root, "Two/Alpha/Two.slave")->instance == 1);

	/* The forgotten row leaves instance 0 free, but the count of one match would reuse 1. */
	assert(rename(away, one) == 0);
	assert(scan(root, "rediscover-again", 2, 1) == 0);
	assert(gameCount() == 2);
	const struct GameRecord *again = findGame(root, "One/Alpha/One.slave");
	assert(again && !strcmp(again->title, "Alpha") && again->instance == 2);
	assert(findGame(root, "Two/Alpha/Two.slave")->instance == 1);
	gameLibraryClear(&liveGameLibrary);
}

static int compareInstances(const void *left, const void *right)
{
	int a = *(const int *)left, b = *(const int *)right;
	return (a > b) - (a < b);
}

/* Survivors hold the high half of a clustered title, so each rediscovered count is in use. */
static void checkClusteredRediscovery(void)
{
	enum { GAMES = 1000, SURVIVORS = 500, RETURNED = GAMES - SURVIVORS, MAX_PASSES = 12 };
	char root[32], path[64];
	strcpy(root, "Cluster");
	assert(mkdir(root, 0700) == 0);
	FILE *saved = tmpfile();
	assert(saved && fputs(SNAPSHOT_HEADER, saved) >= 0);
	for (int i = 0; i < GAMES; i++)
	{
		snprintf(path, sizeof(path), "%s/%03d", root, i);
		assert(mkdir(path, 0700) == 0);
		strcat(path, "/Alpha");
		assert(mkdir(path, 0700) == 0);
		writeEntry(path, "Run.slave", "");
		if (i >= RETURNED)
			assert(fprintf(saved, "\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Alpha\";\"%s/Run.slave\";%d;0;0;0;0;0;0\n",
				path, i) > 0);
	}
	rewind(saved);
	BOOL skipped = FALSE;
	assert(readLibraryRecordsFile(saved, &skipped) == 0 && !skipped && fclose(saved) == 0);

	scanTitleVisits = 0;
	assert(scan(root, "cluster", GAMES, RETURNED) == 0);
	assert(gameCount() == GAMES);
	printf("cluster title visits=%" PRIu64 "\n", scanTitleVisits);
	/* Each return counts, probes its count and halves at most ten times over at most every row. */
	assert(scanTitleVisits <= (uint64_t)RETURNED * MAX_PASSES * GAMES);

	int instances[GAMES], count = 0;
	for (const struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
	{
		int drawer = atoi(game->path + strlen(root) + 1);
		assert(drawer < RETURNED || game->instance == drawer);
		instances[count++] = game->instance;
	}
	qsort(instances, GAMES, sizeof(*instances), compareInstances);
	for (int i = 1; i < GAMES; i++)
		assert(instances[i - 1] != instances[i]);
	gameLibraryClear(&liveGameLibrary);
}

/* Survivors at the signed limits keep their instances, and new rows take distinct nonnegative ones. */
static void checkTitleInstanceLimits(void)
{
	static const struct {
		int saved[6], savedCount, added[2], addedCount;
	} cases[] = {
		/* The occupied count is followed by a free instance at most twice the count. */
		{ { INT_MIN, 3, INT_MAX - 1 }, 3, { 4 }, 1 },
		{ { INT_MIN, 3, INT_MAX }, 3, { 4 }, 1 },
		/* Duplicate and negative survivors: the first count is free, the second is not. */
		{ { INT_MIN, 0, 0, 2, 7, INT_MAX }, 6, { 6, 8 }, 2 }
	};
	for (size_t c = 0; c < sizeof(cases) / sizeof(cases[0]); c++)
	{
		int total = cases[c].savedCount + cases[c].addedCount;
		char root[32], path[64], row[160];
		snprintf(root, sizeof(root), "Limits-%u", (unsigned int)c);
		assert(mkdir(root, 0700) == 0);
		for (int i = 0; i < total; i++)
		{
			snprintf(path, sizeof(path), "%s/%d", root, i);
			assert(mkdir(path, 0700) == 0);
			strcat(path, "/Edge");
			assert(mkdir(path, 0700) == 0);
			writeEntry(path, "Run.slave", "");
			if (i < cases[c].savedCount)
			{
				snprintf(row, sizeof(row), "\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Edge\";\"%s/Run.slave\";%d;0;0;0;0;0;0\n",
					path, cases[c].saved[i]);
				loadSavedRow(row);
			}
		}
		assert(scan(root, "title-limits", total, cases[c].addedCount) == 0);
		for (int i = 0; i < total; i++)
		{
			snprintf(path, sizeof(path), "%d/Edge/Run.slave", i);
			const struct GameRecord *game = findGame(root, path);
			int added = i - cases[c].savedCount;
			assert(game->instance == (added < 0 ? cases[c].saved[i] : cases[c].added[added]));
			for (const struct GameRecord *other = liveGameLibrary.first; added >= 0 && other; other = other->next)
				assert(other == game || other->instance != game->instance);
		}
		gameLibraryClear(&liveGameLibrary);
	}
}

static void checkMixedScans(unsigned int entries)
{
	char root[32];
	snprintf(root, sizeof(root), "Mixed-%u", entries);
	buildMixedTree(root, entries);
	assert(scan(root, "mixed-first", entries, entries) == 0);
	checkComparisons(entries);
	assert(gameCount() == entries);
	const struct GameRecord *game = findGame(root, "00/Shared/A.slave");
	assert(game && game == liveGameLibrary.first && game->instance == 0 && !strcmp(game->title, "A"));
	assert(!strcmp(game->genre, "Unknown") && !*gamePublisher(game) &&
		!game->year && !game->players);
	game = findGame(root, "00/Shared/B.slave");
	assert(game && game->instance == 0 && !strcmp(game->title, "B"));
	game = findGame(root, "01/Shared/Run.slave");
	assert(game && game->instance == 0 && !strcmp(game->title, "Shared"));
	game = findGame(root, "02/shared/Run.slave");
	assert(game && game->instance == 0 && !strcmp(game->title, "shared"));
	assert(!findGame(root, "00/Shared/Data/Skip.slave"));
	assert(!findGame(root, "01/Shared/data/Skip.slave"));
	snapshot("mixed-first", entries);
	gameLibraryClear(&liveGameLibrary);

	loadRescanInput(root, entries);
	const struct GameRecord *first = liveGameLibrary.first;
	ULONG added = entries - 1 - (entries - 4) * 3 / 4;
	assert(scan(root, "mixed-rescan", entries, added) == 0);
	checkComparisons(entries);
	assert(gameCount() == entries + 3);
	assert(liveGameLibrary.first == first && first == findGame(root, "00/Shared/A.slave"));
	assert(!strcmp(first->title, "Old") && !strcmp(first->genre, "Puzzle") && !strcmp(first->chipset, "OCS"));
	assert(!strcmp(gamePublisher(first), "Manual Publisher"));
	assert(first->instance == 17 && first->deleted && first->hidden && first->favourite);
	assert(first->playCount == 8 && first->recentlyPlayed == 1 && first->year == 1994 && first->players == 3);
	assert(!strcmp(first->customTitle, "Custom"));
	assert(first->next->instance == 90 && !strcmp(first->next->genre, "Second"));
	game = findGame(root, "00/Shared/a.slave");
	assert(game && !strcmp(game->genre, "Case"));
	game = findGame(root, "00/Shared/B.slave");
	assert(game && game->instance == 3);
	game = findGame(root, "01/Shared/Run.slave");
	assert(game && game->instance == 4);
	game = findGame(root, "02/shared/Run.slave");
	assert(game && game->instance == 0 && !strcmp(game->title, "shared"));
	snapshot("mixed-rescan", entries);
	gameLibraryClear(&liveGameLibrary);
}

static void checkScanFailures(void)
{
	assert(mkdir("Errors", 0700) == 0);
	assert(mkdir("Errors/Offline", 0700) == 0);
	assert(mkdir("Errors/Z", 0700) == 0);
	writeEntry("Errors/Z", "A.slave", "");
	writeEntry("Errors/Z", "B.slave", "");
	writeEntry("Errors/Z", "C.slave", "");
	char drawer[GAME_PATH_CAPACITY] = "Errors";
	const char *segment = "/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA";
	for (int i = 0; i < 3; i++)
	{
		strcat(drawer, segment);
		assert(mkdir(drawer, 0700) == 0);
	}
	writeEntry(drawer, "LongNameForAmigaDOS.slave", "");
	assert(scan("Errors", "first-error", 3, 3) == ERROR_LINE_TOO_LONG);
	assert(gameCount() == 3);
	snapshot("first-error", 3);
	gameLibraryClear(&liveGameLibrary);

	scanTestSetAllocFailure(SCAN_TEST_GAME, 1, 1);
	assert(scan("Errors", "allocation-failure", 3, 1) == ERROR_NO_FREE_STORE);
	assert(requiredFailure.remaining == 0 && gameCount() == 1);
	assert(findGame("Errors", "Z/A.slave"));
	snapshot("allocation-failure", 3);
	gameLibraryClear(&liveGameLibrary);
}

static void checkFailedAllocations(void)
{
	assert(mkdir("Exhausted", 0700) == 0);
	writeEntry("Exhausted", "A.slave", "");
	writeEntry("Exhausted", "B.slave", "");
	writeEntry("Exhausted", "C.slave", "");
	const struct {
		enum ScanTestAllocation kind;
		unsigned int added;
		const char *label;
	} cases[] = {
		{ SCAN_TEST_DRAWER, 0, "drawer" }, { SCAN_TEST_GAME, 0, "first-game" }, { SCAN_TEST_GAME, 1, "second-game" },
	};
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		loadSavedRow("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Saved\";\"Exhausted/A.slave\";17;0;0;0;0;0;0\n");
		scanTestSetAllocFailure(cases[i].kind, cases[i].added, 1);
		assert(scan("Exhausted", cases[i].label, 3, cases[i].added) == ERROR_NO_FREE_STORE);
		assert(requiredFailure.remaining == 0 && gameCount() == 1 + cases[i].added);
		gameLibraryClear(&liveGameLibrary);
	}
}

void checkScanScale(BOOL extended)
{
	const unsigned int sizes[] = {200, 1000, 5000};
	checkScanFailures();
	checkFailedAllocations();
	checkSavedTitleInstances();
	checkTitleHashCollision();
	checkRediscoveredTitleInstance();
	checkClusteredRediscovery();
	checkTitleInstanceLimits();
	for (size_t i = 0; i < (extended ? sizeof(sizes) / sizeof(sizes[0]) : 1); i++)
	{
		checkWorstCase(sizes[i]);
		checkMixedScans(sizes[i]);
	}
}
