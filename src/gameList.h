#ifndef GAME_LIST_H
#define GAME_LIST_H

#include <stddef.h>
#include <exec/types.h>

#include "libraryGames.h"

enum { MIN_TITLE_FILTER_CHARS = 2 };

enum LibraryView {
	LIBRARY_VIEW_ALL = 0,
	LIBRARY_VIEW_FAVOURITES,
	LIBRARY_VIEW_RECENTLY_PLAYED,
	LIBRARY_VIEW_MOST_PLAYED,
	LIBRARY_VIEW_UNPLAYED,
	LIBRARY_VIEW_COUNT
};

struct GameListState
{
	char query[GAME_TITLE_CAPACITY];
	BOOL hiddenOnly, searchOnEnter;
};

enum GameListEvent {
	GAME_LIST_TICK,
	GAME_LIST_SEARCH,
	GAME_LIST_SEARCH_TAB,
	GAME_LIST_FILTER,
	GAME_LIST_TOGGLE_HIDDEN,
	GAME_LIST_RELOAD,
	GAME_LIST_EDIT
};

struct GameListTransition
{
	BOOL refresh, reloadChoices;
	const struct GameRecord *reselect;
};

struct GameListFilters
{
	const char *genre, *chipset;
	enum LibraryView group;
};

struct GameListRows
{
	BOOL complete;
	const struct GameRecord *selected;
};

struct GameListCommands
{
	BOOL gameCommands, removeStandalone;
};

static inline struct GameListCommands gameListCommands(const struct GameRecord *selected)
{
	return (struct GameListCommands) { selected != NULL, selected && gameIsStandalone(selected) };
}

typedef BOOL (*GameListVisitor)(void *context, struct GameRecord *game, const char *title, BOOL prepend);

const char *gameListTitle(const struct GameRecord *game, char *buffer, size_t size);
struct GameListTransition changeGameList(struct GameListState *state, enum GameListEvent event,
	const char *search, const struct GameRecord *edited);
struct GameListRows visitGameList(const struct GameListState *state, const struct GameListFilters *filters,
	struct GameRecord *games, const struct GameRecord *reselect, GameListVisitor visit, void *context);

#endif
