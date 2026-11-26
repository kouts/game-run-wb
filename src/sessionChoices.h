#ifndef GAMELAUNCH_SESSION_CHOICES_H
#define GAMELAUNCH_SESSION_CHOICES_H

#include <stddef.h>
#include <exec/types.h>

#include "GameLaunchExtern.h"

/* Pass NULL to learn from the whole game list. Genres also read the genres file. */
BOOL learnSessionGenres(const slavesList *edited, const char *unknown);
BOOL learnSessionChipsets(const slavesList *edited);

/* Hidden-panel editors learn genres on first use and after a scan. */
BOOL ensureHiddenSessionGenres(const char *unknown);
BOOL refreshHiddenSessionGenres(const slavesList *edited, const char *unknown);

struct GenreChoices
{
	const char **labels;
	ULONG selected;
	size_t count;
};

/* Build the editor's label array from retained genres. Free the array after use. */
BOOL loadSessionGenreChoices(struct GenreChoices *choices, const char *current, const char *unknown);

#endif
