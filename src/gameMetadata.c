/* Read the metadata fields used by repository scanning and Game Information. */

#include <limits.h>
#include <stdio.h>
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

	char line[GAME_PATH_CAPACITY + 8];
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
	struct GameRecord *game = data;
	if (strcmp(key, "title") == 0)
		strlcpy(game->title, value, sizeof(game->title));
	else if (strcmp(key, "chipset") == 0)
		strlcpy(game->chipset, value, sizeof(game->chipset));
	else if (strcmp(key, "genre") == 0)
		strlcpy(game->genre, value, sizeof(game->genre));
	else if (strcmp(key, "exe") == 0)
	{
		if (!isSlaveFile(value))
			strlcpy(game->path, value, sizeof(game->path));
	}
	else
	{
		int *field;
		if (strcmp(key, "year") == 0)
			field = &game->year;
		else if (strcmp(key, "players") == 0)
			field = &game->players;
		else
			return;

		/* Check each digit before accumulating it within the signed int range. */
		const unsigned int maxValue = INT_MAX;
		unsigned int number = 0;
		for (const char *ch = value; *ch; ch++)
		{
			unsigned int digit = *ch - '0';
			if (digit > 9 || number > maxValue / 10 ||
			    (number == maxValue / 10 && digit > maxValue % 10))
				return;
			number = number * 10 + digit;
		}
		*field = (int)number;
	}
}

static void infoEntry(void *data, const char *key, const char *value)
{
	static const char *const linkKeys[] = { "lemon", "hol", "pouet" };
	struct GameInfoMetadata *info = data;
	if (!strcmp(key, "by"))
		strlcpy(info->publisher, value, sizeof(info->publisher));
	for (size_t i = 0; i < sizeof(linkKeys) / sizeof(*linkKeys); i++)
		if (!strcmp(key, linkKeys[i]) && hasOnlyDecimalDigits(value) && strlen(value) < sizeof(info->linkIds[i]))
			strcpy(info->linkIds[i], value);
}

void readGameScanMetadata(const char *path, struct GameRecord *game)
{
	readEntries(path, SCAN_LINES, scanEntry, game);
}

void readGameInfoMetadata(const char *path, struct GameInfoMetadata *info)
{
	readEntries(path, INFO_LINES, infoEntry, info);
}
