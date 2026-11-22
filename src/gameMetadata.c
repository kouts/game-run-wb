/* Read the metadata fields used by repository scanning and Game Information. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gameMetadata.h"
#include "repository.h"
#include "strfuncs.h"

enum MetadataLines { SCAN_LINES, INFO_LINES };
typedef void (*MetadataEntry)(void *data, const char *key, const char *value);

static void readEntries(const char *path, enum MetadataLines mode, MetadataEntry entry, void *data)
{
	FILE *file = fopen(path, "r");
	if (!file)
		return;

	char line[MAX_PATH_SIZE + 8];
	while (fgets(line, sizeof(line), file))
	{
		size_t end = strcspn(line, "\r\n");
		/* A scan accepts a CR at the limit. Game Information needs the full line. */
		BOOL truncated = end == sizeof(line) - 1;
		if (mode == INFO_LINES)
			truncated = strlen(line) == sizeof(line) - 1 && line[sizeof(line) - 2] != '\n';
		if (truncated)
		{
			int ch;
			do {
				ch = fgetc(file);
			} while (ch != '\n' && ch != EOF);
			continue;
		}
		line[end] = '\0';
		char *value = strchr(line, '=');
		if (!value || !value[1])
			continue;
		*value++ = '\0';
		entry(data, line, value);
	}
	fclose(file);
}

static void scanEntry(void *data, const char *key, const char *value)
{
	slavesList *game = data;
	if (!strcmp(key, "title"))
		strlcpy(game->title, value, sizeof(game->title));
	else if (!strcmp(key, "chipset"))
		strlcpy(game->chipset, value, sizeof(game->chipset));
	else if (!strcmp(key, "genre"))
		strlcpy(game->genre, value, sizeof(game->genre));
	else if (!strcmp(key, "year") && isNumeric(value))
		game->year = atoi(value);
	else if (!strcmp(key, "players") && isNumeric(value))
		game->players = atoi(value);
	else if (!strcmp(key, "exe") && !isSlaveFile(value))
		strlcpy(game->path, value, sizeof(game->path));
}

static void infoEntry(void *data, const char *key, const char *value)
{
	static const char *const linkKeys[] = { "lemon", "hol", "pouet" };
	struct GameInfoMetadata *info = data;
	if (!strcmp(key, "by"))
		strlcpy(info->publisher, value, sizeof(info->publisher));
	for (size_t i = 0; i < sizeof(linkKeys) / sizeof(*linkKeys); i++)
		if (!strcmp(key, linkKeys[i]) && isNumeric(value) && strlen(value) < sizeof(info->linkIds[i]))
			strcpy(info->linkIds[i], value);
}

void readGameScanMetadata(const char *path, slavesList *game)
{
	readEntries(path, SCAN_LINES, scanEntry, game);
}

void readGameInfoMetadata(const char *path, struct GameInfoMetadata *info)
{
	readEntries(path, INFO_LINES, infoEntry, info);
}
