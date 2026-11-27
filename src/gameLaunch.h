#ifndef GAMELAUNCH_GAME_LAUNCH_H
#define GAMELAUNCH_GAME_LAUNCH_H

#include <exec/types.h>

#include "libraryGames.h"

enum GameLaunchStatus {
	GAME_LAUNCH_MISSING,
	GAME_LAUNCH_UNAVAILABLE,
	GAME_LAUNCH_SUCCEEDED,
	GAME_LAUNCH_FAILED
};

struct GameLaunchResult
{
	enum GameLaunchStatus status;
	BOOL saveOnExit;
};

struct GameLaunchHooks
{
	void (*saveStats)(void *context);
	void (*setBusy)(void *context, BOOL busy);
	void *context;
};

/* Counts dispatched attempts and applies the configured stats save timing. */
struct GameLaunchResult launchNativeGame(struct GameRecord *game, BOOL saveOnExit,
	const struct GameLaunchHooks *hooks);

#endif
