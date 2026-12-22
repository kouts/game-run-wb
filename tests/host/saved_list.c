#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exec/types.h>
#include "library_codec.h"
#include "file_stream_host.h"
#include "library_games.h"
#include "repository_draft.h"
#include "text_utilities.h"

#ifdef NDEBUG
#error "The saved-list test requires assertions"
#endif

/* Run each product codec on a stdio stream the check owns. */
static BOOL writeSnapshot(FILE *file)
{
	struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_WRITE);
	BOOL written = writeLibrarySnapshot(stream, NULL, NULL, NULL);
	releaseFileStream(stream);
	return written;
}

static int readSnapshot(FILE *file, BOOL *skipped)
{
	struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_READ);
	struct RepositoryDirectory *locations = NULL;
	int error = readLibrarySnapshot(stream, skipped, &locations);
	freeNativeRepositories(locations);
	releaseFileStream(stream);
	return error;
}

static BOOL writeBackup(FILE *file)
{
	struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_WRITE);
	BOOL written = writeLibraryBackup(stream, NULL, NULL);
	releaseFileStream(stream);
	return written;
}

static int appendRow(struct GameRecord *game, void *context)
{
	(void)context;
	gameLibraryAppend(&liveGameLibrary, game);
	return 0;
}

static int readBackup(FILE *file)
{
	struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_READ);
	int error = readLibraryBackup(stream, appendRow, NULL);
	releaseFileStream(stream);
	return error;
}

#define BACKUP_HEADER GAME_DATA_BACKUP_MARKER "\n"

static void expectBackup(const char *text, size_t length, int error, int games)
{
	FILE *file = tmpfile();
	assert(file && fwrite(text, 1, length, file) == length);
	rewind(file);
	assert(readBackup(file) == error && fclose(file) == 0);
	int count = 0;
	for (const struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
		count++;
	assert(count == games);
}

/* A backup row must be exactly what the writer produces. */
static void checkRecordParsing(void)
{
	static const char rows[] = BACKUP_HEADER
		"\"\";\"\";\"\";\"\";0;0;\"\";\"Title; with \"\"quotes\"\"\";\"Games:A Game/A.slave\";0;0;1;0;4;1;0\n"
		"\"\";\"Strategy\";\"\";\"\";1992;0;\"\";\"Minimal Title\";\"Games:B/B.slave\";2;-1;0;1;3;0;0\n";
	expectBackup(rows, sizeof(rows) - 1, 0, 2);
	const struct GameRecord *first = liveGameLibrary.first;
	assert(!strcmp(first->title, "Title; with \"quotes\""));
	assert(!strcmp(first->genre, "Unknown") && !strcmp(first->path, "Games:A Game/A.slave"));
	assert(!*gamePublisher(first));
	assert(first->favourite == 1 && first->playCount == 4 && first->recentlyPlayed == 1);
	const struct GameRecord *second = first->next;
	assert(second->instance == 2 && second->hidden == 1 && second->deleted == GAME_STANDALONE);
	assert(!strcmp(second->title, "Minimal Title") && !strcmp(second->genre, "Strategy") && second->year == 1992);
	assert(!strcmp(second->path, "Games:B/B.slave") && second->playCount == 3);
	assert(!second->customTitle[0] && !second->chipset[0] && !second->players);
	gameLibraryClear(&liveGameLibrary);

	/* A missing final line feed, a blank line and a CRLF ending are not what the writer produces. */
	expectBackup(rows, sizeof(rows) - 2, EIO, 1);
	gameLibraryClear(&liveGameLibrary);
	static const char blank[] = BACKUP_HEADER "\n", carriage[] = BACKUP_HEADER
		"\"\";\"\";\"\";\"\";0;0;\"\";\"T\";\"Games:T.slave\";0;0;0;0;0;0;0\r\n";
	expectBackup(blank, sizeof(blank) - 1, EIO, 0);
	expectBackup(carriage, sizeof(carriage) - 1, EIO, 0);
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
	char publisher[GAME_PUBLISHER_CAPACITY] = {0}, developer[GAME_DEVELOPER_CAPACITY] = {0};
	memset(publisher, 'P', sizeof(publisher) - 1);
	memcpy(publisher, "Studio; \"Group\"", sizeof("Studio; \"Group\"") - 1);
	memset(developer, 'D', sizeof(developer) - 1);
	memcpy(developer, "Team; \"Collective\"", sizeof("Team; \"Collective\"") - 1);
	for (int i = 0; i < 2; i++)
	{
		node = malloc(sizeof(*node));
		assert(node);
		*node = expected;
		node->metadata = copyGameMetadata(publisher, i ? developer : "", i ? GAME_CLEAR_ALL : 0);
		assert(node->metadata);
		gameLibraryAppend(&liveGameLibrary, node);
	}
	FILE *file = tmpfile();
	assert(file && writeBackup(file));
	assert(ftell(file) == (long)sizeof(BACKUP_HEADER) - 1 + 674 + 803 + 934 && fclose(file) == 0);
	file = tmpfile();
	assert(file && writeSnapshot(file));
	gameLibraryClear(&liveGameLibrary);
	rewind(file);
	BOOL skippedRows = FALSE;
	assert(readSnapshot(file, &skippedRows) == 0);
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
	assert(writeBackup(file));
	assert(liveGameLibrary.first->next->deleted == GAME_SCAN_UNSEEN);
	rewind(file);
	char actual[64];
	assert(fgets(actual, sizeof(actual), file) && !strcmp(actual, BACKUP_HEADER));
	assert(fgets(actual, sizeof(actual), file) && !strcmp(actual, "\"\";\"\";\"\";\"\";0;0;\"\";\"\";\"\";0;0;0;0;0;0;0\n"));
	assert(fgets(actual, sizeof(actual), file) && !strcmp(actual, "\"\";\"\";\"\";\"\";0;0;\"\";\"\";\"\";0;-1;0;0;0;0;0\n"));
	assert(fgetc(file) == EOF && fclose(file) == 0);
	gameLibraryClear(&liveGameLibrary);
}

/* Refuse one row with the given credits and mask columns around fixed valid fields. */
static void refuseRow(const char *publisher, const char *developer, const char *mask)
{
	char row[1024];
	int length = snprintf(row, sizeof(row), BACKUP_HEADER
		"\"\";\"Unknown\";%s;%s;0;0;\"\";\"Title\";\"Games:A.slave\";0;0;0;0;0;0;%s\n", publisher, developer, mask);
	assert(length > 0 && (size_t)length < sizeof(row));
	expectBackup(row, length, EIO, 0);
}

static void checkInvalidMetadata(void)
{
	char tooLong[GAME_PUBLISHER_CAPACITY + 3] = "\"";
	memset(tooLong + 1, 'P', GAME_PUBLISHER_CAPACITY);
	strcpy(tooLong + 1 + GAME_PUBLISHER_CAPACITY, "\"");
	refuseRow(tooLong, "\"\"", "0");
	refuseRow("\"Studio\"", "\"Dev\"", "0;\"Extra\"");
	refuseRow("\"Studio\"", "\"Dev\"", "0;");
	refuseRow("\"Unclosed", "\"\"", "0");
	refuseRow("Unquoted", "\"\"", "0");
	refuseRow("\"Publisher\"", "unquoted", "0");
	refuseRow("\"Publisher\"x", "\"\"", "0");
	refuseRow("\"Pub\"lisher\"", "\"\"", "0");
	refuseRow("\"Pub\rlisher\"", "\"\"", "0");
	refuseRow("\"\"", "\"Developer\"", "128");
	refuseRow("\"\"", "\"Developer\"", "-1");
	refuseRow("\"\"", "\"Developer\"", "\"8\"");
	refuseRow("\"\"", "\"Developer\"", "");
	refuseRow("\"\"", "\"Developer\"", "8x");
	refuseRow("\"\"", "\"Developer\"", "08");
	refuseRow("\"\"", "\"Developer\"", " 8");
	refuseRow("\"\"", "\"Developer\"", "+8");
#define REFUSED(text) { text, sizeof(text) - 1 }
	static const struct { const char *text; size_t length; } rows[] = {
		REFUSED("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Title\";\"Games:A.slave\";0;0;0;0;0;0\n"),
		REFUSED("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Title\";\"Games:A.slave\";x;0;0;0;0;0;0\n"),
		REFUSED("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Title\";\"Games:A.slave\";0;0;0;0;2147483648;0;0\n"),
		REFUSED("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Title\";\"Games:A.slave\";-;0;0;0;0;0;0\n"),
		REFUSED("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Title\";\"Games:A.slave\";-0;0;0;0;0;0;0\n"),
		REFUSED("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Title\";\"Games:A.slave\";0;1;0;0;0;0;0\n"),
		REFUSED("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Title\";\"Games:A.slave\";0;-32768;0;0;0;0;0\n"),
		REFUSED("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Title\";\0\"Games:A.slave\";0;0;0;0;0;0;0\n"),
		/* A NUL after a valid clear mask must not hide trailing bytes. */
		REFUSED("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Bad\";\"Games:B.slave\";0;0;0;0;0;0;0\0x\n"),
		REFUSED("\"\";\"Unknown\";\"\";\"\";0;0;\"\";\"Bad\";\"Games:B.slave\";0;0;0;0;0;0;0\0\n"),
		REFUSED("\n"), REFUSED("\0\n"), REFUSED("\"\n"), REFUSED("\"\";\n"), REFUSED(";;;;;;;;;;;;;;;\n"),
	};
#undef REFUSED
	for (size_t i = 0; i < sizeof(rows) / sizeof(*rows); i++)
	{
		char text[256] = BACKUP_HEADER;
		memcpy(text + sizeof(BACKUP_HEADER) - 1, rows[i].text, rows[i].length);
		expectBackup(text, sizeof(BACKUP_HEADER) - 1 + rows[i].length, EIO, 0);
	}
}

/*
 * Every text field full of quotes doubles to the longest row. The most negative numbers and the
 * full clear mask take their widest form. The longest snapshot frame holds the same game.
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
	assert(file && writeBackup(file));
	long text = 2 * (2 * GAME_TITLE_CAPACITY + GAME_GENRE_CAPACITY + GAME_PATH_CAPACITY + GAME_CHIPSET_CAPACITY +
		GAME_PUBLISHER_CAPACITY + GAME_DEVELOPER_CAPACITY);
	assert(ftell(file) == (long)sizeof(BACKUP_HEADER) - 1 + text + 8 * 11 + 3 + 15 + 1 && fclose(file) == 0);
	file = tmpfile();
	assert(file && writeSnapshot(file) && ftell(file) == 8 + 2 + 2 + 4 + text / 2 + 9 * 4 + 2);
	gameLibraryClear(&liveGameLibrary);
	rewind(file);
	BOOL skipped = FALSE;
	assert(readSnapshot(file, &skipped) == 0 && !skipped && fclose(file) == 0);
	struct GameRecord *game = liveGameLibrary.first;
	assert(game && !game->next && strlen(game->path) == GAME_PATH_CAPACITY - 1 && strspn(game->path, "\"") == GAME_PATH_CAPACITY - 1);
	assert(!strcmp(metadataDeveloper(game->metadata), credit) && game->metadata->cleared == GAME_CLEAR_ALL);
	assert(game->deleted == INT_MIN && game->recentlyPlayed == INT_MIN && strlen(game->chipset) == GAME_CHIPSET_CAPACITY - 1);

	/* A scanned game this long also restores. */
	game->deleted = GAME_SCANNED;
	file = tmpfile();
	assert(file && writeBackup(file));
	gameLibraryClear(&liveGameLibrary);
	rewind(file);
	assert(readBackup(file) == 0 && liveGameLibrary.first && !liveGameLibrary.first->next && fclose(file) == 0);
	assert(strlen(liveGameLibrary.first->path) == GAME_PATH_CAPACITY - 1);
	gameLibraryClear(&liveGameLibrary);

	/* One more quote in a field is over its capacity, even though the row still fits. */
	char row[256] = BACKUP_HEADER "\"\";\"";
	for (int i = 0; i < GAME_GENRE_CAPACITY; i++)
		strcat(row, "\"\"");
	strcat(row, "\";\"\";\"\";0;0;\"\";\"T\";\"Games:T.slave\";0;0;0;0;0;0;0\n");
	expectBackup(row, strlen(row), EIO, 0);
	/* A line longer than any row is refused. */
	char overlong[4096];
	memset(overlong, 'x', sizeof(overlong));
	memcpy(overlong, BACKUP_HEADER, sizeof(BACKUP_HEADER) - 1);
	expectBackup(overlong, sizeof(overlong), EIO, 0);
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
		assert(file && !writeSnapshot(file) && !writeBackup(file) && fclose(file) == 0);
		game->path[7] = '"';
		game->metadata = copyGameMetadata("", breaks[i], 0);
		assert(game->metadata);
		file = tmpfile();
		assert(file && !writeSnapshot(file) && !writeBackup(file) && fclose(file) == 0);
		gameLibraryClear(&liveGameLibrary);

		struct RepositoryDirectory location = { .path = "Work:" };
		strcpy(location.resolved, breaks[i]);
		file = tmpfile();
		struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_WRITE);
		assert(file && !writeLibrarySnapshot(stream, &location, NULL, NULL));
		releaseFileStream(stream);
		assert(fclose(file) == 0);
	}
}

/* Only the exact marker and closed sections open a file. */
static void checkMarkers(void)
{
	static const struct { const char *text; size_t length; } rejected[] = {
		{ "", 0 }, { "GRWBLIB\3", 8 }, { "GRWBLIB\3\0\0", 10 }, { "GRWBLIB\2\0\0\0\0", 12 }, { "grwblib\3\0\0\0\0", 12 },
		{ "GRWBLIB\3\0\0\0\0x", 13 }, { "GRWBLIB\3\0\2\0\0\0\0\0\0", 16 }, { "GRWBLIB\3\0\6Work:\0\0\0\0\0", 20 },
		{ "GRWBLIB\3\0\3AB\n\0\0\0\0", 17 }, { "GRWBLIB\3\377\377\0\0\0\0", 14 },
	};
	for (size_t i = 0; i < sizeof(rejected) / sizeof(*rejected); i++)
	{
		FILE *file = tmpfile();
		assert(file && fwrite(rejected[i].text, 1, rejected[i].length, file) == rejected[i].length);
		rewind(file);
		BOOL skipped = FALSE;
		assert(readSnapshot(file, &skipped) == EIO && !liveGameLibrary.first && fclose(file) == 0);
	}
	static const char *const refused[] = {
		"", "\n", GAME_DATA_BACKUP_MARKER, GAME_DATA_BACKUP_MARKER "\r\n", GAME_DATA_BACKUP_MARKER " \n",
		"gamerunwb game data 1\n", "GameRunWB game data 2\n",
	};
	for (size_t i = 0; i < sizeof(refused) / sizeof(*refused); i++)
		expectBackup(refused[i], strlen(refused[i]), EIO, 0);
	expectBackup(BACKUP_HEADER, sizeof(BACKUP_HEADER) - 1, 0, 0);

	/* A location keeps semicolons and quotes literally. A snapshot needs no rows. */
	struct RepositoryDirectory second = { .path = "DH1:", .resolved = "Games:" };
	struct RepositoryDirectory first = { .next = &second, .path = "Work:Games; \"x\"" };
	FILE *file = tmpfile();
	assert(file);
	struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_WRITE);
	assert(writeLibrarySnapshot(stream, &first, NULL, NULL));
	releaseFileStream(stream);
	rewind(file);
	stream = fileStreamFromFile(file, FILE_STREAM_READ);
	struct RepositoryDirectory *loaded = NULL;
	BOOL skipped = FALSE;
	assert(readLibrarySnapshot(stream, &skipped, &loaded) == 0 && !skipped && !liveGameLibrary.first);
	releaseFileStream(stream);
	assert(fclose(file) == 0);
	assert(!strcmp(loaded->path, first.path) && !loaded->resolved[0] && !strcmp(loaded->next->path, "DH1:") &&
		!strcmp(loaded->next->resolved, "Games:") && !loaded->next->next);
	freeNativeRepositories(loaded);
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
	assert(file && writeSnapshot(file));
	gameLibraryClear(&liveGameLibrary);
	rewind(file);
	BOOL skippedRows = FALSE;
	assert(readSnapshot(file, &skippedRows) == 0 && !skippedRows);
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
	checkMarkers();
	checkLineBreakRefused();
	checkLibraryOwnership();
	checkRecentRestart();
	puts("PASS: saved-list record parsing, writer round-trip and library ownership");
	return 0;
}
