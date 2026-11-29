#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <proto/dos.h>
#include "repository.h"
#include "libraryCodec.h"
#include "libraryGames.h"

struct RepositoryScanResult scanTestRoot(const char *path, struct NativeSettings *settings,
	const struct RepositoryScanProgress *progress);

static struct {
	uint64_t paths, titles, pathsAfterTitleMatch;
	BOOL matchingTitle;
} comparisons;
static unsigned int failIndexAllocation[2];
static unsigned int mallocCalls;
static struct {
	enum ScanTestAllocation kind;
	unsigned int skip, remaining;
} requiredFailure;

int scanCountedStrncmp(const char *left, const char *right, size_t limit)
{
	int result = (strncmp)(left, right, limit);
	if (limit == GAME_PATH_CAPACITY)
	{
		/* The linear title counter checks the path immediately after a title match. */
		if (comparisons.matchingTitle)
			comparisons.pathsAfterTitleMatch++;
		else
			comparisons.paths++;
	}
	else if (limit == GAME_TITLE_CAPACITY)
		comparisons.titles++;
	comparisons.matchingTitle = limit == GAME_TITLE_CAPACITY && result == 0;
	return result;
}

void *scanTestCalloc(size_t count, size_t size)
{
	if (count == 1 && size == sizeof(struct GameRecord) && scanTestFailAlloc(SCAN_TEST_GAME))
		return NULL;
	return (calloc)(count, size);
}

void *scanTestMalloc(size_t size)
{
	mallocCalls++;
	if (size == 2 * GAME_PATH_CAPACITY + GAME_TITLE_CAPACITY && scanTestFailAlloc(SCAN_TEST_NAMES))
		return NULL;
	return (malloc)(size);
}

unsigned int scanTestMallocCalls(void)
{
	return mallocCalls;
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

void *scanTestIndexCalloc(enum ScanTestIndex index, size_t count, size_t size)
{
	if (failIndexAllocation[index] && --failIndexAllocation[index] == 0)
		return NULL;
	return (calloc)(count, size);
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

static void snapshot(const char *name, unsigned int entries)
{
	char path[64];
	snprintf(path, sizeof(path), "%s-%u.csv", name, entries);
	FILE *file = fopen(path, "wb");
	assert(file);
	assert(writeLibraryRecords(file));
	assert(fclose(file) == 0);
}

static LONG scan(const char *root, struct NativeSettings *settings, const char *label,
	unsigned int entries, enum RepositoryScanSave expectedSave)
{
	memset(&comparisons, 0, sizeof(comparisons));
	struct RepositoryScanResult result = scanTestRoot(root, settings, NULL);
	printf("%s entries=%u path=%" PRIu64 " title=%" PRIu64 " path-after-title=%" PRIu64 "\n",
		label, entries, comparisons.paths, comparisons.titles, comparisons.pathsAfterTitleMatch);
	assert(result.save == expectedSave);
	return result.error;
}

static unsigned int gameCount(void)
{
	unsigned int count = 0;
	for (const struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
		count++;
	return count;
}

static void checkScanCSV(FILE *expected)
{
	FILE *actual = tmpfile();
	assert(actual);
	rewind(expected);
	assert(writeLibraryRecords(actual));
	rewind(actual);
	int byte;
	do
	{
		byte = fgetc(expected);
		assert(byte == fgetc(actual));
	} while (byte != EOF);
	assert(!ferror(expected) && !ferror(actual));
	assert(fclose(actual) == 0);
}

static void checkIndexFallback(const char *root, struct NativeSettings *settings, const char *snapshotLabel,
	unsigned int entries, enum ScanTestIndex index, unsigned int allocation)
{
	char filename[64];
	snprintf(filename, sizeof(filename), "%s-%u.csv", snapshotLabel, entries);
	FILE *expected = fopen(filename, "rb");
	assert(expected);
	failIndexAllocation[index] = allocation;
	const char *label = index == SCAN_TEST_PATH ? "path-fallback" : "title-fallback";
	assert(scan(root, settings, label, entries, REPOSITORY_SAVE_REQUEST) == 0);
	assert(!failIndexAllocation[index]);
	checkScanCSV(expected);
	assert(fclose(expected) == 0);
	gameLibraryClear(&liveGameLibrary);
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
	struct NativeSettings settings = { .scan.drawerTitles = TRUE, .scan.literalSpacing = TRUE };
	assert(scan(root, &settings, "worst-first", entries, REPOSITORY_SAVE_REQUEST) == 0);
	assert(comparisons.paths == 0 && comparisons.titles <= entries);
	assert(settings.scan.lastTitleMode == nativeScanSetup(&settings));
	assert(gameCount() == entries);
	snapshot("worst-first", entries);
	gameLibraryClear(&liveGameLibrary);
	if (entries == 200)
	{
		/* Fail the path buckets and then the second path page during discovery. */
		const unsigned int pathAllocations[] = {1, 3};
		for (size_t i = 0; i < sizeof(pathAllocations) / sizeof(pathAllocations[0]); i++)
		{
			checkIndexFallback(root, &settings, "worst-first", entries, SCAN_TEST_PATH, pathAllocations[i]);
			assert(comparisons.paths > entries && comparisons.titles <= entries);
		}
		/* Fail the second title-entry page after the first fills during discovery. */
		checkIndexFallback(root, &settings, "worst-first", entries, SCAN_TEST_TITLE, 3);
		assert(comparisons.paths == 0 && comparisons.titles > entries);
	}
}

static void buildMixedTree(const char *root, unsigned int entries)
{
	char drawer[80];
	assert(mkdir(root, 0700) == 0);
	snprintf(drawer, sizeof(drawer), "%s/00-Alpha", root);
	assert(mkdir(drawer, 0700) == 0);
	writeEntry(drawer, "A.slave", "");
	writeEntry(drawer, "B.slave", "");
	writeEntry(drawer, "Tool", "");
	writeEntry(drawer, "game-metadata.txt", "title=Shared\ngenre=Action\nchipset=ECS\nyear=1990\nplayers=2\nexe=Tool\n");
	snprintf(drawer, sizeof(drawer), "%s/01-Next", root);
	assert(mkdir(drawer, 0700) == 0);
	writeEntry(drawer, "Run.slave", "");
	writeEntry(drawer, "game-metadata.txt", "title=Shared\n");
	snprintf(drawer, sizeof(drawer), "%s/02-Lower", root);
	assert(mkdir(drawer, 0700) == 0);
	writeEntry(drawer, "Run.slave", "");
	writeEntry(drawer, "game-metadata.txt", "title=shared\nexe=MissingTool\n");
	snprintf(drawer, sizeof(drawer), "%s/00-Alpha/Data", root);
	assert(mkdir(drawer, 0700) == 0);
	writeEntry(drawer, "Skip.slave", "");
	snprintf(drawer, sizeof(drawer), "%s/01-Next/data", root);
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
		if (i % 10 == 5)
			writeEntry(drawer, "game-metadata.txt", "genre=Platform\nchipset=AGA\n");
	}
}

static void loadRescanInput(const char *root, unsigned int entries)
{
	FILE *input = tmpfile();
	assert(input);
	assert(fprintf(input,
		"17;\"Old\";\"Unknown\";\"%s/00-Alpha/A.slave\";1;8;1;1;1;\"Custom\";1994;3;\"OCS\";\n"
		"90;\"Shared\";\"Second\";\"%s/00-Alpha/A.slave\";0;0;0;0;0;\"Duplicate\";0;0;\"AGA\";\n"
		"5;\"Shared\";\"Case\";\"%s/00-Alpha/a.slave\";0;0;0;0;0;\"\";0;0;\"\";\n"
		"2;\"Shared\";\"Missing\";\"%s/Missing.slave\";0;0;0;0;0;\"\";0;0;\"\";\n",
		root, root, root, root) > 0);
	char file[64], row[700];
	snprintf(file, sizeof(file), "mixed-first-%u.csv", entries);
	FILE *initial = fopen(file, "rb");
	assert(initial);
	for (unsigned int i = 0; i < 5; i++)
		assert(fgets(row, sizeof(row), initial));
	for (unsigned int i = 0; i < (entries - 4) * 3 / 4; i++)
	{
		assert(fgets(row, sizeof(row), initial));
		assert(fputs(row, input) >= 0);
	}
	assert(fclose(initial) == 0);
	rewind(input);
	BOOL skipped = FALSE;
	assert(readLibraryRecords(input, &skipped) == 0 && !skipped);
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
	assert(fputs(row, input) >= 0);
	rewind(input);
	BOOL skipped = FALSE;
	assert(readLibraryRecords(input, &skipped) == 0 && !skipped);
	assert(fclose(input) == 0);
}

static void checkRefreshOrder(void)
{
	assert(mkdir("Refresh", 0700) == 0);
	assert(mkdir("Refresh/00", 0700) == 0);
	assert(mkdir("Refresh/00/Old", 0700) == 0);
	writeEntry("Refresh/00/Old", "Before.slave", "");
	assert(mkdir("Refresh/01", 0700) == 0);
	assert(mkdir("Refresh/01/New", 0700) == 0);
	writeEntry("Refresh/01/New", "Existing.slave", "");
	assert(mkdir("Refresh/02", 0700) == 0);
	assert(mkdir("Refresh/02/Old", 0700) == 0);
	writeEntry("Refresh/02/Old", "After.slave", "");
	assert(mkdir("Refresh/03", 0700) == 0);
	assert(mkdir("Refresh/03/New", 0700) == 0);
	writeEntry("Refresh/03/New", "After.slave", "");

	for (int fallback = 0; fallback < 2; fallback++)
	{
		loadSavedRow("17;\"Old\";\"Unknown\";\"Refresh/01/New/Existing.slave\";0;0;0;0;0;\"\";0;0;\"\";\n");
		failIndexAllocation[SCAN_TEST_TITLE] = fallback;
		const char *label = fallback ? "refresh-order-title-fallback" : "refresh-order";
		struct NativeSettings settings = { .scan.drawerTitles = TRUE, .scan.literalSpacing = TRUE };
		assert(settings.scan.lastTitleMode != nativeScanSetup(&settings));
		assert(scan("Refresh", &settings, label, 4, REPOSITORY_SAVE_REQUEST) == 0);
		assert(!failIndexAllocation[SCAN_TEST_TITLE]);
		assert(settings.scan.lastTitleMode == nativeScanSetup(&settings) && gameCount() == 4);
		const struct GameRecord *game = findGame("Refresh", "01/New/Existing.slave");
		assert(game && game->instance == 17 && !strcmp(game->title, "New"));
		game = findGame("Refresh", "00/Old/Before.slave");
		assert(game && game->instance == 1);
		game = findGame("Refresh", "02/Old/After.slave");
		assert(game && game->instance == 1);
		game = findGame("Refresh", "03/New/After.slave");
		assert(game && game->instance == 1);
		if (fallback)
		{
			FILE *expected = fopen("refresh-order-4.csv", "rb");
			assert(expected);
			checkScanCSV(expected);
			assert(fclose(expected) == 0);
		}
		else
			snapshot("refresh-order", 4);
		gameLibraryClear(&liveGameLibrary);
	}
}

static void checkRetitleWithinBucket(void)
{
	/* AQ and QA hash to the same bucket with different full hashes. */
	assert(mkdir("SameBucket", 0700) == 0);
	writeEntry("SameBucket", "A.slave", "");
	writeEntry("SameBucket", "B.slave", "");
	writeEntry("SameBucket", "game-metadata.txt", "title=QA\n");
	loadSavedRow("17;\"AQ\";\"Unknown\";\"SameBucket/A.slave\";0;0;0;0;0;\"\";0;0;\"\";\n");

	struct NativeSettings settings = { 0 };
	assert(scan("SameBucket", &settings, "same-bucket-retitle", 2, REPOSITORY_SAVE_REQUEST) == 0);
	const struct GameRecord *first = liveGameLibrary.first;
	assert(first && !strcmp(first->title, "QA") && first->instance == 17);
	assert(first->next && first->next->instance == 1 && !first->next->next);
	gameLibraryClear(&liveGameLibrary);
}

static void checkMixedScans(unsigned int entries)
{
	char root[32];
	snprintf(root, sizeof(root), "Mixed-%u", entries);
	buildMixedTree(root, entries);
	struct NativeSettings settings = { .scan.drawerTitles = TRUE, .scan.literalSpacing = TRUE };
	assert(scan(root, &settings, "mixed-first", entries, REPOSITORY_SAVE_REQUEST) == 0);
	assert(comparisons.titles <= entries);
	assert(gameCount() == entries + 1); /* One non-slave executable. */
	const struct GameRecord *game = findGame(root, "00-Alpha/Tool");
	assert(game && game->instance == 0 && !strcmp(game->title, "Shared"));
	game = findGame(root, "01-Next/Run.slave");
	assert(game && game->instance == 3);
	assert(!findGame(root, "02-Lower/MissingTool"));
	assert(!findGame(root, "00-Alpha/Data/Skip.slave"));
	assert(!findGame(root, "01-Next/data/Skip.slave"));
	snapshot("mixed-first", entries);
	gameLibraryClear(&liveGameLibrary);

	loadRescanInput(root, entries);
	const struct GameRecord *first = liveGameLibrary.first;
	assert(scan(root, &settings, "mixed-rescan", entries, REPOSITORY_SAVE_REQUEST) == 0);
	assert(comparisons.paths + comparisons.pathsAfterTitleMatch <= entries && comparisons.titles <= entries);
	assert(gameCount() == entries + 4);
	assert(liveGameLibrary.first == first && first == findGame(root, "00-Alpha/A.slave"));
	assert(!strcmp(first->title, "Shared") && !strcmp(first->genre, "Action") && !strcmp(first->chipset, "ECS"));
	assert(first->instance == 17 && first->deleted && first->hidden && first->favourite);
	assert(first->playCount == 8 && first->recentlyPlayed == 1 && first->year == 1994 && first->players == 3);
	assert(!strcmp(first->customTitle, "Custom"));
	assert(first->next->instance == 90 && !strcmp(first->next->genre, "Second"));
	game = findGame(root, "00-Alpha/a.slave");
	assert(game && !strcmp(game->genre, "Case"));
	game = findGame(root, "00-Alpha/B.slave");
	assert(game && game->instance == 4);
	game = findGame(root, "01-Next/Run.slave");
	assert(game && game->instance == 6);
	game = findGame(root, "02-Lower/Run.slave");
	assert(game && game->instance == 0 && !strcmp(game->title, "shared"));
	snapshot("mixed-rescan", entries);
	gameLibraryClear(&liveGameLibrary);
	if (entries == 200)
	{
		/* Fail buckets, then the first and second entry page while seeding saved rows. */
		const unsigned int titleAllocations[] = {1, 2, 3};
		for (size_t i = 0; i < sizeof(titleAllocations) / sizeof(titleAllocations[0]); i++)
		{
			loadRescanInput(root, entries);
			checkIndexFallback(root, &settings, "mixed-rescan", entries, SCAN_TEST_TITLE, titleAllocations[i]);
			/* Reject a different initial byte before a bounded title comparison. */
			assert(comparisons.titles <= 164 && comparisons.pathsAfterTitleMatch == 12);
			assert(comparisons.paths + comparisons.pathsAfterTitleMatch <= entries);
		}
	}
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
	struct NativeSettings settings = { .scan.drawerTitles = TRUE, .scan.literalSpacing = TRUE, .scan.lastTitleMode = 17 };
	assert(scan("Errors", &settings, "first-error", 3, REPOSITORY_SAVE_REQUEST) == ERROR_LINE_TOO_LONG);
	assert(settings.scan.lastTitleMode == 17 && gameCount() == 3);
	snapshot("first-error", 3);
	gameLibraryClear(&liveGameLibrary);

	scanTestSetAllocFailure(SCAN_TEST_GAME, 1, 2);
	assert(scan("Errors", &settings, "allocation-failure", 3, REPOSITORY_SAVE_SKIP) == ERROR_NO_FREE_STORE);
	assert(requiredFailure.remaining == 0 && settings.scan.lastTitleMode == 17 && gameCount() == 1);
	assert(findGame("Errors", "Z/A.slave"));
	snapshot("allocation-failure", 3);
	gameLibraryClear(&liveGameLibrary);
}

static void checkRequiredAllocationRecovery(void)
{
	const char *row = "17;\"Recovery\";\"Unknown\";\"Recovery/A.slave\";0;0;0;0;0;\"\";0;0;\"\";\n";
	const struct NativeSettings initial = { 0 };
	assert(mkdir("Recovery", 0700) == 0);
	writeEntry("Recovery", "A.slave", "");
	writeEntry("Recovery", "B.slave", "");
	writeEntry("Recovery", "C.slave", "");
	writeEntry("Recovery", "game-metadata.txt", "title=Recovery\n");
	loadSavedRow(row);
	struct NativeSettings settings = initial;
	assert(scan("Recovery", &settings, "allocation-reference", 3, REPOSITORY_SAVE_REQUEST) == 0);
	FILE *expected = tmpfile();
	assert(expected && writeLibraryRecords(expected));
	gameLibraryClear(&liveGameLibrary);

	const struct {
		enum ScanTestAllocation kind;
		unsigned int skip;
		const char *label;
	} cases[] = {
		{ SCAN_TEST_FIB, 0, "fib" },
		{ SCAN_TEST_NAMES, 0, "names" },
		{ SCAN_TEST_GAME, 0, "metadata" },
		{ SCAN_TEST_GAME, 1, "game" },
	};
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
	{
		for (unsigned int failures = 1; failures <= 2; failures++)
		{
			BOOL recovered = failures == 1;
			char label[40];
			snprintf(label, sizeof(label), "%s-%s", cases[i].label, recovered ? "recovered" : "exhausted");
			loadSavedRow(row);
			settings = initial;
			scanTestSetAllocFailure(cases[i].kind, cases[i].skip, failures);
			assert(scan("Recovery", &settings, label, 3,
				recovered ? REPOSITORY_SAVE_REQUEST : REPOSITORY_SAVE_SKIP) ==
				(recovered ? 0 : ERROR_NO_FREE_STORE));
			assert(requiredFailure.remaining == 0);
			if (recovered)
			{
				assert(settings.scan.lastTitleMode == nativeScanSetup(&settings));
				/* Both tables have fallen back to linear search. */
				assert(comparisons.paths >= 2 && comparisons.pathsAfterTitleMatch >= 3);
				checkScanCSV(expected);
			}
			else
				assert(settings.scan.lastTitleMode == initial.scan.lastTitleMode && gameCount() == 1);
			gameLibraryClear(&liveGameLibrary);
		}
	}
	assert(fclose(expected) == 0);
}

void checkScanScale(BOOL extended)
{
	const unsigned int sizes[] = {200, 1000, 5000};
	checkScanFailures();
	checkRequiredAllocationRecovery();
	checkRefreshOrder();
	checkRetitleWithinBucket();
	for (size_t i = 0; i < (extended ? sizeof(sizes) / sizeof(sizes[0]) : 1); i++)
	{
		checkWorstCase(sizes[i]);
		checkMixedScans(sizes[i]);
	}
}
