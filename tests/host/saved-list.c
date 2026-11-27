#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exec/types.h>
#include "libraryCodec.h"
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
	assert(readLibraryRecords(file, &skippedRows) == 0);
	assert(skippedRows);
	assert(fclose(file) == 0);

	const struct GameRecord *first = liveGameLibrary.first;
	assert(first && !strcmp(first->title, "Title; with \"quotes\""));
	assert(!strcmp(first->genre, "Unknown") && !strcmp(first->path, "Games:A Game/A.slave"));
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
	assert(writeLibraryRecords(file));
	assert(ftell(file) == 667);
	gameLibraryClear(&liveGameLibrary);
	rewind(file);
	BOOL skippedRows = FALSE;
	assert(readLibraryRecords(file, &skippedRows) == 0);
	assert(!skippedRows);
	assert(fclose(file) == 0);

	const struct GameRecord *actual = liveGameLibrary.first;
	assert(actual && !actual->next);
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
	checkLibraryOwnership();
	puts("PASS: saved-list record parsing, writer round-trip and library ownership");
	return 0;
}
