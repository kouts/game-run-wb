#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "gameList.h"

struct Rows
{
	slavesList *games[8];
	char titles[8][MAX_SLAVE_TITLE_SIZE];
	size_t count;
};

static BOOL addRow(void *context, slavesList *game, const char *title, BOOL prepend)
{
	struct Rows *rows = context;
	assert(rows->count < sizeof(rows->games) / sizeof(rows->games[0]));
	size_t index = rows->count++;
	if (prepend)
	{
		memmove(rows->games + 1, rows->games, index * sizeof(rows->games[0]));
		memmove(rows->titles + 1, rows->titles, index * sizeof(rows->titles[0]));
		index = 0;
	}
	rows->games[index] = game;
	snprintf(rows->titles[index], sizeof(rows->titles[index]), "%s", title);
	return TRUE;
}

static void checkSearch(void)
{
	struct GameListState state = {0};
	assert(!changeGameList(&state, GAME_LIST_TICK, "du", NULL).refresh);
	assert(changeGameList(&state, GAME_LIST_TICK, "DUN", NULL).refresh);
	assert(!strcmp(state.query, "DUN"));
	assert(!changeGameList(&state, GAME_LIST_TICK, "DUN", NULL).refresh);
	assert(changeGameList(&state, GAME_LIST_SEARCH_TAB, "DUN", NULL).refresh);
	assert(!changeGameList(&state, GAME_LIST_FILTER, "du", NULL).refresh);
	assert(!strcmp(state.query, "DUN"));
	assert(changeGameList(&state, GAME_LIST_TICK, "", NULL).refresh);
	assert(!state.query[0]);
	state.searchOnEnter = TRUE;
	assert(!changeGameList(&state, GAME_LIST_TICK, "dune", NULL).refresh);
	assert(!changeGameList(&state, GAME_LIST_SEARCH_TAB, "dune", NULL).refresh);
	assert(changeGameList(&state, GAME_LIST_SEARCH, "du", NULL).refresh);
	assert(!strcmp(state.query, "du"));
	assert(changeGameList(&state, GAME_LIST_FILTER, "a", NULL).refresh);
	assert(!strcmp(state.query, "a"));
}

static void checkMembership(void)
{
	struct GameListState state = { .query = "DU" };
	struct GameListFilters filters = { .genre = "Strategy", .chipset = "AGA", .group = GROUP_FAVOURITES };
	slavesList games[] = {
		{ .title = "Other", .user_title = "Dune edited", .genre = "Strategy", .chipset = "AGA", .favourite = 1 },
		{ .title = "Dune", .instance = 1, .genre = "Strategy", .chipset = "AGA", .favourite = 1 },
		{ .title = "Dune", .genre = "strategy", .chipset = "AGA", .favourite = 1 },
		{ .title = "Dune", .genre = "Strategy", .chipset = "aga", .favourite = 1 },
		{ .title = "Dune hidden", .genre = "Strategy", .chipset = "AGA", .hidden = 1, .favourite = 1 },
		{ .title = "Dune deleted", .genre = "Strategy", .chipset = "AGA", .deleted = 1, .favourite = 1 }
	};
	for (size_t i = 0; i + 1 < sizeof(games) / sizeof(games[0]); i++)
		games[i].next = &games[i + 1];

	struct GameListTransition transition = changeGameList(&state, GAME_LIST_EDIT, "other", &games[1]);
	assert(transition.refresh && transition.keepGenre && transition.reloadChoices);
	struct Rows rows = {0};
	struct GameListRows result = visitGameList(&state, &filters, games, transition.reselect, addRow, &rows);
	assert(result.complete && result.selected == &games[1]);
	assert(rows.count == 2 && rows.games[0] == &games[0] && rows.games[1] == &games[1]);
	assert(!strcmp(rows.titles[0], "Dune edited") && !strcmp(rows.titles[1], "Dune [1]"));
	assert(changeGameList(&state, GAME_LIST_TOGGLE_HIDDEN, "other", NULL).refresh);
	rows.count = 0;
	result = visitGameList(&state, &filters, games, transition.reselect, addRow, &rows);
	assert(result.complete && !result.selected);
	assert(rows.count == 1 && rows.games[0] == &games[4]);
	assert(!strcmp(state.query, "DU"));

	transition = changeGameList(&state, GAME_LIST_RELOAD, "", &games[1]);
	assert(transition.refresh && transition.reloadChoices && !transition.keepGenre && !transition.reselect);
	assert(!strcmp(state.query, "DU"));
}

static void checkPlayHistory(void)
{
	struct GameListState state = {0};
	struct GameListFilters filters = { .group = GROUP_MOST_PLAYED };
	slavesList games[] = {
		{ .title = "A", .times_played = 4 },
		{ .title = "B", .times_played = 2, .last_played = 1 },
		{ .title = "C", .times_played = 4 },
		{ .title = "D" },
		{ .title = "E", .times_played = -1 }
	};
	for (size_t i = 0; i < 4; i++)
		games[i].next = &games[i + 1];
	struct Rows rows = {0};
	assert(visitGameList(&state, &filters, games, NULL, addRow, &rows).complete);
	assert(rows.count == 3 && rows.games[0] == &games[2] &&
		rows.games[1] == &games[0] && rows.games[2] == &games[1]);
	rows.count = 0;
	filters.group = GROUP_NEVER_PLAYED;
	assert(visitGameList(&state, &filters, games, NULL, addRow, &rows).complete);
	assert(rows.count == 2 && rows.games[0] == &games[3] && rows.games[1] == &games[4]);
	rows.count = 0;
	filters.group = GROUP_LAST_PLAYED;
	assert(visitGameList(&state, &filters, games, NULL, addRow, &rows).complete);
	assert(rows.count == 1 && rows.games[0] == &games[1]);
}

int main(void)
{
	checkSearch();
	checkMembership();
	checkPlayHistory();
	puts("PASS: game list transitions, visible identities, selection and play history order");
	return 0;
}
