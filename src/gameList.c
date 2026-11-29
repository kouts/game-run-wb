#include "formatText.h"

/* Membership, search and refresh rules for the GameLaunch game list. */

#include <stdio.h>
#include <string.h>

#include "gameList.h"
#include "libraryGames.h"
#include "sessionChoices.h"
#include "strfuncs.h"

enum { MIN_TITLE_FILTER_CHARS = 3 };

const char *gameListTitle(const struct GameRecord *game, char *buffer, size_t size)
{
	if (game->customTitle[0])
		return game->customTitle;
	if (game->instance <= 0)
		return game->title;
	formatText(buffer, size, "%s [%d]", game->title, game->instance);
	return buffer;
}

struct GameListTransition changeGameList(struct GameListState *state, enum GameListEvent event,
	const char *search, const struct GameRecord *edited)
{
	switch (event)
	{
		case GAME_LIST_ATTACH_GENRE:
			return (struct GameListTransition) { .refresh = TRUE };
		case GAME_LIST_TOGGLE_HIDDEN:
			state->hiddenOnly = !state->hiddenOnly;
			return (struct GameListTransition) { .refresh = TRUE };
		case GAME_LIST_EDIT:
		case GAME_LIST_RELOAD:
			return (struct GameListTransition) {
				.refresh = TRUE, .reloadChoices = TRUE,
				.reselect = event == GAME_LIST_EDIT ? edited : NULL
			};
		case GAME_LIST_TICK:
			if (state->searchOnEnter || !strcmp(search, state->query))
				return (struct GameListTransition) {0};
			break;
		case GAME_LIST_SEARCH_TAB:
			if (state->searchOnEnter)
				return (struct GameListTransition) {0};
			break;
		default:
			break;
	}
	if (!state->searchOnEnter && search[0] && strlen(search) < MIN_TITLE_FILTER_CHARS)
		return (struct GameListTransition) {0};
	formatText(state->query, sizeof(state->query), "%s", search);
	return (struct GameListTransition) { .refresh = TRUE };
}

static BOOL matchesGroup(const struct GameRecord *game, enum LibraryView group)
{
	switch (group)
	{
		case LIBRARY_VIEW_FAVOURITES:
			return game->favourite != 0;
		case LIBRARY_VIEW_RECENTLY_PLAYED:
			return game->recentlyPlayed != 0;
		case LIBRARY_VIEW_MOST_PLAYED:
			return game->playCount > 0;
		case LIBRARY_VIEW_UNPLAYED:
			return game->playCount <= 0;
		default:
			return TRUE;
	}
}

struct GameListRows visitGameList(const struct GameListState *state, const struct GameListFilters *filters,
	struct GameRecord *games, const struct GameRecord *reselect, GameListVisitor visit, void *context)
{
	const struct GameRecord *selected = NULL;
	int mostPlayed = 0;
	for (struct GameRecord *game = games; game; game = game->next)
	{
		if ((game->hidden != 0) != state->hiddenOnly || game->deleted ||
		    !matchesGroup(game, filters->group))
			continue;
		if (filters->genre && strcmp(canonicalGenre(game->genre), filters->genre))
			continue;
		if (filters->chipset && strcmp(game->chipset, filters->chipset))
			continue;
		char buffer[GAME_TITLE_CAPACITY];
		const char *title = gameListTitle(game, buffer, sizeof(buffer));
		if (!findTextIgnoringCase(title, state->query))
			continue;

		/* MUI prepends each new or tied running maximum before sorting the visible columns. */
		BOOL prepend = filters->group == LIBRARY_VIEW_MOST_PLAYED && game->playCount >= mostPlayed;
		if (prepend)
			mostPlayed = game->playCount;
		if (!visit(context, game, title, prepend))
			return (struct GameListRows) {0};
		if (game == reselect)
			selected = game;
	}
	return (struct GameListRows) { .complete = TRUE, .selected = selected };
}
