#ifndef GAMELAUNCH_NATIVE_GAME_EDIT_H
#define GAMELAUNCH_NATIVE_GAME_EDIT_H

#include <exec/types.h>

#include "libraryGames.h"

struct SessionChoices;
struct Window;

/* Return TRUE when the caller needs to save the game list and refresh the view. */
BOOL editNativeGameInfo(struct Window *parent, struct GameRecord *game, const struct SessionChoices *sessionChoices);
BOOL editNativeGameProperties(struct Window *parent, struct GameRecord *game);
/* Return the added entry, or NULL on cancellation. */
struct GameRecord *addNativeGame(struct Window *parent, const struct SessionChoices *sessionChoices);

#endif
