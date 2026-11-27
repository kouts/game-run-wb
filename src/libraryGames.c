/* Ownership of the loaded library, independent of its file format and views. */

#include <stdlib.h>
#include <string.h>

#include "libraryGames.h"

struct GameLibrary liveGameLibrary;

void gameLibraryAppend(struct GameLibrary *library, struct GameRecord *game)
{
	if (!game)
		return;
	game->next = NULL;
	struct GameRecord **link = library->last ? &library->last->next : &library->first;
	*link = game;
	library->last = game;
}

void gameLibraryClear(struct GameLibrary *library)
{
	struct GameRecord *game = library->first;
	*library = (struct GameLibrary){0};
	while (game)
	{
		struct GameRecord *next = game->next;
		free(game);
		game = next;
	}
}

struct GameRecord *gameLibraryFindPath(const struct GameLibrary *library, const char *path)
{
	for (struct GameRecord *game = library->first; game; game = game->next)
		if (!strncmp(game->path, path, sizeof(game->path)))
			return game;
	return NULL;
}

void gameLibraryAssignInstance(const struct GameLibrary *library, struct GameRecord *game)
{
	const struct GameRecord *other = library->first;
	if (!other)
		return;

	/* Count equal discovered titles on other paths across the full library. */
	int instance = 0;
	for (; other; other = other->next)
		if (game->title[0] == other->title[0] &&
		    !strncmp(game->title, other->title, sizeof(game->title)) &&
		    strncmp(game->path, other->path, sizeof(game->path)))
			instance++;
	game->instance = instance;
}
