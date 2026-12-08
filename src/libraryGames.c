/* Ownership of the loaded library, independent of its file format and views. */

#include <stdlib.h>
#include <string.h>

#include "libraryGames.h"
#include "strfuncs.h"

struct GameLibrary liveGameLibrary;

#ifndef NATIVE_RECORD_POOL
struct GameRecord *newGameRecord(void)
{
	return calloc(1, sizeof(struct GameRecord));
}

void freeGameRecord(struct GameRecord *game)
{
	free(game->metadata);
	free(game);
}
#endif

struct GameMetadata *copyGameMetadata(const char *publisher, const char *developer, unsigned char cleared)
{
	size_t publisherSize = strlen(publisher) + 1;
	size_t developerSize = strlen(developer) + 1;
	if (publisherSize > GAME_PUBLISHER_CAPACITY || developerSize > GAME_DEVELOPER_CAPACITY)
		return NULL;
	size_t creditsSize = publisherSize + developerSize;
	if (creditsSize == 2)
	{
		if (!cleared)
			return NULL;
		creditsSize = 0;
		publisherSize = 0;
	}

	struct GameMetadata *copy = malloc(sizeof(*copy) + creditsSize);
	if (copy)
	{
		copy->cleared = cleared;
		copy->developerOffset = publisherSize;
		if (creditsSize)
		{
			memcpy(copy->credits, publisher, publisherSize);
			memcpy(copy->credits + publisherSize, developer, developerSize);
		}
	}
	return copy;
}

void replaceGameMetadata(struct GameRecord *game, struct GameMetadata *metadata)
{
	free(game->metadata);
	game->metadata = metadata;
}

static unsigned char clearEditedField(unsigned char mask, unsigned char field, int hadValue, int hasValue)
{
	if (hasValue)
		return mask & ~field;
	return hadValue ? mask | field : mask;
}

unsigned char stageGameInfoEdit(struct GameRecord *draft, const struct GameRecord *game,
	const struct GameMetadata *metadata, const char *shownTitle, const char *editedTitle,
	const char *publisher, const char *developer)
{
	unsigned char cleared = metadata ? metadata->cleared : 0;
	if (strcmp(editedTitle, shownTitle))
	{
		const char *preferred = strcmp(editedTitle, game->title) ? editedTitle : "";
		copyText(draft->customTitle, preferred, sizeof(draft->customTitle));
		/* Editing back to the discovered title is another way to clear the override. */
		cleared = clearEditedField(cleared, GAME_CLEAR_TITLE, 1, *preferred);
	}
	cleared = clearEditedField(cleared, GAME_CLEAR_GENRE,
		*game->genre && strcmp(game->genre, "Unknown"), *draft->genre && strcmp(draft->genre, "Unknown"));
	cleared = clearEditedField(cleared, GAME_CLEAR_PUBLISHER, *metadataPublisher(metadata), *publisher);
	cleared = clearEditedField(cleared, GAME_CLEAR_DEVELOPER, *metadataDeveloper(metadata), *developer);
	cleared = clearEditedField(cleared, GAME_CLEAR_YEAR, game->year, draft->year);
	cleared = clearEditedField(cleared, GAME_CLEAR_PLAYERS, game->players, draft->players);
	return clearEditedField(cleared, GAME_CLEAR_CHIPSET, *game->chipset, *draft->chipset);
}

void gameLibraryAppend(struct GameLibrary *library, struct GameRecord *game)
{
	if (!game)
		return;
	game->next = NULL;
	struct GameRecord **link = library->last ? &library->last->next : &library->first;
	*link = game;
	library->last = game;
}

void gameLibraryRemove(struct GameLibrary *library, const struct GameRecord *game)
{
	struct GameRecord *previous = NULL;
	struct GameRecord **link = &library->first;
	while (*link && *link != game)
	{
		previous = *link;
		link = &previous->next;
	}
	if (!*link)
		return;
	struct GameRecord *removed = *link;
	*link = removed->next;
	if (removed == library->last)
		library->last = previous;
	freeGameRecord(removed);
}

void gameLibraryClear(struct GameLibrary *library)
{
	struct GameRecord *game = library->first;
	*library = (struct GameLibrary){0};
	while (game)
	{
		struct GameRecord *next = game->next;
		freeGameRecord(game);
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
