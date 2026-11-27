/* Canonical record evidence from the live list, independent of the save codec. */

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
#ifdef slavesListNext
	for (const slavesList *game = getSlavesListHead(); game; game = slavesListNext(game))
#else
	for (const slavesList *game = getSlavesListHead(); game; game = game->next)
#endif
	{
		fprintf(file, "%d\t", game->instance);
		dumpLibraryText(file, game->title, '\t');
		dumpLibraryText(file, game->genre, '\t');
		dumpLibraryText(file, game->path, '\t');
		fprintf(file, "%d\t%d\t%d\t%d\t%d\t", game->favourite, game->times_played,
		        game->last_played, game->hidden, game->deleted);
		dumpLibraryText(file, game->user_title, '\t');
		fprintf(file, "%d\t%d\t", game->year, game->players);
		dumpLibraryText(file, game->chipset, '\n');
		count++;
	}
	fprintf(file, "count\t%lu\n", count);
	return fflush(file) == 0 && !ferror(file);
}
