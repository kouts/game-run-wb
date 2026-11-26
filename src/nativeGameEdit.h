#ifndef GAMELAUNCH_NATIVE_GAME_EDIT_H
#define GAMELAUNCH_NATIVE_GAME_EDIT_H

#include <exec/types.h>

#include "GameLaunchExtern.h"

struct Window;

/* Return TRUE when the caller needs to save the game list and refresh the view. */
BOOL editNativeGameInfo(struct Window *parent, slavesList *game, BOOL sidePanelHidden);
BOOL editNativeGameProperties(struct Window *parent, slavesList *game);
/* Return the added entry, or NULL on cancellation. */
slavesList *addNativeGame(struct Window *parent, BOOL sidePanelHidden);

#endif
