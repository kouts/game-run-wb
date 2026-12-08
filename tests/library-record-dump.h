/* Canonical record evidence from the live list, independent of the save codec. */
#include "library-record-view.h"

static void dumpLibraryText(FILE *file, const char *value, int separator)
{
	for (const unsigned char *byte = (const unsigned char *)value; *byte; byte++)
	{
		if (*byte >= 0x20 && *byte <= 0x7e && *byte != '\\')
			fputc(*byte, file);
		else
			fprintf(file, "\\x%02x", (unsigned int)*byte);
	}
	fputc(separator, file);
}

static BOOL dumpLibraryRecords(FILE *file)
{
	unsigned long count = 0;
	for (const ProbeGameRecord *game = probeLibraryFirst(); game; game = probeGameNext(game))
	{
		fprintf(file, "%d\t", game->instance);
		dumpLibraryText(file, game->title, '\t');
		dumpLibraryText(file, game->genre, '\t');
		dumpLibraryText(file, game->path, '\t');
		fprintf(file, "%d\t%d\t%d\t%d\t%d\t", game->favourite, probePlayCount(game),
		        probeRecentlyPlayed(game), game->hidden, game->deleted);
		dumpLibraryText(file, probeCustomTitle(game), '\t');
		fprintf(file, "%d\t%d\t", game->year, game->players);
		const char *publisher = probeGamePublisher(game);
		const char *developer = probeGameDeveloper(game);
		unsigned int mask = probeGameClearMask(game);
		BOOL hasDeveloper = developer && *developer;
		BOOL hasPublisher = publisher && *publisher;
		dumpLibraryText(file, game->chipset, hasPublisher || hasDeveloper || mask ? '\t' : '\n');
		if (hasPublisher || hasDeveloper || mask)
			dumpLibraryText(file, hasPublisher ? publisher : "", hasDeveloper || mask ? '\t' : '\n');
		if (hasDeveloper || mask)
			dumpLibraryText(file, hasDeveloper ? developer : "", mask ? '\t' : '\n');
		if (mask)
			fprintf(file, "%u\n", mask);
		count++;
	}
	fprintf(file, "count\t%lu\n", count);
	return fflush(file) == 0 && !ferror(file);
}
