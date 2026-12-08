#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exec/types.h>
#include "libraryCodec.h"
#include "library-records-file.h"
#include "libraryGames.h"
#include "strfuncs.h"

#ifdef NDEBUG
#error "The saved-list test requires assertions"
#endif

static void checkRecordParsing(void)
{
	FILE *file = tmpfile();
	assert(file);
	assert(fputs("0;\"Title; with \"quotes\"\";\"\";\"Games:A Game/A.slave\";1;4;1;0;0;\r\n"
	             "truncated;record\n", file) != EOF);
	for (int i = 0; i < 800; i++)
		assert(fputc('x', file) != EOF);
	assert(fputs("\n2;Minimal Title;Strategy;Games:B/B.slave;0;3;0;1;0", file) != EOF);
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
	assert(ftell(file) == 667);
	char publisher[GAME_PUBLISHER_CAPACITY] = {0};
	memset(publisher, 'P', sizeof(publisher) - 1);
	memcpy(publisher, "Studio; \"Group\"", sizeof("Studio; \"Group\"") - 1);
	struct GameMetadata *details = copyGameMetadata(publisher, "", 0);
	assert(details);
	node->metadata = details;
	assert(writeLibraryRecordsFile(file));
	assert(ftell(file) == 667 + 797);
	char developer[GAME_DEVELOPER_CAPACITY] = {0};
	memset(developer, 'D', sizeof(developer) - 1);
	memcpy(developer, "Team; \"Collective\"", sizeof("Team; \"Collective\"") - 1);
	details = copyGameMetadata(publisher, developer, GAME_CLEAR_ALL);
	assert(details);
	replaceGameMetadata(node, details);
	assert(writeLibraryRecordsFile(file));
	assert(ftell(file) == 667 + 797 + 931);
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
	assert(!csvFieldIsSafe("first\";second"));
}

static void checkSavedMembership(void)
{
	static const struct { int in, out; } cases[] = {
		{ GAME_SCAN_UNSEEN, GAME_DORMANT },
		{ GAME_SCAN_RESTORED, GAME_SCANNED },
		{ GAME_SCAN_RETARGET_SEEN, GAME_SCANNED },
		{ GAME_SCAN_RETARGET_RESTORED, GAME_DORMANT },
		{ GAME_SCAN_UNSEEN - 1, GAME_SCAN_UNSEEN - 1 },
		{ GAME_SCAN_RETARGET_RESTORED + 1, GAME_SCAN_RETARGET_RESTORED + 1 },
		{ 7, 7 }
	};
	FILE *file = tmpfile();
	struct GameRecord *game = calloc(1, sizeof(*game));
	assert(file && game);
	gameLibraryAppend(&liveGameLibrary, game);
	for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++)
	{
		game->deleted = cases[i].in;
		assert(writeLibraryRecordsFile(file) && game->deleted == cases[i].in);
	}
	rewind(file);
	for (size_t i = 0; i < sizeof(cases) / sizeof(*cases); i++)
	{
		char expected[64], actual[64];
		snprintf(expected, sizeof(expected), "0;\"\";\"\";\"\";0;0;0;0;%d;\"\";0;0;\"\";\n", cases[i].out);
		assert(fgets(actual, sizeof(actual), file) && !strcmp(actual, expected));
	}
	assert(fgetc(file) == EOF && fclose(file) == 0);
	gameLibraryClear(&liveGameLibrary);
}

static void checkInvalidMetadata(void)
{
	const char prefix[] = "0;\"Title\";\"Unknown\";\"Games:A.slave\";0;0;0;0;0;\"\";0;0;\"\";";
	FILE *file = tmpfile();
	assert(file);
	assert(fputs(prefix, file) >= 0 && fputc('"', file) != EOF);
	for (int i = 0; i < GAME_PUBLISHER_CAPACITY; i++)
		assert(fputc('P', file) != EOF);
	assert(fputs("\";\n", file) >= 0);
	assert(fputs(prefix, file) >= 0 && fputs("\"Studio\";\"Dev\";\"Extra\";\n", file) >= 0);
	assert(fputs(prefix, file) >= 0 && fputs("\"Unclosed\n", file) >= 0);
	assert(fputs(prefix, file) >= 0 && fputs("Unquoted\n", file) >= 0);
	assert(fputs(prefix, file) >= 0 && fputs("\"Publisher\";unquoted;\n", file) >= 0);
	assert(fputs(prefix, file) >= 0 && fputs("\"\";\"Developer\";128;\n", file) >= 0);
	assert(fputs(prefix, file) >= 0 && fputs("\"\";\"Developer\";\"8\";\n", file) >= 0);
	assert(fputs(prefix, file) >= 0 && fputs("\"\";\"Developer\";8;extra;\n", file) >= 0);
	assert(fputs(prefix, file) >= 0 && fputc(0, file) == 0 && fputs("extra\n", file) >= 0);
	assert(fputs(prefix, file) >= 0 && fputs("\"\";\"\";0;\n", file) >= 0);
	rewind(file);
	BOOL skipped = FALSE;
	assert(readLibraryRecordsFile(file, &skipped) == 0 && skipped && fclose(file) == 0);
	const struct GameRecord *game = liveGameLibrary.first;
	assert(game && !game->next && !*gamePublisher(game));
	gameLibraryClear(&liveGameLibrary);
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

int main(void)
{
	checkRecordParsing();
	checkRoundTrip();
	checkSavedMembership();
	checkEditorValidation();
	checkInvalidMetadata();
	checkLibraryOwnership();
	puts("PASS: saved-list record parsing, writer round-trip and library ownership");
	return 0;
}
