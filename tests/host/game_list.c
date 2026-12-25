#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "game_list.h"

struct Rows
{
	struct GameRecord *games[12];
	char titles[12][GAME_TITLE_CAPACITY];
	size_t count;
};

static BOOL addRow(void *context, struct GameRecord *game, const char *title)
{
	struct Rows *rows = context;
	assert(rows->count < sizeof(rows->games) / sizeof(rows->games[0]));
	size_t index = rows->count++;
	rows->games[index] = game;
	snprintf(rows->titles[index], sizeof(rows->titles[index]), "%s", title);
	return TRUE;
}

static void checkSearch(void)
{
	struct GameListState state = {0};
	assert(!changeGameList(&state, GAME_LIST_TICK, "d", NULL).refresh);
	assert(changeGameList(&state, GAME_LIST_SEARCH, "d", NULL).refresh);
	assert(!strcmp(state.query, "d"));
	struct GameListTransition change = changeGameList(&state, GAME_LIST_TICK, "du", NULL);
	assert(change.refresh && !change.reloadChoices);
	assert(!strcmp(state.query, "du"));
	assert(changeGameList(&state, GAME_LIST_TICK, "DUN", NULL).refresh);
	assert(!strcmp(state.query, "DUN"));
	assert(!changeGameList(&state, GAME_LIST_TICK, "DUN", NULL).refresh);
	assert(changeGameList(&state, GAME_LIST_SEARCH_TAB, "DUN", NULL).refresh);
	/* A chooser change below the live threshold refreshes with the applied query. */
	change = changeGameList(&state, GAME_LIST_FILTER, "d", NULL);
	assert(change.refresh && !change.reloadChoices && !change.reselect);
	assert(!strcmp(state.query, "DUN"));
	assert(changeGameList(&state, GAME_LIST_TICK, "", NULL).refresh);
	assert(!state.query[0]);
	state.searchOnEnter = TRUE;
	assert(!changeGameList(&state, GAME_LIST_TICK, "dune", NULL).refresh);
	assert(!changeGameList(&state, GAME_LIST_SEARCH_TAB, "dune", NULL).refresh);
	assert(changeGameList(&state, GAME_LIST_SEARCH, "du", NULL).refresh);
	assert(!strcmp(state.query, "du"));
	change = changeGameList(&state, GAME_LIST_FILTER, "a", NULL);
	assert(change.refresh && !change.reloadChoices);
	assert(!strcmp(state.query, "a"));

	/* A long submission keeps the whole prefix that fits and its terminator. */
	char search[sizeof(state.query) + 1];
	memset(search, 'x', sizeof(search) - 1);
	search[sizeof(search) - 1] = '\0';
	assert(changeGameList(&state, GAME_LIST_SEARCH, search, NULL).refresh);
	assert(!memcmp(state.query, search, sizeof(state.query) - 1));
	assert(state.query[sizeof(state.query) - 1] == '\0');
}

/* Clear Filters applies the empty search in one refresh, in both search modes, and has something to
 * reset only while any filter or Search text is set. */
static void checkClearFilters(void)
{
	for (int explicit = 0; explicit < 2; explicit++)
	{
		struct GameListState state = { .searchOnEnter = explicit };
		snprintf(state.query, sizeof(state.query), "%s", "dune");
		struct GameListTransition change = changeGameList(&state, GAME_LIST_RESET, "", NULL);
		assert(change.refresh && !change.reloadChoices && !change.reselect);
		assert(!state.query[0] && state.searchOnEnter == explicit);
		/* Nothing left: a repeated Clear still refreshes once, and finds nothing to reset. */
		assert(!gameListFiltered(&state, "", 0, 0, 0));
		assert(changeGameList(&state, GAME_LIST_RESET, "", NULL).refresh);
	}
	struct GameListState state = {0};
	assert(!gameListFiltered(&state, "", 0, 0, 0));
	assert(gameListFiltered(&state, "d", 0, 0, 0));
	assert(gameListFiltered(&state, "", 4, 0, 0));
	assert(gameListFiltered(&state, "", 0, 1, 0));
	assert(gameListFiltered(&state, "", 0, 0, 2));
	assert(gameListFiltered(&state, "", LIBRARY_VIEW_HIDDEN, 0, 0));
	snprintf(state.query, sizeof(state.query), "%s", "du");
	assert(gameListFiltered(&state, "", 0, 0, 0));
}

/* The status line between window events, by priority. */
static void checkStatus(void)
{
	struct GameListState state = { .searchOnEnter = TRUE };
	/* An empty library explains itself above any Search text. */
	assert(gameListStatus(&state, "dune", TRUE, 0, FALSE) == GAME_LIST_STATUS_COUNT);
	/* Explicit text Return has not applied, even over a stale no-match. */
	assert(gameListStatus(&state, "dune", FALSE, 0, FALSE) == GAME_LIST_STATUS_PENDING);
	assert(gameListStatus(&state, "dune", FALSE, 9, FALSE) == GAME_LIST_STATUS_PENDING);
	snprintf(state.query, sizeof(state.query), "%s", "dune");
	assert(gameListStatus(&state, "dune", FALSE, 2, FALSE) == GAME_LIST_STATUS_SELECT);
	assert(gameListStatus(&state, "dune", FALSE, 2, TRUE) == GAME_LIST_STATUS_PLAY);
	assert(gameListStatus(&state, "dune", FALSE, 0, FALSE) == GAME_LIST_STATUS_COUNT);
	/* Return plays the chosen row even with unapplied text, or with no applied query. */
	assert(gameListStatus(&state, "dun", FALSE, 2, TRUE) == GAME_LIST_STATUS_PLAY);
	assert(gameListStatus(&state, "d", FALSE, 2, TRUE) == GAME_LIST_STATUS_PLAY);
	assert(gameListStatus(&state, "d", FALSE, 0, TRUE) == GAME_LIST_STATUS_PENDING);
	state.query[0] = '\0';
	assert(gameListStatus(&state, "", FALSE, 2, TRUE) == GAME_LIST_STATUS_PLAY);
	snprintf(state.query, sizeof(state.query), "%s", "dune");
	/* Live search: a one-character draft waits; once applied it is a search. */
	state = (struct GameListState) {0};
	assert(gameListStatus(&state, "d", FALSE, 9, FALSE) == GAME_LIST_STATUS_LIVE_HINT);
	assert(gameListStatus(&state, "d", FALSE, 0, FALSE) == GAME_LIST_STATUS_LIVE_HINT);
	assert(gameListStatus(&state, "du", FALSE, 9, FALSE) == GAME_LIST_STATUS_COUNT);
	assert(gameListStatus(&state, "", FALSE, 9, FALSE) == GAME_LIST_STATUS_COUNT);
	snprintf(state.query, sizeof(state.query), "%s", "d");
	assert(gameListStatus(&state, "d", FALSE, 3, FALSE) == GAME_LIST_STATUS_SELECT);
	assert(gameListStatus(&state, "", FALSE, 3, FALSE) == GAME_LIST_STATUS_COUNT);
}

/* Native run-86qa1tk1: live du, Backspace to d, then Favourites still showed Dune II. */
static void checkLiveChoiceBelowThreshold(void)
{
	struct GameRecord games[] = {
		{ .title = "Alpha Mission", .favourite = 1 },
		{ .title = "Doom", .favourite = 1 },
		{ .title = "Dune II" }
	};
	games[0].next = &games[1];
	games[1].next = &games[2];
	struct GameListState state = {0};
	struct GameListFilters filters = { .group = LIBRARY_VIEW_ALL };
	assert(changeGameList(&state, GAME_LIST_TICK, "du", NULL).refresh);
	struct Rows rows = {0};
	assert(visitGameList(&state, &filters, games, NULL, addRow, &rows).complete);
	assert(rows.count == 1 && rows.games[0] == &games[2]);

	assert(!changeGameList(&state, GAME_LIST_TICK, "d", NULL).refresh);
	assert(!strcmp(state.query, "du"));
	filters.group = LIBRARY_VIEW_FAVOURITES;
	struct GameListTransition chosen = changeGameList(&state, GAME_LIST_FILTER, "d", NULL);
	assert(chosen.refresh && !chosen.reloadChoices && !chosen.reselect);
	assert(!strcmp(state.query, "du"));
	rows.count = 0;
	assert(visitGameList(&state, &filters, games, NULL, addRow, &rows).complete);
	assert(rows.count == 0);
	/* The draft stays below the threshold until it changes. */
	assert(!changeGameList(&state, GAME_LIST_TICK, "d", NULL).refresh);
	assert(!strcmp(state.query, "du"));

	/* A live choice at or above the threshold still applies the field. */
	assert(changeGameList(&state, GAME_LIST_FILTER, "dun", NULL).refresh);
	assert(!strcmp(state.query, "dun"));
	/* Return mode keeps Tab pending and lets a choice apply the pending text. */
	state.searchOnEnter = TRUE;
	assert(!changeGameList(&state, GAME_LIST_SEARCH_TAB, "d", NULL).refresh);
	assert(!strcmp(state.query, "dun"));
	chosen = changeGameList(&state, GAME_LIST_FILTER, "d", NULL);
	assert(chosen.refresh && !strcmp(state.query, "d"));
}

/* Up and Down never submit a draft. A live tick leaves the rows alone while a choice or a Return
 * launch stands, or Search keys are queued, and resumes after an edit. */
static void checkSearchChoiceHold(void)
{
	struct GameRecord game = {0};
	assert(!searchHoldsRows(NULL, NULL, 0, 4, FALSE));
	assert(!searchHoldsRows(NULL, NULL, 4, 4, FALSE));
	/* Chosen at edit 4: held across ticks, and Return's launch holds it as well. */
	assert(searchHoldsRows(&game, NULL, 4, 4, FALSE));
	assert(searchHoldsRows(NULL, &game, 4, 4, FALSE));
	/* Keys queued behind a drain act on the rows they were typed against. */
	assert(searchHoldsRows(NULL, NULL, 0, 4, TRUE));
	assert(searchHoldsRows(&game, NULL, 4, 5, TRUE));
	/* An edit or click ends the choice and live filtering resumes. */
	assert(!searchHoldsRows(&game, NULL, 4, 5, FALSE));
	assert(!searchHoldsRows(NULL, &game, 4, 5, FALSE));

	/* A pending live draft refreshes on the next free tick, but never in Return mode. */
	struct GameListState state = {0};
	assert(changeGameList(&state, GAME_LIST_TICK, "du", NULL).refresh);
	assert(changeGameList(&state, GAME_LIST_TICK, "dun", NULL).refresh);
	state.searchOnEnter = TRUE;
	assert(!changeGameList(&state, GAME_LIST_TICK, "a", NULL).refresh);
	assert(!strcmp(state.query, "dun"));
	assert(changeGameList(&state, GAME_LIST_SEARCH, "a", NULL).refresh);
	assert(!strcmp(state.query, "a"));
}

/* After a launch returns, raw messages already queued are counted, then used up as window.class
 * admits each one to its IDCMP hook. The last admission before RA_HandleInput returns decides. */
static void checkStaleWindowInput(void)
{
	enum { MOUSEBUTTONS = 0x8, GADGETUP = 0x40, MENUPICK = 0x100, RAWKEY = 0x400, INTUITICKS = 0x400000,
		IDCMPUPDATE = 0x800000 };
	enum { ESCAPE = 0x45, TAB = 0x42, RETURN = 0x44, UP = 0x80 };
	/* A row click before the launch returned: the root layout's GADGETUP, its LAYOUT_RelVerify
	 * notification and a tick. Both raw layout messages count; the tick does not. */
	unsigned long queued[][2] = { { GADGETUP, 0 }, { IDCMPUPDATE, 0 }, { INTUITICKS, 0 } };
	unsigned long remaining = 0;
	for (unsigned i = 0; i < sizeof(queued) / sizeof(queued[0]); i++)
		remaining += windowGameInput(queued[i][0], queued[i][1]);
	assert(remaining == 2);
	/* One RA_HandleInput call: window.class consumes the root GADGETUP, then reports the notification
	 * as the row's release. Both admissions spend a count, and the result is stale. */
	BOOL stale = takeStaleInput(&remaining, GADGETUP, 0);
	assert(stale);
	stale = takeStaleInput(&remaining, IDCMPUPDATE, 0);
	assert(stale && remaining == 0);
	/* The tick is admitted by no hook. The first fresh Tab, then Return, act. */
	assert(!takeStaleInput(&remaining, RAWKEY, TAB));
	assert(!takeStaleInput(&remaining, RAWKEY, RETURN));

	/* A stale key and its release both count, so a release window.class may turn into a GADGETUP
	 * cannot leave a count for the next fresh key. */
	remaining = windowGameInput(RAWKEY, RETURN) + windowGameInput(RAWKEY, RETURN | UP);
	assert(remaining == 2);
	assert(takeStaleInput(&remaining, RAWKEY, RETURN));
	assert(takeStaleInput(&remaining, RAWKEY, RETURN | UP) && remaining == 0);
	assert(!takeStaleInput(&remaining, RAWKEY, RETURN));

	/* Escape down can be consumed without reaching the hook, so it never counts on either side. */
	assert(!windowGameInput(RAWKEY, ESCAPE));
	remaining = 1;
	assert(!takeStaleInput(&remaining, RAWKEY, ESCAPE) && remaining == 1);
	assert(takeStaleInput(&remaining, MENUPICK, 0) && remaining == 0);
	/* Ticks and mouse buttons are no input; the double-click path does not use the count. */
	assert(!windowGameInput(INTUITICKS, 0));
	assert(!windowGameInput(MOUSEBUTTONS, 0x68));
}

/* Raw codes and qualifiers as input.device reports them to Search's edit hook. */
static void checkSearchKeys(void)
{
	enum { CAPS_LOCK = 0x04, NUMERIC_PAD = 0x100, REPEAT = 0x200, LEFT_BUTTON = 0x4000 };
	assert(searchKey(0x4c, 0) == SEARCH_KEY_UP);
	assert(searchKey(0x4d, CAPS_LOCK | LEFT_BUTTON) == SEARCH_KEY_DOWN);
	assert(searchKey(0x44, 0) == SEARCH_KEY_SUBMIT);
	assert(searchKey(0x43, NUMERIC_PAD) == SEARCH_KEY_SUBMIT);
	/* Held arrows step on each repeat. A held Return never submits or plays again. */
	assert(searchKey(0x4d, REPEAT) == SEARCH_KEY_DOWN);
	assert(searchKey(0x44, REPEAT) == SEARCH_KEY_IGNORE);
	assert(searchKey(0x43, NUMERIC_PAD | REPEAT) == SEARCH_KEY_IGNORE);
	/* Releases, modified keys and every other key keep string.gadget's own handling. */
	assert(searchKey(0x4d | 0x80, 0) == SEARCH_KEY_NATIVE);
	assert(searchKey(0x44 | 0x80, 0) == SEARCH_KEY_NATIVE);
	for (unsigned modifier = 1; modifier <= 0x80; modifier <<= 1)
		if (modifier != CAPS_LOCK)
			for (unsigned key = 0x43; key <= 0x4d; key++)
				assert(searchKey(key, modifier) == SEARCH_KEY_NATIVE);
	assert(searchKey(0x4c, 0x40 | REPEAT) == SEARCH_KEY_NATIVE);
	for (unsigned key = 0; key < 0x80; key++)
		if (key != 0x4c && key != 0x4d && key != 0x44 && key != 0x43)
			assert(searchKey(key, 0) == SEARCH_KEY_NATIVE);
}

static void checkMembership(void)
{
	struct GameListState state = { .query = "DU" };
	struct GameListFilters filters = { .genre = "Strategy", .chipset = "AGA", .group = LIBRARY_VIEW_FAVOURITES };
	struct GameRecord games[] = {
		{ .title = "Other", .customTitle = "Dune edited", .genre = "Strategy", .chipset = "AGA", .favourite = 1 },
		{ .title = "Dune", .instance = 1, .genre = "Strategy", .chipset = "AGA", .favourite = 1 },
		{ .title = "Dune", .genre = "strategy", .chipset = "AGA", .favourite = 1 },
		{ .title = "Dune", .genre = "Strategy", .chipset = "aga", .favourite = 1 },
		{ .title = "Dune hidden", .genre = "Strategy", .chipset = "AGA", .hidden = 1, .favourite = 1 },
		{ .title = "Dune deleted", .genre = "Strategy", .chipset = "AGA", .deleted = 1, .favourite = 1 }
	};
	for (size_t i = 0; i + 1 < sizeof(games) / sizeof(games[0]); i++)
		games[i].next = &games[i + 1];

	struct GameListTransition transition = changeGameList(&state, GAME_LIST_TOOLTYPES, "other", &games[1]);
	assert(transition.refresh && transition.reloadChoices && transition.reselect == &games[1]);
	assert(!transition.narrows && !strcmp(state.query, "DU"));
	transition = changeGameList(&state, GAME_LIST_EDIT, "other", &games[1]);
	assert(transition.refresh && transition.reloadChoices);
	struct Rows rows = {0};
	struct GameListRows result = visitGameList(&state, &filters, games, transition.reselect, addRow, &rows);
	assert(result.complete && result.selected == &games[1]);
	assert(gameListCommands(result.selected).gameCommands);
	assert(rows.count == 2 && rows.games[0] == &games[0] && rows.games[1] == &games[1]);
	assert(!strcmp(rows.titles[0], "Dune edited") && !strcmp(rows.titles[1], "Dune [1]"));
	/* Right Amiga+H keeps the applied Search, Genre and Chipset, and shows only the hidden game. A pending
	 * draft stays unapplied in both directions and in both Search modes. */
	filters.group = LIBRARY_VIEW_HIDDEN;
	for (int enter = 0; enter < 2; enter++)
	{
		state.searchOnEnter = enter;
		struct GameListTransition toggle = changeGameList(&state, GAME_LIST_KEEP_QUERY, "other", NULL);
		assert(toggle.refresh && !toggle.reloadChoices && !toggle.reselect);
		assert(!strcmp(state.query, "DU"));
	}
	state.searchOnEnter = FALSE;
	rows.count = 0;
	result = visitGameList(&state, &filters, games, transition.reselect, addRow, &rows);
	assert(result.complete && !result.selected);
	assert(!gameListCommands(result.selected).gameCommands);
	assert(rows.count == 1 && rows.games[0] == &games[4]);
	assert(!strcmp(state.query, "DU"));
	filters.group = LIBRARY_VIEW_ALL;
	assert(changeGameList(&state, GAME_LIST_KEEP_QUERY, "banshee", NULL).refresh);
	assert(!strcmp(state.query, "DU"));
	/* A view chooser, unlike the shortcut, applies a pending draft of two or more characters. */
	assert(changeGameList(&state, GAME_LIST_FILTER, "other", NULL).refresh && !strcmp(state.query, "other"));
	snprintf(state.query, sizeof(state.query), "%s", "DU");

	transition = changeGameList(&state, GAME_LIST_RELOAD, "", &games[1]);
	assert(transition.refresh && transition.reloadChoices && !transition.reselect);
	assert(!strcmp(state.query, "DU"));
}

static void checkGameCommands(void)
{
	const struct GameRecord scanned = { .deleted = GAME_SCANNED };
	const struct GameRecord standalone = { .deleted = GAME_STANDALONE, .hidden = 1 };
	struct GameListCommands commands = gameListCommands(NULL);
	assert(!commands.gameCommands && !commands.removeStandalone);
	commands = gameListCommands(&scanned);
	assert(commands.gameCommands && !commands.removeStandalone);
	commands = gameListCommands(&standalone);
	assert(commands.gameCommands && commands.removeStandalone);
}

static void linkGames(struct GameRecord *games, size_t count)
{
	for (size_t i = 0; i + 1 < count; i++)
		games[i].next = &games[i + 1];
	games[count - 1].next = NULL;
}

static void visitView(struct GameRecord *games, const struct GameListFilters *filters, struct Rows *rows)
{
	struct GameListState state = {0};
	rows->count = 0;
	assert(visitGameList(&state, filters, games, NULL, addRow, rows).complete);
}

/* Five views. Hidden Games takes only hidden games and every other view leaves them out, while their
 * favourite flags and play history stay. Recently Played lists ranks newest first, not library order. */
static void checkViews(void)
{
	struct GameRecord games[] = {
		{ .title = "A", .playCount = 4, .recentlyPlayed = 3 },
		{ .title = "B", .playCount = 2, .recentlyPlayed = 1, .favourite = 1 },
		{ .title = "C", .playCount = 4, .recentlyPlayed = 2, .hidden = 1, .favourite = 1 },
		{ .title = "D" },
		{ .title = "E", .playCount = -1, .hidden = 1 },
		{ .title = "F", .playCount = 1, .recentlyPlayed = 4, .deleted = GAME_SCAN_UNSEEN }
	};
	linkGames(games, 6);
	struct GameListFilters filters = { .group = LIBRARY_VIEW_ALL };
	struct Rows rows = {0};
	visitView(games, &filters, &rows);
	assert(rows.count == 3 && rows.games[0] == &games[0] && rows.games[1] == &games[1] && rows.games[2] == &games[3]);
	filters.group = LIBRARY_VIEW_FAVOURITES;
	visitView(games, &filters, &rows);
	assert(rows.count == 1 && rows.games[0] == &games[1]);
	filters.group = LIBRARY_VIEW_UNPLAYED;
	visitView(games, &filters, &rows);
	assert(rows.count == 1 && rows.games[0] == &games[3]);
	filters.group = LIBRARY_VIEW_RECENTLY_PLAYED;
	visitView(games, &filters, &rows);
	assert(rows.count == 2 && rows.games[0] == &games[1] && rows.games[1] == &games[0]);
	filters.group = LIBRARY_VIEW_HIDDEN;
	visitView(games, &filters, &rows);
	assert(rows.count == 2 && rows.games[0] == &games[2] && rows.games[1] == &games[4]);

	/* A quick edit changes membership by flags alone. */
	assert(gameInView(&games[1], LIBRARY_VIEW_FAVOURITES));
	games[1].favourite = 0;
	assert(!gameInView(&games[1], LIBRARY_VIEW_FAVOURITES) && gameInView(&games[1], LIBRARY_VIEW_ALL));
	games[1].hidden = 1;
	assert(!gameInView(&games[1], LIBRARY_VIEW_ALL) && !gameInView(&games[1], LIBRARY_VIEW_RECENTLY_PLAYED));
	assert(gameInView(&games[1], LIBRARY_VIEW_HIDDEN) && games[1].recentlyPlayed == 1);
	assert(!gameInView(&games[3], LIBRARY_VIEW_HIDDEN));

	/* Search, Genre and Chipset narrow the history in rank order. */
	games[1].hidden = 0;
	snprintf(games[0].chipset, sizeof(games[0].chipset), "%s", "AGA");
	filters = (struct GameListFilters) { .group = LIBRARY_VIEW_RECENTLY_PLAYED, .chipset = "AGA" };
	visitView(games, &filters, &rows);
	assert(rows.count == 1 && rows.games[0] == &games[0]);

	/* A counted launch reorders history and keeps the played game selected without new choices. */
	struct GameListState state = {0};
	struct GameListTransition played = changeGameList(&state, GAME_LIST_KEEP_QUERY, "du", &games[0]);
	assert(played.refresh && !played.reloadChoices && played.reselect == &games[0] && !state.query[0]);
}

static int recentRankOf(const struct GameRecord *games, char title)
{
	for (const struct GameRecord *game = games; game; game = game->next)
		if (game->title[0] == title)
			return game->recentlyPlayed;
	return -1;
}

static char rankOrder(struct GameRecord *games, char *order)
{
	struct GameRecord *recent[RECENT_GAMES];
	size_t count = gatherRecentGames(games, recent);
	for (size_t i = 0; i < count; i++)
		order[i] = recent[i]->title[0];
	order[count] = '\0';
	return (char)count;
}

/* The recent.py model: ten ranks, a repeat moves to the front, the eleventh distinct game displaces the
 * oldest, and removal leaves a gap that closes before the next rank update. */
static void checkRecentRanks(void)
{
	struct GameRecord games[12] = {0};
	for (int i = 0; i < 12; i++)
		games[i].title[0] = (char)('A' + i);
	linkGames(games, 12);
	char order[RECENT_GAMES + 1];
	assert(rankOrder(games, order) == 0);
	for (int i = 0; i < 10; i++)
		recordRecentGame(games, &games[i]);
	assert(rankOrder(games, order) == 10 && !strcmp(order, "JIHGFEDCBA"));
	for (int i = 0; i < 10; i++)
		assert(games[i].recentlyPlayed == 10 - i);
	/* Replaying rank 4 moves it to the front; ranks above it shift by one and the rest stay. */
	recordRecentGame(games, &games[6]);
	rankOrder(games, order);
	assert(!strcmp(order, "GJIHFEDCBA") && games[5].recentlyPlayed == 5 && games[0].recentlyPlayed == 10);
	/* An eleventh distinct game displaces the oldest. */
	recordRecentGame(games, &games[10]);
	rankOrder(games, order);
	assert(!strcmp(order, "KGJIHFEDCB") && games[0].recentlyPlayed == 0);
	/* A hidden game keeps its rank. */
	games[8].hidden = 1;
	assert(rankOrder(games, order) == 10 && games[8].recentlyPlayed == 4);
	games[8].hidden = 0;

	/* Delete entry three of ten, then add a distinct launch: ten entries in order. */
	games[9].deleted = GAME_SCAN_UNSEEN;
	assert(rankOrder(games, order) == 9 && !strcmp(order, "KGIHFEDCB"));
	recordRecentGame(games, &games[11]);
	assert(rankOrder(games, order) == 10 && !strcmp(order, "LKGIHFEDCB"));
	for (int i = 0; i < 10; i++)
		assert(recentRankOf(games, order[i]) == i + 1);
	assert(games[9].recentlyPlayed == 0);

	/* recent.py: every subset of a full history left by removal, then each kept game or a new one. */
	unsigned cases = 0;
	for (unsigned kept = 0; kept < 1u << 10; kept++)
		for (int played = 0; played <= 10; played++)
		{
			if (played < 10 && !(kept & 1u << played))
				continue;
			char expected[RECENT_GAMES + 2], *out = expected;
			*out++ = (char)('A' + played);
			for (int i = 0; i < 10; i++)
			{
				games[i] = (struct GameRecord) { .title = { (char)('A' + i) }, .recentlyPlayed = i + 1,
					.deleted = kept & 1u << i ? GAME_SCANNED : GAME_SCAN_UNSEEN };
				if (i != played && kept & 1u << i)
					*out++ = (char)('A' + i);
			}
			*out = '\0';
			expected[RECENT_GAMES] = '\0';
			games[10] = (struct GameRecord) { .title = { 'K' } };
			linkGames(games, 11);
			recordRecentGame(games, &games[played]);
			rankOrder(games, order);
			assert(!strcmp(order, expected));
			cases++;
		}
	assert(cases == 6144);

	/* After a restart the saved ranks may hold a gap or repeat; equal ranks keep library order. */
	for (int i = 0; i < 12; i++)
		games[i] = (struct GameRecord) { .title = { (char)('A' + i) } };
	linkGames(games, 12);
	games[4].recentlyPlayed = 2;
	games[1].recentlyPlayed = 5;
	games[7].recentlyPlayed = 2;
	games[2].recentlyPlayed = 11;
	games[3].recentlyPlayed = -1;
	assert(rankOrder(games, order) == 3 && !strcmp(order, "EHB"));
	recordRecentGame(games, &games[7]);
	assert(rankOrder(games, order) == 3 && !strcmp(order, "HEB"));
	assert(games[7].recentlyPlayed == 1 && games[4].recentlyPlayed == 2 && games[1].recentlyPlayed == 3);
	assert(games[2].recentlyPlayed == 0 && games[3].recentlyPlayed == 0);
}

static void checkNumberedTitles(void)
{
	struct GameRecord game = { .title = "Dune", .instance = 1 };
	char title[GAME_TITLE_CAPACITY];
	assert(!strcmp(gameListTitle(&game, title, 9), "Dune [1]"));
	assert(!strcmp(gameListTitle(&game, title, 8), "Dune [1"));
	game.instance = 9;
	assert(!strcmp(gameListTitle(&game, title, sizeof(title)), "Dune [9]"));
	game.instance = 10;
	assert(!strcmp(gameListTitle(&game, title, sizeof(title)), "Dune [10]"));
	strcpy(game.customTitle, "Override");
	assert(!strcmp(gameListTitle(&game, title, sizeof(title)), "Override"));
}

/* Search matches the displayed title: a custom title replaces the discovered one and an instance adds its suffix. */
static void checkSearchTitles(void)
{
	struct GameRecord games[] = {
		{ .title = "Discovered", .customTitle = "Turrican" },
		{ .title = "Turrican", .instance = 2 },
		{ .title = "Turrican", .instance = 12 },
		{ .title = "\311lite \377" },
		{ .title = "Elite" }
	};
	linkGames(games, 5);
	static const struct { const char *query; unsigned rows; } searches[] = {
		{ "", 0x1f }, { "TURR", 0x07 }, { "discovered", 0 }, { "n [2", 0x02 }, { "2]", 0x06 },
		{ "\311LITE", 0x08 }, { "\351lite", 0 }, { "\377", 0x08 }, { "lite", 0x18 }, { "elite", 0x10 }
	};
	const struct GameListFilters filters = { .group = LIBRARY_VIEW_ALL };
	for (size_t i = 0; i < sizeof(searches) / sizeof(searches[0]); i++)
	{
		struct GameListState state = {0};
		assert(changeGameList(&state, GAME_LIST_SEARCH, searches[i].query, NULL).refresh);
		struct Rows rows = {0};
		assert(visitGameList(&state, &filters, games, NULL, addRow, &rows).complete);
		unsigned found = 0;
		for (size_t row = 0; row < rows.count; row++)
			found |= 1u << (rows.games[row] - games);
		assert(found == searches[i].rows);
	}
}

/* A search that contains the applied one can only drop rows. Every other event may add some. */
static void checkNarrowing(void)
{
	static const struct { enum GameListEvent event; const char *applied, *search; BOOL narrows; } changes[] = {
		{ GAME_LIST_TICK, "du", "DUN", TRUE }, { GAME_LIST_SEARCH, "un", "dune", TRUE },
		{ GAME_LIST_SEARCH_TAB, "du", "dune", TRUE }, { GAME_LIST_SEARCH, "dune", "dune", TRUE },
		{ GAME_LIST_TICK, "", "du", FALSE }, { GAME_LIST_TICK, "dun", "du", FALSE },
		{ GAME_LIST_TICK, "du", "", FALSE }, { GAME_LIST_SEARCH, "du", "doom", FALSE },
		{ GAME_LIST_TICK, "\351l", "\311lite", FALSE }, { GAME_LIST_FILTER, "du", "dune", FALSE },
		{ GAME_LIST_RELOAD, "du", "dune", FALSE }, { GAME_LIST_EDIT, "du", "dune", FALSE },
		{ GAME_LIST_KEEP_QUERY, "du", "dune", FALSE }, { GAME_LIST_RESET, "du", "", FALSE }
	};
	for (size_t i = 0; i < sizeof(changes) / sizeof(changes[0]); i++)
	{
		struct GameListState state = {0};
		snprintf(state.query, sizeof(state.query), "%s", changes[i].applied);
		struct GameListTransition change = changeGameList(&state, changes[i].event, changes[i].search, NULL);
		assert(change.refresh && change.narrows == changes[i].narrows);
	}
	/* A chooser that kept the applied query under a short draft leaves the next search narrowing from it. */
	struct GameListState state = { .query = "du" };
	assert(!changeGameList(&state, GAME_LIST_FILTER, "d", NULL).narrows);
	assert(changeGameList(&state, GAME_LIST_TICK, "dun", NULL).narrows);
	assert(gameMatchesQuery(&state, "The DUNgeon") && !gameMatchesQuery(&state, "Dual"));
}

static BOOL failSecondRow(void *context, struct GameRecord *game, const char *title)
{
	struct Rows *attempts = context;
	addRow(attempts, game, title);
	return attempts->count != 2;
}

static void checkWideningFailure(void)
{
	struct GameRecord games[] = { { .title = "Zool" }, { .title = "Dune" }, { .title = "Exile" } };
	linkGames(games, 3);
	struct GameRecord *const order[] = { &games[1], &games[2], &games[0] };
	const struct GameListFilters filters = { .order = order, .orderCount = 3 };
	struct GameListState state = { .query = "du" };
	struct Rows rows = {0};
	assert(visitGameList(&state, &filters, games, NULL, addRow, &rows).complete);
	assert(rows.count == 1 && rows.games[0] == &games[1]);

	struct GameListTransition clear = changeGameList(&state, GAME_LIST_RESET, "", NULL);
	assert(clear.refresh && !clear.narrows && !state.query[0]);
	struct Rows attempts = {0};
	assert(!visitGameList(&state, &filters, games, clear.reselect, failSecondRow, &attempts).complete);
	assert(attempts.count == 2 && attempts.games[0] == &games[1] && attempts.games[1] == &games[2]);

	rows.count = 0;
	assert(visitGameList(&state, &filters, games, clear.reselect, addRow, &rows).complete);
	assert(rows.count == 3 && rows.games[0] == &games[1] && rows.games[1] == &games[2] && rows.games[2] == &games[0]);
}

int main(void)
{
	checkSearchTitles();
	checkNarrowing();
	checkWideningFailure();
	checkNumberedTitles();
	checkSearch();
	checkLiveChoiceBelowThreshold();
	checkSearchChoiceHold();
	checkSearchKeys();
	checkStaleWindowInput();
	checkClearFilters();
	checkStatus();
	checkMembership();
	checkGameCommands();
	checkViews();
	checkRecentRanks();
	puts("PASS: game list transitions, views, visible identities, selection and play history ranks");
	return 0;
}
