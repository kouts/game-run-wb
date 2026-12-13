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

/* Return the clear flags of the descriptive fields that have a value. */
static unsigned char presentFields(const struct GameRecord *game, const char *publisher, const char *developer)
{
	unsigned char present = 0;
	if (game->customTitle[0])
		present |= GAME_CLEAR_TITLE;
	if (game->genre[0] && strcmp(game->genre, "Unknown"))
		present |= GAME_CLEAR_GENRE;
	if (*publisher)
		present |= GAME_CLEAR_PUBLISHER;
	if (*developer)
		present |= GAME_CLEAR_DEVELOPER;
	if (game->year)
		present |= GAME_CLEAR_YEAR;
	if (game->players)
		present |= GAME_CLEAR_PLAYERS;
	if (game->chipset[0])
		present |= GAME_CLEAR_CHIPSET;
	return present;
}

unsigned char gamePresentFields(const struct GameRecord *game)
{
	return presentFields(game, gamePublisher(game), metadataDeveloper(game->metadata));
}

unsigned char stageGameInfoEdit(struct GameRecord *draft, const struct GameRecord *game,
	const char *shownTitle, const char *editedTitle,
	const char *publisher, const char *developer)
{
	unsigned char cleared = game->metadata ? game->metadata->cleared : 0;
	unsigned char previous = gamePresentFields(game);
	int titleChanged = strcmp(editedTitle, shownTitle);
	if (titleChanged)
	{
		const char *preferred = strcmp(editedTitle, game->title) ? editedTitle : "";
		copyText(draft->customTitle, preferred, sizeof(draft->customTitle));
		/* Editing back to the discovered title is another way to clear the override. */
		previous |= GAME_CLEAR_TITLE;
	}
	/* New values cancel clears. Empty fields keep old clears and acquire
	 * one if they lost a value. An untouched title keeps its exact bit. */
	unsigned char current = presentFields(draft, publisher, developer);
	unsigned char changed = (cleared | previous) & ~current;
	if (!titleChanged)
		changed = (changed & ~GAME_CLEAR_TITLE) | (cleared & GAME_CLEAR_TITLE);
	return changed;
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

void forgetRemovedGames(void)
{
	struct GameRecord *previous = NULL;
	struct GameRecord **link = &liveGameLibrary.first;
	while (*link)
	{
		struct GameRecord *game = *link;
		if (game->deleted == GAME_SCAN_UNSEEN)
		{
			*link = game->next;
			freeGameRecord(game);
			continue;
		}
		previous = game;
		link = &game->next;
	}
	liveGameLibrary.last = previous;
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
