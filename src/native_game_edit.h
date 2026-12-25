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
/* On a change, save the library even when only the icon was edited. */
BOOL editNativeGameProperties(struct Window *parent, struct GameRecord *game, BOOL *tooltypesOnly);
/* Return the added entry, or NULL on cancellation. */
struct GameRecord *addNativeGame(struct Window *parent, const struct SessionChoices *sessionChoices);

#endif
