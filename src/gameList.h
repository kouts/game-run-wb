#ifndef GAMELAUNCH_GAME_LIST_H
#define GAMELAUNCH_GAME_LIST_H

#include <stddef.h>
#include <exec/types.h>

#include "GameLaunchExtern.h"

enum GameListGroup {
	GROUP_SHOWALL,
	GROUP_FAVOURITES,
	GROUP_LAST_PLAYED,
	GROUP_MOST_PLAYED,
	GROUP_NEVER_PLAYED
};

struct GameListState
{
	char query[MAX_SLAVE_TITLE_SIZE];
	BOOL hiddenOnly, searchOnEnter;
};

enum GameListEvent {
	GAME_LIST_TICK,
	GAME_LIST_SEARCH,
	GAME_LIST_SEARCH_TAB,
	GAME_LIST_FILTER,
	GAME_LIST_ATTACH_GENRE,
	GAME_LIST_TOGGLE_HIDDEN,
	GAME_LIST_RELOAD,
	GAME_LIST_EDIT
};

struct GameListTransition
{
	BOOL refresh, reloadChoices;
	const slavesList *reselect;
};

struct GameListFilters
{
	const char *genre, *chipset;
	enum GameListGroup group;
};

struct GameListRows
{
	BOOL complete;
	const slavesList *selected;
};

typedef BOOL (*GameListVisitor)(void *context, slavesList *game, const char *title, BOOL prepend);

const char *gameListTitle(const slavesList *game, char *buffer, size_t size);
struct GameListTransition changeGameList(struct GameListState *state, enum GameListEvent event,
	const char *search, const slavesList *edited);
struct GameListRows visitGameList(const struct GameListState *state, const struct GameListFilters *filters,
	slavesList *games, const slavesList *reselect, GameListVisitor visit, void *context);

#endif
