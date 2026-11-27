/* Host tool for comparing saved libraries after decoding. */

#include <stdio.h>
#include <string.h>

#include "GameLaunchExtern.h"
#include "libraryCodec.h"
#include "slavesList.h"

static void dumpText(const char *value, int separator)
{
	for (const unsigned char *byte = (const unsigned char *)value; *byte; byte++)
	{
		if (*byte >= 0x20 && *byte <= 0x7e && *byte != '\\')
			putchar(*byte);
		else
			printf("\\x%02x", (unsigned int)*byte);
	}
	putchar(separator);
}

static int dumpRecords(void)
{
	unsigned long count = 0;
	for (const slavesList *game = getSlavesListHead(); game; game = game->next)
	{
		printf("%d\t", game->instance);
		dumpText(game->title, '\t');
		dumpText(game->genre, '\t');
		dumpText(game->path, '\t');
		printf("%d\t%d\t%d\t%d\t%d\t", game->favourite, game->times_played,
		       game->last_played, game->hidden, game->deleted);
		dumpText(game->user_title, '\t');
		printf("%d\t%d\t", game->year, game->players);
		dumpText(game->chipset, '\n');
		count++;
	}
	printf("count\t%lu\n", count);
	return fflush(stdout) == 0 && !ferror(stdout) ? 0 : 1;
}

static BOOL loadRecords(const char *name)
{
	FILE *file = fopen(name, "rb");
	if (!file)
		return FALSE;
	BOOL skipped = FALSE;
	int error = readLibraryRecords(file, &skipped);
	return fclose(file) == 0 && error == 0 && !skipped;
}

static BOOL encodeRecords(const char *name)
{
	FILE *file = fopen(name, "wb");
	if (!file)
		return FALSE;
	BOOL written = writeLibraryRecords(file);
	return fclose(file) == 0 && written;
}

int main(int argc, char **argv)
{
	BOOL dump = argc == 3 && !strcmp(argv[1], "dump");
	BOOL encode = argc == 4 && !strcmp(argv[1], "encode");
	if (!dump && !encode)
	{
		fputs("Usage: library-records dump INPUT | encode INPUT OUTPUT\n", stderr);
		return 2;
	}

	int result = 1;
	if (!loadRecords(argv[2]))
		fprintf(stderr, "Could not decode a complete library from %s\n", argv[2]);
	else if (dump)
		result = dumpRecords();
	else if (!encodeRecords(argv[3]))
		fprintf(stderr, "Could not encode the library to %s\n", argv[3]);
	else
		result = 0;
	emptySlavesList();
	return result;
}
