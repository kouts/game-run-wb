#ifndef LAUNCH_H
#define LAUNCH_H

#include <exec/types.h>

#include "library_games.h"

enum LaunchStatus {
	LAUNCH_MISSING,
	LAUNCH_UNAVAILABLE,
	LAUNCH_SUCCEEDED,
	LAUNCH_FAILED
};

struct LaunchResult
{
	enum LaunchStatus status;
	BOOL saveOnExit;
};

struct LaunchHooks
{
	void (*saveStats)(void *context);
	void (*setBusy)(void *context, BOOL busy);
	void *context;
};

/* Counts dispatched attempts and applies the configured stats save timing. */
struct LaunchResult dispatchGame(struct GameRecord *game, BOOL saveOnExit,
	const struct LaunchHooks *hooks);

#endif
