#ifndef GAMELAUNCH_GAME_METADATA_H
#define GAMELAUNCH_GAME_METADATA_H

#include <exec/types.h>

#include "GameLaunchExtern.h"

struct GameInfoMetadata
{
	char publisher[MAX_SLAVE_TITLE_SIZE];
	char linkIds[3][16];
};

void readGameScanMetadata(const char *path, slavesList *game);
void readGameInfoMetadata(const char *path, struct GameInfoMetadata *info);

#endif
