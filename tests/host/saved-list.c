#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exec/types.h>
#include "libraryCodec.h"
#include "library-records-file.h"
#include "libraryGames.h"
#include "textUtilities.h"

#ifdef NDEBUG
#error "The saved-list test requires assertions"
#endif

static void checkRecordParsing(void)
{
	FILE *file = tmpfile();
	assert(file);
	assert(fputs(LIBRARY_SNAPSHOT_MARKER "\n@\n"
	             "\"\";\"\";\"\";\"\";0;0;\"\";\"Title; with \"\"quotes\"\"\";\"Games:A Game/A.slave\";0;0;1;0;4;1;0\r\n"
	             "truncated;record\n\n", file) != EOF);
	/* An oversized line is skipped whole. */
	for (int i = 0; i < 2000; i++)
		assert(fputc('x', file) != EOF);
	assert(fputs("\n\"\";\"Strategy\";\"\";\"\";0;0;\"\";\"Minimal Title\";\"Games:B/B.slave\";2;0;0;1;3;0;0", file) != EOF);
	rewind(file);
	BOOL skippedRows = FALSE;
	assert(readLibraryRecordsFile(file, &skippedRows) == 0);
	assert(skippedRows);
	assert(fclose(file) == 0);

	const struct GameRecord *first = liveGameLibrary.first;
	assert(first && !strcmp(first->title, "Title; with \"quotes\""));
	assert(!strcmp(first->genre, "Unknown") && !strcmp(first->path, "Games:A Game/A.slave"));
	assert(!*gamePublisher(first));
	assert(first->favourite == 1 && first->playCount == 4 && first->recentlyPlayed == 1);

	const struct GameRecord *minimal = first->next;
	assert(minimal && !minimal->next && minimal->instance == 2 && minimal->hidden == 1);
	assert(!strcmp(minimal->title, "Minimal Title") && !strcmp(minimal->genre, "Strategy"));
	assert(!strcmp(minimal->path, "Games:B/B.slave") && minimal->playCount == 3);
	assert(!minimal->customTitle[0] && !minimal->chipset[0] && !minimal->year && !minimal->players);
	gameLibraryClear(&liveGameLibrary);
}

static void checkRoundTrip(void)
{
	struct GameRecord expected = {
		.instance = INT_MIN,
		.favourite = INT_MIN,
		.playCount = INT_MIN,
		.recentlyPlayed = INT_MIN,
		.hidden = INT_MIN,
		.deleted = INT_MIN,
		.year = INT_MIN,
		.players = INT_MIN,
	};
	memset(expected.title, 'T', sizeof(expected.title) - 1);
	memset(expected.customTitle, 'U', sizeof(expected.customTitle) - 1);
	memset(expected.genre, 'G', sizeof(expected.genre) - 1);
	memset(expected.path, 'P', sizeof(expected.path) - 1);
	memset(expected.chipset, 'C', sizeof(expected.chipset) - 1);
	expected.path[12] = ' ';

	struct GameRecord *node = malloc(sizeof(*node));
	assert(node);
	*node = expected;
	gameLibraryAppend(&liveGameLibrary, node);
	FILE *file = tmpfile();
	assert(file);
	assert(writeLibraryRecordsFile(file));
	long header = sizeof(LIBRARY_SNAPSHOT_MARKER "\n@\n") - 1;
	assert(ftell(file) == header + 674);
	char publisher[GAME_PUBLISHER_CAPACITY] = {0};
	memset(publisher, 'P', sizeof(publisher) - 1);
	memcpy(publisher, "Studio; \"Group\"", sizeof("Studio; \"Group\"") - 1);
	struct GameMetadata *details = copyGameMetadata(publisher, "", 0);
	assert(details);
	node->metadata = details;
	assert(writeLibraryRowsFile(file));
	assert(ftell(file) == header + 674 + 803);
	char developer[GAME_DEVELOPER_CAPACITY] = {0};
	memset(developer, 'D', sizeof(developer) - 1);
	memcpy(developer, "Team; \"Collective\"", sizeof("Team; \"Collective\"") - 1);
	details = copyGameMetadata(publisher, developer, GAME_CLEAR_ALL);
	assert(details);
	replaceGameMetadata(node, details);
	assert(writeLibraryRowsFile(file));
	assert(ftell(file) == header + 674 + 803 + 934);
	/* The maximum row also fits when read with a CRLF terminator. */
	assert(fseek(file, -1, SEEK_END) == 0 && fputs("\r\n", file) >= 0);
	gameLibraryClear(&liveGameLibrary);
	rewind(file);
	BOOL skippedRows = FALSE;
	assert(readLibraryRecordsFile(file, &skippedRows) == 0);
	assert(!skippedRows);
	assert(fclose(file) == 0);

	const struct GameRecord *actual = liveGameLibrary.first;
	assert(actual && actual->next && actual->next->next == liveGameLibrary.last);
	assert(!*gamePublisher(actual));
	const struct GameMetadata *publisherOnly = actual->next->metadata;
	assert(publisherOnly && !strcmp(metadataPublisher(publisherOnly), publisher));
	assert(!*metadataDeveloper(publisherOnly) && !publisherOnly->cleared);
	const struct GameMetadata *both = liveGameLibrary.last->metadata;
	assert(!strcmp(metadataPublisher(both), publisher) && !strcmp(metadataDeveloper(both), developer));
	assert(both->cleared == GAME_CLEAR_ALL);
	assert(!strcmp(actual->title, expected.title));
	assert(!strcmp(actual->customTitle, expected.customTitle));
	assert(!strcmp(actual->genre, expected.genre));
	assert(!strcmp(actual->path, expected.path));
	assert(!strcmp(actual->chipset, expected.chipset));
	assert(actual->instance == expected.instance && actual->favourite == expected.favourite);
	assert(actual->playCount == expected.playCount && actual->recentlyPlayed == expected.recentlyPlayed);
	assert(actual->hidden == expected.hidden && actual->deleted == expected.deleted);
	assert(actual->year == expected.year && actual->players == expected.players);
	gameLibraryClear(&liveGameLibrary);
}

static void checkEditorValidation(void)
{
	int number = -1;
	assert(parseGameNumber("", &number) && number == 0);
	assert(parseGameNumber("0", &number) && number == 0);
	assert(parseGameNumber("002", &number) && number == 2);
	assert(parseGameNumber("2147483647", &number) && number == INT_MAX);
	assert(!parseGameNumber("2147483648", &number) && number == INT_MAX);
	assert(!parseGameNumber("-1", &number));
	assert(!parseGameNumber("+1", &number));
	assert(!parseGameNumber(" 1", &number));
	assert(!parseGameNumber("1x", &number));
	assert(csvFieldIsSafe("Studio; \"Group\""));
	assert(!csvFieldIsSafe("first\nsecond"));
	assert(!csvFieldIsSafe("first\rsecond"));
	assert(csvFieldIsSafe("first\";second"));
}

static void checkSavedMembership(void)
{
	static const int memberships[] = { GAME_SCANNED, GAME_SCAN_UNSEEN, GAME_STANDALONE };
	FILE *file = tmpfile();
	assert(file);
	for (size_t i = 0; i < sizeof(memberships) / sizeof(*memberships); i++)
	{
		struct GameRecord *game = calloc(1, sizeof(*game));
		assert(game);
		game->deleted = memberships[i];
		gameLibraryAppend(&liveGameLibrary, game);
	}
	assert(writeLibraryRecordsFile(file));
	assert(liveGameLibrary.first->next->deleted == GAME_SCAN_UNSEEN);
	rewind(file);
	char actual[64];
	assert(fgets(actual, sizeof(actual), file) && !strcmp(actual, LIBRARY_SNAPSHOT_MARKER "\n"));
	assert(fgets(actual, sizeof(actual), file) && !strcmp(actual, "@\n"));
	assert(fgets(actual, sizeof(actual), file) && !strcmp(actual, "\"\";\"\";\"\";\"\";0;0;\"\";\"\";\"\";0;0;0;0;0;0;0\n"));
	assert(fgets(actual, sizeof(actual), file) && !strcmp(actual, "\"\";\"\";\"\";\"\";0;0;\"\";\"\";\"\";0;-1;0;0;0;0;0\n"));
	assert(fgetc(file) == EOF && fclose(file) == 0);
	gameLibraryClear(&liveGameLibrary);
}

/* Write one row with the given credits and mask columns around fixed valid fields. */
static void invalidRow(FILE *file, const char *publisher, const char *developer, const char *mask)
{
	assert(fprintf(file, "\"\";\"Unknown\";%s;%s;0;0;\"\";\"Title\";\"Games:A.slave\";0;0;0;0;0;0;%s\n",
		publisher, developer, mask) > 0);
}

/* Each malformed row is skipped and reported. Only the valid row loads. */
static void checkInvalidMetadata(void)
{
	FILE *file = tmpfile();
	assert(file && fputs(LIBRARY_SNAPSHOT_MARKER "\n@\n", file) >= 0);
	char tooLong[GAME_PUBLISHER_CAPACITY + 3] = "\"";
	memset(tooLong + 1, 'P', GAME_PUBLISHER_CAPACITY);
	strcpy(tooLong + 1 + GAME_PUBLISHER_CAPACITY, "\"");
	invalidRow(file, tooLong, "\"\"", "0");
	invalidRow(file, "\"Studio\"", "\"Dev\"", "0;\"Extra\"");
	invalidRow(file, "\"Studio\"", "\"Dev\"", "0;");
	invalidRow(file, "\"Unclosed", "\"\"", "0");
	invalidRow(file, "Unquoted", "\"\"", "0");
	invalidRow(file, "\"Publisher\"", "unquoted", "0");
	invalidRow(file, "\"Publisher\"x", "\"\"", "0");
	invalidRow(file, "\"Pub\"lisher\"", "\"\"", "0");
	invalidRow(file, "\"Pub\rlisher\"", "\"\"", "0");
	invalidRow(file, "\"\"", "\"Developer\"", "128");
	invalidRow(file, "\"\"", "\"Developer\"", "-1");
	invalidRow(file, "\"\"", "\"Developer\"", "\"8\"");
	invalidRow(file, "\"\"", "\"Developer\"", "");
	invalidRow(file, "\"\"", "\"Developer\"", "8x");
	assert(fputs("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Title\";\"Games:A.slave\";0;0;0;0;0;0\n", file) >= 0);
	assert(fputs("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Title\";\"Games:A.slave\";x;0;0;0;0;0;0\n", file) >= 0);
	assert(fputs("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Title\";\"Games:A.slave\";0;0;0;0;2147483648;0;0\n", file) >= 0);
	assert(fputs("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Title\";\"Games:A.slave\";-;0;0;0;0;0;0\n", file) >= 0);
	assert(fputs("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Title\";", file) >= 0 && fputc(0, file) == 0 &&
		fputs("\"Games:A.slave\";0;0;0;0;0;0;0\n", file) >= 0);
	/* A NUL after a valid clear mask must not hide trailing bytes or lose the next row. */
	assert(fprintf(file, "\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Bad\";\"Games:B.slave\";0;0;0;0;0;0;0%cx\n", 0) > 0);
	invalidRow(file, "\"\"", "\"\"", "0");
	rewind(file);
	BOOL skipped = FALSE;
	assert(readLibraryRecordsFile(file, &skipped) == 0 && skipped && fclose(file) == 0);
	const struct GameRecord *game = liveGameLibrary.first;
	assert(game && !game->next && !*gamePublisher(game) && !strcmp(game->title, "Title"));
	gameLibraryClear(&liveGameLibrary);
}

/*
 * Every text field full of quotes doubles to the longest row, which still reads with CRLF.
 * The most negative numbers and the full clear mask take their widest form.
 */
static void checkMaximumEscapedRow(void)
{
	struct GameRecord *node = calloc(1, sizeof(*node));
	assert(node);
	memset(node->title, '"', sizeof(node->title) - 1);
	memset(node->customTitle, '"', sizeof(node->customTitle) - 1);
	memset(node->genre, '"', sizeof(node->genre) - 1);
	memset(node->path, '"', sizeof(node->path) - 1);
	memset(node->chipset, '"', sizeof(node->chipset) - 1);
	node->instance = node->favourite = node->playCount = node->recentlyPlayed = INT_MIN;
	node->hidden = node->deleted = node->year = node->players = INT_MIN;
	char credit[GAME_PUBLISHER_CAPACITY] = {0};
	memset(credit, '"', sizeof(credit) - 1);
	node->metadata = copyGameMetadata(credit, credit, GAME_CLEAR_ALL);
	assert(node->metadata);
	gameLibraryAppend(&liveGameLibrary, node);
	FILE *file = tmpfile();
	assert(file && writeLibraryRecordsFile(file));
	long header = sizeof(LIBRARY_SNAPSHOT_MARKER "\n@\n") - 1;
	long text = 2 * (2 * GAME_TITLE_CAPACITY + GAME_GENRE_CAPACITY + GAME_PATH_CAPACITY + GAME_CHIPSET_CAPACITY +
		GAME_PUBLISHER_CAPACITY + GAME_DEVELOPER_CAPACITY);
	assert(ftell(file) == header + text + 8 * 11 + 3 + 15 + 1);
	assert(fseek(file, -1, SEEK_END) == 0 && fputs("\r\n", file) >= 0);
	gameLibraryClear(&liveGameLibrary);
	rewind(file);
	BOOL skipped = FALSE;
	assert(readLibraryRecordsFile(file, &skipped) == 0 && !skipped);
	const struct GameRecord *game = liveGameLibrary.first;
	assert(game && !game->next && strlen(game->path) == GAME_PATH_CAPACITY - 1 && strspn(game->path, "\"") == GAME_PATH_CAPACITY - 1);
	assert(!strcmp(metadataDeveloper(game->metadata), credit) && game->metadata->cleared == GAME_CLEAR_ALL);
	assert(game->deleted == INT_MIN && game->recentlyPlayed == INT_MIN && strlen(game->chipset) == GAME_CHIPSET_CAPACITY - 1);
	gameLibraryClear(&liveGameLibrary);

	/*
	 * Two leading zeros in the clear mask make a valid 1,740-byte row that fills the line buffer.
	 * It loads at the end of the file. Followed by its LF it is too long, and the next row loads.
	 * One more zero overflows the buffer at the end of the file.
	 */
	char row[2048];
	assert(fseek(file, header, SEEK_SET) == 0);
	size_t rowLength = fread(row, 1, sizeof(row), file);
	assert(fclose(file) == 0 && rowLength == (size_t)(text + 8 * 11 + 3 + 15 + 2));
	assert(!memcmp(row + rowLength - 5, "127\r\n", 5));
	rowLength -= 5;
	static const struct { const char *mask, *next; int games; BOOL skipped; } ends[] = {
		{ "00127", "", 1, FALSE },
		{ "00127", "\n\"\";\"\";\"\";\"\";0;0;\"\";\"Next\";\"Games:N.slave\";0;0;0;0;0;0;0\n", 1, TRUE },
		{ "000127", "", 0, TRUE },
	};
	for (size_t i = 0; i < sizeof(ends) / sizeof(*ends); i++)
	{
		file = tmpfile();
		assert(file && fputs(LIBRARY_SNAPSHOT_MARKER "\n@\n", file) >= 0);
		assert(fwrite(row, 1, rowLength, file) == rowLength);
		assert(fputs(ends[i].mask, file) >= 0 && fputs(ends[i].next, file) >= 0);
		rewind(file);
		skipped = FALSE;
		assert(readLibraryRecordsFile(file, &skipped) == 0 && skipped == ends[i].skipped && fclose(file) == 0);
		game = liveGameLibrary.first;
		assert(ends[i].games ? game && !game->next : !game);
		if (game && i == 0)
			assert(game->metadata->cleared == GAME_CLEAR_ALL && strlen(game->path) == GAME_PATH_CAPACITY - 1);
		else if (game)
			assert(!strcmp(game->title, "Next"));
		gameLibraryClear(&liveGameLibrary);
	}

	/* One more quote in a field is over its capacity, even though the row still fits. */
	file = tmpfile();
	assert(file && fputs(LIBRARY_SNAPSHOT_MARKER "\n@\n\"\";\"", file) >= 0);
	for (int i = 0; i < GAME_GENRE_CAPACITY; i++)
		assert(fputs("\"\"", file) >= 0);
	assert(fputs("\";\"\";\"\";0;0;\"\";\"T\";\"Games:T.slave\";0;0;0;0;0;0;0\n", file) >= 0);
	rewind(file);
	skipped = FALSE;
	assert(readLibraryRecordsFile(file, &skipped) == 0 && skipped && !liveGameLibrary.first && fclose(file) == 0);
}

/* A line break in any value, also a discovered path or a location, fails the write. */
static void checkLineBreakRefused(void)
{
	static const char *const breaks[] = { "\n", "\r" };
	for (size_t i = 0; i < sizeof(breaks) / sizeof(*breaks); i++)
	{
		struct GameRecord *game = calloc(1, sizeof(*game));
		assert(game);
		snprintf(game->path, sizeof(game->path), "Games:A%sB.slave", breaks[i]);
		gameLibraryAppend(&liveGameLibrary, game);
		FILE *file = tmpfile();
		assert(file && !writeLibraryRecordsFile(file) && fclose(file) == 0);
		game->path[7] = '"';
		game->metadata = copyGameMetadata("", breaks[i], 0);
		assert(game->metadata);
		file = tmpfile();
		assert(file && !writeLibraryRecordsFile(file) && fclose(file) == 0);
		gameLibraryClear(&liveGameLibrary);

		struct RepositoryDirectory location = { .path = "Work:" };
		strcpy(location.resolved, breaks[i]);
		file = tmpfile();
		struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_WRITE);
		assert(file && !writeLibraryLocations(stream, &location));
		releaseFileStream(stream);
		assert(fclose(file) == 0);
	}
}

/* Only the exact marker and a closed location section open a snapshot. */
static void checkSnapshotMarker(void)
{
	static const char *const rejected[] = {
		"", "\n", "@\n", "@locations\n@\n", "GameRunWB library\n@\n", "GameRunWB library 2\n@\n",
		LIBRARY_SNAPSHOT_MARKER "\r\n@\n", LIBRARY_SNAPSHOT_MARKER " \n@\n", "gamerunwb library 1\n@\n",
		LIBRARY_SNAPSHOT_MARKER "\n", LIBRARY_SNAPSHOT_MARKER "\n@\r\n", LIBRARY_SNAPSHOT_MARKER "\nPWork:\n@\n",
		LIBRARY_SNAPSHOT_MARKER "\nP\nD\n@\n", GAME_DATA_BACKUP_MARKER "\n@\n",
		"\"\";\"\";\"\";\"\";0;0;\"\";\"T\";\"Games:T.slave\";0;0;0;0;0;0;0\n"
	};
	for (size_t i = 0; i < sizeof(rejected) / sizeof(*rejected); i++)
	{
		FILE *file = tmpfile();
		assert(file && fputs(rejected[i], file) >= 0);
		rewind(file);
		BOOL skipped = FALSE;
		assert(readLibraryRecordsFile(file, &skipped) == EIO && !liveGameLibrary.first && fclose(file) == 0);
	}
	/* A location keeps semicolons and quotes literally. A snapshot needs no rows. */
	FILE *file = tmpfile();
	assert(file && fputs(LIBRARY_SNAPSHOT_MARKER "\nPWork:Games; \"x\"\nD\n@\n", file) >= 0);
	rewind(file);
	BOOL skipped = FALSE;
	assert(readLibraryRecordsFile(file, &skipped) == 0 && !skipped && !liveGameLibrary.first && fclose(file) == 0);
}

static void checkLibraryOwnership(void)
{
	struct GameLibrary library = {0}, other = {0};
	struct GameRecord *first = calloc(1, sizeof(*first));
	struct GameRecord *duplicate = calloc(1, sizeof(*duplicate));
	struct GameRecord *independent = calloc(1, sizeof(*independent));
	assert(first && duplicate && independent);
	strcpy(first->path, "Games:Same");
	first->deleted = -1;
	*duplicate = *first;
	strcpy(independent->path, first->path);

	gameLibraryAppend(&library, first);
	const char *borrowedPath = first->path;
	gameLibraryAppend(&other, independent);
	gameLibraryAppend(&library, duplicate);
	assert(library.first == first && library.last == duplicate && first->next == duplicate);
	assert(!duplicate->next && gameLibraryFindPath(&library, borrowedPath) == first);
	assert(gameLibraryFindPath(&other, borrowedPath) == independent);
	struct GameMetadata *later = copyGameMetadata("Second studio", "", 0);
	struct GameMetadata *earlier = copyGameMetadata("First studio", "", 0);
	struct GameMetadata *otherPublisher = copyGameMetadata("Independent studio", "", 0);
	assert(later && earlier && otherPublisher);
	duplicate->metadata = later;
	independent->metadata = otherPublisher;
	replaceGameMetadata(first, earlier);
	assert(first->metadata == earlier && duplicate->metadata == later);
	replaceGameMetadata(duplicate, NULL);
	assert(first->metadata == earlier && !*gamePublisher(duplicate));
	later = copyGameMetadata("Replacement studio", "", 0);
	assert(later);
	duplicate->metadata = later;
	assert(first->metadata == earlier && duplicate->metadata == later);
	assert(!strcmp(gamePublisher(independent), "Independent studio"));
	gameLibraryClear(&other);
	assert(!other.first && !other.last && gameLibraryFindPath(&library, borrowedPath) == first);

	gameLibraryClear(&library);
	assert(!library.first && !library.last && !gameLibraryFindPath(&library, "Games:Same"));
	first = calloc(1, sizeof(*first));
	assert(first);
	gameLibraryAppend(&library, first);
	assert(library.first == first && library.last == first && !first->next);
	gameLibraryClear(&library);
}

/* Ranks survive a save and restart as plain integers. A gap left by removal closes at the next launch. */
static void checkRecentRestart(void)
{
	for (int i = 0; i < 10; i++)
	{
		struct GameRecord *game = calloc(1, sizeof(*game));
		assert(game);
		game->title[0] = (char)('A' + i);
		snprintf(game->path, sizeof(game->path), "Games:%c.slave", 'A' + i);
		game->recentlyPlayed = i == 2 ? 0 : i + 1;
		gameLibraryAppend(&liveGameLibrary, game);
	}
	FILE *file = tmpfile();
	assert(file && writeLibraryRecordsFile(file));
	gameLibraryClear(&liveGameLibrary);
	rewind(file);
	BOOL skippedRows = FALSE;
	assert(readLibraryRecordsFile(file, &skippedRows) == 0 && !skippedRows);
	assert(fclose(file) == 0);
	struct GameRecord *recent[RECENT_GAMES];
	assert(gatherRecentGames(liveGameLibrary.first, recent) == 9);
	assert(recent[0]->title[0] == 'A' && recent[2]->title[0] == 'D' && recent[8]->title[0] == 'J');
	struct GameRecord *added = liveGameLibrary.first->next->next;
	recordRecentGame(liveGameLibrary.first, added);
	assert(gatherRecentGames(liveGameLibrary.first, recent) == 10);
	assert(recent[0] == added && recent[1]->title[0] == 'A' && recent[9]->title[0] == 'J');
	assert(liveGameLibrary.last->recentlyPlayed == 10);
	gameLibraryClear(&liveGameLibrary);
}

int main(void)
{
	checkRecordParsing();
	checkRoundTrip();
	checkSavedMembership();
	checkEditorValidation();
	checkInvalidMetadata();
	checkMaximumEscapedRow();
	checkSnapshotMarker();
	checkLineBreakRefused();
	checkLibraryOwnership();
	checkRecentRestart();
	puts("PASS: saved-list record parsing, writer round-trip and library ownership");
	return 0;
}
