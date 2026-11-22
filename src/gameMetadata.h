#ifndef IGAME_GAME_METADATA_H
#define IGAME_GAME_METADATA_H

#include <exec/types.h>

#include "iGameExtern.h"

struct GameInfoMetadata
{
	char publisher[MAX_SLAVE_TITLE_SIZE];
	char linkIds[3][16];
};

void readGameScanMetadata(const char *path, slavesList *game);
void readGameInfoMetadata(const char *path, struct GameInfoMetadata *info);

#endif
