#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exec/types.h>
#include "GameLaunchExtern.h"
#include "libraryCodec.h"
#include "slavesList.h"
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

	const slavesList *first = getSlavesListHead();
	assert(first && !strcmp(first->title, "Title; with \"quotes\""));
	assert(!strcmp(first->genre, "Unknown") && !strcmp(first->path, "Games:A Game/A.slave"));
	assert(first->favourite == 1 && first->times_played == 4 && first->last_played == 1);

	const slavesList *minimal = first->next;
	assert(minimal && !minimal->next && minimal->instance == 2 && minimal->hidden == 1);
	assert(!strcmp(minimal->title, "Minimal Title") && !strcmp(minimal->genre, "Strategy"));
	assert(!strcmp(minimal->path, "Games:B/B.slave") && minimal->times_played == 3);
	assert(!minimal->user_title[0] && !minimal->chipset[0] && !minimal->year && !minimal->players);
	emptySlavesList();
}

static void checkRoundTrip(void)
{
	slavesList expected = {
		.instance = INT_MIN,
		.favourite = INT_MIN,
		.times_played = INT_MIN,
		.last_played = INT_MIN,
		.hidden = INT_MIN,
		.deleted = INT_MIN,
		.year = INT_MIN,
		.players = INT_MIN,
	};
	memset(expected.title, 'T', sizeof(expected.title) - 1);
	memset(expected.user_title, 'U', sizeof(expected.user_title) - 1);
	memset(expected.genre, 'G', sizeof(expected.genre) - 1);
	memset(expected.path, 'P', sizeof(expected.path) - 1);
	memset(expected.chipset, 'C', sizeof(expected.chipset) - 1);
	expected.path[12] = ' ';

	slavesList *node = malloc(sizeof(*node));
	assert(node);
	*node = expected;
	slavesListAddTail(node);
	FILE *file = tmpfile();
	assert(file);
	assert(writeLibraryRecords(file));
	assert(ftell(file) == 667);
	emptySlavesList();
	rewind(file);
	BOOL skippedRows = FALSE;
	assert(readLibraryRecords(file, &skippedRows) == 0);
	assert(!skippedRows);
	assert(fclose(file) == 0);

	const slavesList *actual = getSlavesListHead();
	assert(actual && !actual->next);
	assert(!strcmp(actual->title, expected.title));
	assert(!strcmp(actual->user_title, expected.user_title));
	assert(!strcmp(actual->genre, expected.genre));
	assert(!strcmp(actual->path, expected.path));
	assert(!strcmp(actual->chipset, expected.chipset));
	assert(actual->instance == expected.instance && actual->favourite == expected.favourite);
	assert(actual->times_played == expected.times_played && actual->last_played == expected.last_played);
	assert(actual->hidden == expected.hidden && actual->deleted == expected.deleted);
	assert(actual->year == expected.year && actual->players == expected.players);
	emptySlavesList();
}

int main(void)
{
	checkRecordParsing();
	checkRoundTrip();
	puts("PASS: saved-list record parsing and writer round-trip");
	return 0;
}
