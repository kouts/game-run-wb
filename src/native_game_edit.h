#ifndef NATIVE_GAME_EDIT_H
#define NATIVE_GAME_EDIT_H

#include <exec/types.h>

#include "library_games.h"

struct SessionChoices;
struct SavedListSession;
struct Window;

/* Save before returning TRUE so the caller can refresh the committed row. */
BOOL editNativeGameInfo(struct Window *parent, struct GameRecord *game,
	const struct SessionChoices *sessionChoices, struct SavedListSession *session);
/* Return TRUE when the caller needs to save the game list and refresh the view. */
BOOL editNativeGameProperties(struct Window *parent, struct GameRecord *game);
/* Return the added entry, or NULL on cancellation. */
struct GameRecord *addNativeGame(struct Window *parent, const struct SessionChoices *sessionChoices);

#endif
