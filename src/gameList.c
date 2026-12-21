#include "formatText.h"

/* Membership, search and refresh rules for the game list. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "asciiText.h"
#include "gameList.h"
#include "libraryGames.h"
#include "sessionChoices.h"
#include "textUtilities.h"

const char *gameListTitle(const struct GameRecord *game, char *buffer, size_t size)
{
	if (game->customTitle[0])
		return game->customTitle;
	if (game->instance <= 0)
		return game->title;
	formatText(buffer, size, "%s [%ld]", game->title, (long)game->instance);
	return buffer;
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
	copyText(state->query, search, sizeof(state->query));
	return (struct GameListTransition) { .refresh = TRUE };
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

static struct GameListRows visitRows(const struct GameListState *state, const struct GameListFilters *filters,
	struct GameRecord *games, struct GameRecord *const *order, size_t count,
	const struct GameRecord *reselect, GameListVisitor visit, void *context)
{
	const struct GameRecord *selected = NULL;
	/* Recently Played lists its ten games newest first. Every other view keeps library order. */
	struct GameRecord *recent[RECENT_GAMES];
	size_t next = 0;
	if (!order && filters->group == LIBRARY_VIEW_RECENTLY_PLAYED)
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
		if (!findTextIgnoringCase(title, state->query))
			continue;
		if (!visit(context, game, title))
			return (struct GameListRows) {0};
		if (game == reselect)
			selected = game;
	}
	return (struct GameListRows) { .complete = TRUE, .selected = selected };
}

struct GameListRows visitGameList(const struct GameListState *state, const struct GameListFilters *filters,
	struct GameRecord *games, const struct GameRecord *reselect, GameListVisitor visit, void *context)
{
	return visitRows(state, filters, games, NULL, 0, reselect, visit, context);
}

struct GameListRows visitOrderedGameList(const struct GameListState *state, const struct GameListFilters *filters,
	struct GameRecord *const *order, size_t count, const struct GameRecord *reselect, GameListVisitor visit, void *context)
{
	return visitRows(state, filters, NULL, order, count, reselect, visit, context);
}

struct GameRecord **savedTitleOrder(struct GameRecord *games, size_t *size)
{
	while (games && games->deleted == GAME_SCAN_UNSEEN)
		games = games->next;
	if (!games || !games->titleRank)
		return NULL;
	size_t count = 0;
	for (const struct GameRecord *game = games; game; game = game->next)
		if (game->deleted != GAME_SCAN_UNSEEN)
			count++;
	if (count < 2 || count > MAX_SNAPSHOT_TITLE_RANKS)
		return NULL;

	struct GameRecord **ordered = calloc(count, sizeof(*ordered));
	if (!ordered)
		return NULL;
	unsigned short *ordinals = malloc(count * sizeof(*ordinals));
	if (!ordinals)
		goto invalid;
	size_t ordinal = 0;
	for (struct GameRecord *game = games; game; game = game->next)
	{
		/* Committed removals are outside the saved ranks and are freed after refresh. */
		if (game->deleted == GAME_SCAN_UNSEEN)
			continue;
		size_t rank = game->titleRank - 1u;
		if (rank >= count || ordered[rank])
			goto invalid;
		ordered[rank] = game;
		ordinals[rank] = ordinal++;
	}

	char buffers[2][GAME_TITLE_CAPACITY];
	const char *previous = gameListTitle(ordered[0], buffers[0], sizeof(buffers[0]));
	for (size_t rank = 1; rank < count; rank++)
	{
		const char *title = gameListTitle(ordered[rank], buffers[rank & 1], sizeof(buffers[0]));
		int result = textOrder(previous, title);
		if (result > 0 || (!result && ordinals[rank - 1] > ordinals[rank]))
			goto invalid;
		previous = title;
	}
	free(ordinals);
	*size = count;
	return ordered;

invalid:
	free(ordinals);
	free(ordered);
	return NULL;
}
