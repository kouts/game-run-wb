#ifndef GAME_METADATA_H
#define GAME_METADATA_H

#include <exec/types.h>

#include "libraryGames.h"

#define GAME_METADATA_FILE "game-metadata.txt"

struct GameInfoMetadata
{
	char publisher[GAME_TITLE_CAPACITY];
	char linkIds[3][16];
};

void readGameScanMetadata(const char *path, struct GameRecord *game);
void readGameInfoMetadata(const char *path, struct GameInfoMetadata *info);

#endif
