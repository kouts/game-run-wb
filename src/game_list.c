#include "format_text.h"

/* Membership, search and refresh rules for the game list. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ascii_text.h"
#include "game_list.h"
#include "library_games.h"
#include "session_choices.h"
#include "text_utilities.h"

const char *gameListTitle(const struct GameRecord *game, char *buffer, size_t size)
{
	if (game->customTitle[0])
		return game->customTitle;
	if (game->instance <= 0)
		return game->title;
	/* Avoid the formatter's per-byte callback when comparing and displaying common duplicate titles. */
	size_t length = strlen(game->title);
	if (game->instance < 10 && length + sizeof(" [0]") <= size)
	{
		memcpy(buffer, game->title, length);
		memcpy(buffer + length, " [0]", sizeof(" [0]"));
		buffer[length + 2] += game->instance;
	}
	else
		formatText(buffer, size, "%s [%ld]", game->title, (long)game->instance);
	return buffer;
}

BOOL gameMatchesQuery(const struct GameListState *state, const char *title)
{
	return !*state->query || findTextIgnoringCase(title, state->query);
}

struct GameListTransition changeGameList(struct GameListState *state, enum GameListEvent event,
	const char *search, const struct GameRecord *edited)
{
	/* Only implicit live updates need two characters. */
	BOOL draft = !state->searchOnEnter && search[0] && strlen(search) < MIN_TITLE_FILTER_CHARS;
	switch (event)
	{
		case GAME_LIST_RESET:
			draft = FALSE;
			break;
		case GAME_LIST_KEEP_QUERY:
			return (struct GameListTransition) { .refresh = TRUE, .reselect = edited };
		case GAME_LIST_TOOLTYPES:
		case GAME_LIST_EDIT:
		case GAME_LIST_RELOAD:
			return (struct GameListTransition) {
				.refresh = TRUE, .reloadChoices = TRUE,
				.reselect = event == GAME_LIST_RELOAD ? NULL : edited
			};
		case GAME_LIST_TICK:
			if (state->searchOnEnter || !strcmp(search, state->query))
				return (struct GameListTransition) {0};
			break;
		case GAME_LIST_SEARCH_TAB:
			if (state->searchOnEnter)
				return (struct GameListTransition) {0};
			break;
		case GAME_LIST_FILTER:
			/* A choice keeps the last applied query while the live draft is short. */
			if (draft)
				return (struct GameListTransition) { .refresh = TRUE };
			break;
		default:
			break;
	}
	if (draft && event != GAME_LIST_SEARCH)
		return (struct GameListTransition) {0};
	/* A choice or Clear All can add rows whatever the text does. */
	BOOL narrows = event <= GAME_LIST_SEARCH_TAB && *state->query && findTextIgnoringCase(search, state->query);
	copyText(state->query, search, sizeof(state->query));
	return (struct GameListTransition) { .refresh = TRUE, .narrows = narrows };
}

enum GameListStatus gameListStatus(const struct GameListState *state, const char *pending, BOOL libraryEmpty,
	unsigned long count, BOOL searchPlay)
{
	/* An empty library explains itself first, whatever is typed. */
	if (libraryEmpty)
		return GAME_LIST_STATUS_COUNT;
	/* Return plays the chosen row, whatever draft Search holds. */
	if (searchPlay && count)
		return GAME_LIST_STATUS_PLAY;
	if (strcmp(pending, state->query))
	{
		if (state->searchOnEnter)
			return GAME_LIST_STATUS_PENDING;
		/* A one-letter live draft waits for a second letter or Return. */
		if (pending[0] && strlen(pending) < MIN_TITLE_FILTER_CHARS)
			return GAME_LIST_STATUS_LIVE_HINT;
		return GAME_LIST_STATUS_COUNT;
	}
	if (!count || !state->query[0])
		return GAME_LIST_STATUS_COUNT;
	return GAME_LIST_STATUS_SELECT;
}

enum SearchKey searchKey(unsigned rawCode, unsigned qualifier)
{
	/* Shift, Control, Alt and Amiga keys. Caps Lock, keypad, repeat and buttons do not count. */
	enum { MODIFIERS = 0x00fb, REPEAT = 0x0200 };
	if (qualifier & MODIFIERS)
		return SEARCH_KEY_NATIVE;
	switch (rawCode)
	{
		case 0x4c:
			return SEARCH_KEY_UP;
		case 0x4d:
			return SEARCH_KEY_DOWN;
		case 0x44:
		case 0x43:
			return qualifier & REPEAT ? SEARCH_KEY_IGNORE : SEARCH_KEY_SUBMIT;
		default:
			return SEARCH_KEY_NATIVE;
	}
}

BOOL windowGameInput(unsigned long idcmpClass, unsigned code)
{
	enum { GADGETUP = 0x40, MENUPICK = 0x100, RAWKEY = 0x400, IDCMPUPDATE = 0x800000, ESCAPE = 0x45 };
	switch (idcmpClass)
	{
		case GADGETUP:
		case MENUPICK:
		case IDCMPUPDATE:
			return TRUE;
		case RAWKEY:
			return code != ESCAPE;
		default:
			return FALSE;
	}
}

BOOL takeStaleInput(unsigned long *remaining, unsigned long idcmpClass, unsigned code)
{
	if (!*remaining || !windowGameInput(idcmpClass, code))
		return FALSE;
	--*remaining;
	return TRUE;
}

BOOL gameInView(const struct GameRecord *game, enum LibraryView group)
{
	if ((game->hidden != 0) != (group == LIBRARY_VIEW_HIDDEN))
		return FALSE;
	switch (group)
	{
		case LIBRARY_VIEW_FAVOURITES:
			return game->favourite != 0;
		case LIBRARY_VIEW_RECENTLY_PLAYED:
			return game->recentlyPlayed != 0;
		case LIBRARY_VIEW_UNPLAYED:
			return game->playCount <= 0;
		default:
			return TRUE;
	}
}

static BOOL genreInFilter(const char *genre, const char *filter)
{
	size_t length = topLevelGenreLength(genre);
	return strlen(filter) == length && !strncmp(genre, filter, length);
}

struct GameListRows visitGameList(const struct GameListState *state, const struct GameListFilters *filters,
	struct GameRecord *games, const struct GameRecord *reselect, GameListVisitor visit, void *context)
{
	const struct GameRecord *selected = NULL;
	struct GameRecord *const *order = filters->order;
	size_t next = 0, count = filters->orderCount;
	/* Recently Played lists its ten games newest first. */
	struct GameRecord *recent[RECENT_GAMES];
	if (filters->group == LIBRARY_VIEW_RECENTLY_PLAYED)
	{
		count = gatherRecentGames(games, recent);
		order = recent;
	}
	struct GameRecord *game = order ? (count ? order[0] : NULL) : games;
	for (; game; game = order ? (++next < count ? order[next] : NULL) : game->next)
	{
		if (!gameIsActive(game) || !gameInView(game, filters->group))
			continue;
		if (filters->genre && !genreInFilter(canonicalGenre(game->genre), filters->genre))
			continue;
		if (filters->chipset && strcmp(game->chipset, filters->chipset))
			continue;
		char buffer[GAME_TITLE_CAPACITY];
		const char *title = gameListTitle(game, buffer, sizeof(buffer));
		if (!gameMatchesQuery(state, title))
			continue;
		if (!visit(context, game, title))
			return (struct GameListRows) {0};
		if (game == reselect)
			selected = game;
	}
	return (struct GameListRows) { .complete = TRUE, .selected = selected };
}

static const char *preferredTitle(const struct GameRecord *game)
{
	return game->customTitle[0] ? game->customTitle : game->title;
}

/* Compare the displayed titles, then library order, which titleRank holds during a sort. */
static __attribute__((noinline)) int compareGames(const struct GameRecord *a, const struct GameRecord *b)
{
	const unsigned char *left = (const unsigned char *)preferredTitle(a);
	const unsigned char *right = (const unsigned char *)preferredTitle(b);
	while (*left && *left == *right)
	{
		left++;
		right++;
	}
	int order = (int)*left - *right;
	if (!*left || !*right)
	{
		/* Only an instance number after the shorter title can still change the result. */
		char buffers[2][GAME_TITLE_CAPACITY];
		order = strcmp(gameListTitle(a, buffers[0], sizeof(buffers[0])),
			gameListTitle(b, buffers[1], sizeof(buffers[1])));
	}
	return order ? order : (int)(a->titleRank - b->titleRank);
}

struct GameRecord **orderGameTitles(struct GameRecord *games, size_t *size)
{
	size_t count = 0;
	for (const struct GameRecord *game = games; game; game = game->next)
		count += game->deleted != GAME_SCAN_UNSEEN;
	*size = count;
	struct GameRecord **ordered = calloc(count + count / 2, sizeof(*ordered)), **gap = ordered;
	if (!ordered)
		return NULL;
	/* Place each game by its last rank, then fill the gaps with the others. */
	for (struct GameRecord *game = games; game; game = game->next)
	{
		size_t rank = game->titleRank - 1u;
		if (game->deleted == GAME_SCAN_UNSEEN || rank >= count || ordered[rank])
			game->titleRank = 0;
		else
			ordered[rank] = game;
	}
	unsigned int ordinal = 0;
	for (struct GameRecord *game = games; game; game = game->next)
	{
		/* Committed removals are freed after the next refresh. */
		if (game->deleted == GAME_SCAN_UNSEEN)
			continue;
		if (!game->titleRank)
		{
			while (*gap)
				gap++;
			*gap = game;
		}
		game->titleRank = ++ordinal;
	}
	sortGames(ordered, count, ordered + count, compareGames);
	for (size_t rank = 0; rank < count; rank++)
		ordered[rank]->titleRank = rank + 1;
	return ordered;
}
