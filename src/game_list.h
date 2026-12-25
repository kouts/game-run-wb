#ifndef GAME_LIST_H
#define GAME_LIST_H

#include <stddef.h>
#include <exec/types.h>

#include "library_games.h"

enum { MIN_TITLE_FILTER_CHARS = 2 };

enum LibraryView {
	LIBRARY_VIEW_ALL = 0,
	LIBRARY_VIEW_FAVOURITES,
	LIBRARY_VIEW_RECENTLY_PLAYED,
	LIBRARY_VIEW_UNPLAYED,
	/* Only hidden games, which every other view leaves out. */
	LIBRARY_VIEW_HIDDEN,
	LIBRARY_VIEW_COUNT
};

struct GameListState
{
	char query[GAME_TITLE_CAPACITY];
	BOOL searchOnEnter;
};

enum GameListEvent {
	GAME_LIST_TICK,
	GAME_LIST_SEARCH,
	GAME_LIST_SEARCH_TAB,
	GAME_LIST_FILTER,
	GAME_LIST_RELOAD,
	GAME_LIST_EDIT,
	GAME_LIST_TOOLTYPES,
	/* List again with the applied query, whatever Search holds: a counted launch reordered play history
	 * (reselect the played game), or Right Amiga+H changed the view. */
	GAME_LIST_KEEP_QUERY,
	/* Clear All: apply the empty search. */
	GAME_LIST_RESET
};

/* What the Search field does with a key, from its raw code and qualifier. */
enum SearchKey {
	SEARCH_KEY_NATIVE,	/* string.gadget edits, moves or leaves the field */
	SEARCH_KEY_IGNORE,	/* taken from string.gadget without a command */
	SEARCH_KEY_UP,
	SEARCH_KEY_DOWN,
	SEARCH_KEY_SUBMIT
};
enum SearchKey searchKey(unsigned rawCode, unsigned qualifier);

/* Whether a raw IntuiMessage for the launcher window counts as input, from its Class and Code alone:
 * every GADGETUP, IDCMPUPDATE and MENUPICK, and every RAWKEY but an Escape press, which window.class
 * may consume without calling its IDCMP hook. The same rule counts the messages queued when a launch
 * returns and uses them up again as window.class admits each one. */
BOOL windowGameInput(unsigned long idcmpClass, unsigned code);
/* Called as window.class admits a raw message: uses one remaining stale input if this is input.
 * The result is whether the message counted as stale. */
BOOL takeStaleInput(unsigned long *remaining, unsigned long idcmpClass, unsigned code);

struct GameListTransition
{
	BOOL refresh, reloadChoices;
	/* The query contains the one applied before under the same filters, so rows can only leave. */
	BOOL narrows;
	const struct GameRecord *reselect;
};

struct GameListFilters
{
	const char *genre, *chipset;
	enum LibraryView group;
	/* Visit these games in this order, or the library in its own order when NULL. */
	struct GameRecord *const *order;
	size_t orderCount;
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

/* Whether Clear All has anything to reset: Search text, pending or applied, or a view, Genre or
 * Chipset other than All. Sort order and Details are not filters. */
static inline BOOL gameListFiltered(const struct GameListState *state, const char *pending, unsigned long group,
	size_t genre, size_t chipset)
{
	return pending[0] || state->query[0] || group || genre || chipset;
}

/* Queued keys need the current rows. An arrow's choice holds them until the next edit,
 * including the window drain between Return and launch. */
static inline BOOL searchHoldsRows(const struct GameRecord *chosen, const struct GameRecord *launching,
	unsigned choiceEdits, unsigned edits, BOOL queued)
{
	return ((chosen || launching) && choiceEdits == edits) || queued;
}

/* What the status line says between window events. Reports a command drew stay until this changes. */
enum GameListStatus {
	GAME_LIST_STATUS_COUNT,		/* the count, or why no game is shown */
	GAME_LIST_STATUS_PENDING,	/* explicit Search text that Return has not applied */
	GAME_LIST_STATUS_LIVE_HINT,	/* live Search text below the automatic threshold */
	GAME_LIST_STATUS_SELECT,	/* Search matches, and Down chooses one */
	GAME_LIST_STATUS_PLAY		/* Return in Search would play the chosen row */
};
enum GameListStatus gameListStatus(const struct GameListState *state, const char *pending, BOOL libraryEmpty,
	unsigned long count, BOOL searchPlay);

typedef BOOL (*GameListVisitor)(void *context, struct GameRecord *game, const char *title);

/* Whether a view takes an active game by its flags and play history, before Search, Genre and Chipset.
 * Recently Played takes a game with a rank; visitGameList lists the ten it keeps, newest first. */
BOOL gameInView(const struct GameRecord *game, enum LibraryView group);

const char *gameListTitle(const struct GameRecord *game, char *buffer, size_t size);
/* Whether a displayed title matches the applied query. */
BOOL gameMatchesQuery(const struct GameListState *state, const char *title);
struct GameListTransition changeGameList(struct GameListState *state, enum GameListEvent event,
	const char *search, const struct GameRecord *edited);
struct GameListRows visitGameList(const struct GameListState *state, const struct GameListFilters *filters,
	struct GameRecord *games, const struct GameRecord *reselect, GameListVisitor visit, void *context);
/*
 * Return the games in displayed title order, with equal titles in library order, and update
 * their ranks. Committed removals are left out. The caller owns the array, NULL without memory.
 */
struct GameRecord **orderGameTitles(struct GameRecord *games, size_t *count);

#endif
