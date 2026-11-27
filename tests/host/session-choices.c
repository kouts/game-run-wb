#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gameList.h"
#include "sessionChoices.h"
#include "libraryCodec.h"
#include "libraryGames.h"
#include "libraryCodec.h"

#ifdef NDEBUG
#error "The session choices test requires assertions"
#endif

#undef calloc
#undef realloc
#undef fgets
#undef ferror
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
char *fgets(char *, int, FILE *);
int ferror(FILE *);

static const char genreFixturePath[] = "PROGDIR:genres";

static int allocationsBeforeFailure = -1;
static int readsBeforeFailure = -1;
static BOOL failSuggestionAllocation;
static BOOL failEditor;

char *choiceTestGets(char *line, int size, FILE *file)
{
	if (readsBeforeFailure == 0)
		return NULL;
	if (readsBeforeFailure > 0)
		readsBeforeFailure--;
	if (failSuggestionAllocation)
		allocationsBeforeFailure = 0;
	return fgets(line, size, file);
}

int choiceTestReadError(FILE *file)
{
	return readsBeforeFailure == 0 || ferror(file);
}

void *choiceTestRealloc(void *memory, size_t size)
{
	if (allocationsBeforeFailure == 0)
		return NULL;
	if (allocationsBeforeFailure > 0)
		allocationsBeforeFailure--;
	return realloc(memory, size);
}

void *choiceTestCalloc(size_t count, size_t size)
{
	return failEditor ? NULL : calloc(count, size);
}

static void linkGames(struct GameRecord *games, size_t count)
{
	for (size_t index = 0; index + 1 < count; index++)
		games[index].next = &games[index + 1];
}

static void expectChoices(const struct SessionChoiceList *list, const char *const *expected)
{
	assert(!sessionChoiceValue(list, 0));
	size_t index = 0;
	while (expected[index])
	{
		const char *value = sessionChoiceValue(list, index + 1);
		assert(value && !strcmp(value, expected[index]));
		index++;
	}
	assert(index == list->count && !sessionChoiceValue(list, index + 1));
}

static void expectSelected(const struct SessionChoiceList *list, const char *value)
{
	const char *selected = sessionChoiceValue(list, list->selected);
	if (value)
		assert(selected && !strcmp(selected, value));
	else
		assert(!list->selected && !selected);
}

static void selectChoice(struct SessionChoiceList *list, const char *value)
{
	for (size_t index = 1; index <= list->count; index++)
		if (!strcmp(sessionChoiceValue(list, index), value))
		{
			assert(chooseSessionValue(list, index));
			return;
		}
	assert(!"Requested filter choice missing");
}

static void expectEditor(const struct GenreChoices *choices, const char *const *expected, ULONG selected)
{
	size_t index = 0;
	while (expected[index])
	{
		assert(index < choices->count && !strcmp(choices->labels[index], expected[index]));
		index++;
	}
	assert(index == choices->count && !choices->labels[index] && choices->selected == selected);
}

static void writeGenres(const char *contents)
{
	FILE *file = fopen(genreFixturePath, "wb");
	assert(file && fputs(contents, file) >= 0 && fclose(file) == 0);
}

static BOOL expectRow(void *context, struct GameRecord *game, const char *title, BOOL prepend)
{
	const char *const **expected = context;
	assert(game && **expected && !strcmp(title, **expected) && !prepend);
	(*expected)++;
	return TRUE;
}

static void expectFilteredRows(const struct SessionChoices *choices, struct GameRecord *games, BOOL hidden,
	const char *const *expected)
{
	struct GameListState state = { .hiddenOnly = hidden };
	struct GameListFilters filters = {
		.genre = selectedSessionGenre(choices),
		.chipset = sessionChoiceValue(&choices->chipsets, choices->chipsets.selected),
		.group = LIBRARY_VIEW_ALL
	};
	assert(visitGameList(&state, &filters, games, NULL, expectRow, &expected).complete);
	assert(!*expected);
}

static void checkBundledGenreMerge(void)
{
	struct SessionChoices choices = {0};
	struct GameRecord games[] = {
		{ .title = "Table", .genre = "Pinball" },
		{ .title = "Cabinet", .genre = "Arcade" },
		{ .title = "Custom", .genre = "pinball" },
		{ .title = "Deleted", .genre = "Deleted Only", .deleted = 1 }
	};
	linkGames(games, sizeof(games) / sizeof(games[0]));
	assert(refreshSessionChoices(&choices, games, TRUE, TRUE));
	expectChoices(&choices.genres, (const char *[]) {
		"Adventure", "Arcade", "Game demo", "Pinball", "Platformer", "Puzzle", "Racing",
		"Role-playing", "Shoot 'em up", "Sports", "Strategy", "Unknown", "pinball", NULL
	});

	selectChoice(&choices.genres, "Arcade");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Cabinet", NULL });
	selectChoice(&choices.genres, "Pinball");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Table", NULL });
	selectChoice(&choices.genres, "Game demo");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { NULL });

	struct GenreChoices editor;
	assert(loadSessionGenreChoices(&choices, games, &editor, "Game demo", "Unspecified"));
	assert(editor.selected && !strcmp(sessionGenreEditText(&editor, editor.selected), "Game demo"));
	free(editor.labels);
	freeSessionChoices(&choices);
	assert(remove(genreFixturePath) == 0);
}

static void checkSourcesAndUnset(void)
{
	struct SessionChoices choices = {0};
	struct GameRecord games[] = {
		{ .title = "Visible", .genre = "Arcade", .chipset = "ECS" },
		{ .title = "Blank", .chipset = "AGA" },
		{ .title = "Legacy", .genre = "Unknown", .chipset = "AGA" },
		{ .title = "Literal translation", .genre = "Inconnu", .chipset = "aga" },
		{ .title = "Lowercase", .genre = "arcade" },
		{ .title = "Hidden", .genre = "Hidden Genre", .chipset = "CD32", .hidden = 1 },
		{ .title = "Deleted", .genre = "Deleted Genre", .chipset = "CDTV", .deleted = 1 }
	};
	linkGames(games, sizeof(games) / sizeof(games[0]));

	char longest[GAME_GENRE_CAPACITY];
	memset(longest, 'z', sizeof(longest) - 1);
	longest[sizeof(longest) - 1] = '\0';
	FILE *file = fopen(genreFixturePath, "wb");
	assert(file && fprintf(file, "# Suggestions\n\r\nFile Genre\r\nArcade\nUnknown\n%s\r\n", longest) > 0);
	for (size_t index = 0; index < GAME_GENRE_CAPACITY; index++)
		assert(fputc('b', file) != EOF);
	assert(fputs("\n", file) >= 0);
	for (size_t index = 0; index < GAME_GENRE_CAPACITY + 2; index++)
		assert(fputc('a', file) != EOF);
	assert(fputs("Ghost Tail\nLast Genre", file) >= 0 && fclose(file) == 0);

	assert(refreshSessionChoices(&choices, games, TRUE, TRUE));
	expectChoices(&choices.genres, (const char *[]) {
		"Arcade", "File Genre", "Hidden Genre", "Inconnu", "Last Genre", "Unknown", "arcade", longest, NULL
	});
	expectChoices(&choices.chipsets, (const char *[]) { "ECS", "AGA", "aga", "CD32", NULL });

	selectChoice(&choices.genres, "Unknown");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Blank", "Legacy", NULL });
	selectChoice(&choices.genres, "Inconnu");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Literal translation", NULL });
	assert(chooseSessionValue(&choices.genres, 0));
	selectChoice(&choices.chipsets, "CD32");
	expectFilteredRows(&choices, games, TRUE, (const char *[]) { "Hidden", NULL });

	struct GenreChoices editor;
	assert(loadSessionGenreChoices(&choices, games, &editor, "", "Inconnu"));
	expectEditor(&editor, (const char *[]) {
		"[1] Inconnu", "Arcade", "File Genre", "Hidden Genre", "Inconnu", "Last Genre", "arcade", longest, NULL
	}, 0);
	assert(!strcmp(genreLabel("", "Inconnu"), "Inconnu"));
	assert(!strcmp(genreLabel("Unknown", "Unbekannt"), "Unbekannt"));
	assert(!strcmp(genreLabel("Inconnu", "Unbekannt"), "Inconnu"));
	assert(!strcmp(canonicalGenre(sessionGenreEditText(&editor, 0)), "Unknown"));
	assert(!strcmp(canonicalGenre(sessionGenreEditText(&editor, 4)), "Inconnu"));
	free(editor.labels);

	assert(loadSessionGenreChoices(&choices, games, &editor, "Inconnu", "Unbekannt"));
	assert(editor.selected == 4 && !strcmp(editor.labels[0], "Unbekannt"));
	free(editor.labels);
	assert(remove(genreFixturePath) == 0);
	freeSessionChoices(&choices);
}

static void checkLocalizedRoundTrip(void)
{
	static const char *const locales[] = {
		"Inconnu", "Unbekannt", "Non pr\351cis\351", "Keine Angabe", "Unspecified"
	};
	static const char *const values[] = {
		"", "Unknown", "Inconnu", "Unbekannt", "Non pr\351cis\351", "Keine Angabe", "[Inconnu]", "[2] Inconnu",
		"All Genres", "[1] All Genres Extra", "[2] All Genres", "Tous les genres", "[Tous les genres"
	};
	for (size_t locale = 0; locale < sizeof(locales) / sizeof(locales[0]); locale++)
	{
		struct SessionChoices choices = {0};
		for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++)
		{
			struct GameRecord *record = calloc(1, sizeof(*record));
			assert(record);
			snprintf(record->title, sizeof(record->title), "Record %lu", (unsigned long)i);
			snprintf(record->path, sizeof(record->path), "Games:Item%lu.slave", (unsigned long)i);
			strcpy(record->genre, values[i]);
			gameLibraryAppend(&liveGameLibrary, record);
		}
		struct GameRecord *games = liveGameLibrary.first;
		assert(refreshSessionChoices(&choices, games, TRUE, TRUE));
		assert(!selectedSessionGenre(&choices));
		selectChoice(&choices.genres, "Unknown");
		expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Record 0", "Record 1", NULL });

		char caption[CHOICE_CAPTION_SIZE];
		const char *unset = sessionUnsetGenreLabel(&choices.genres, locales[locale], caption);
		if (locale == 0)
			assert(!strcmp(unset, "[3] Inconnu"));
		if (locale == 4)
			assert(!strcmp(unset, "Unspecified"));
		if (locale < 4)
		{
			assert(strcmp(unset, locales[locale]) && strcmp(unset, "All Genres"));
			selectChoice(&choices.genres, locales[locale]);
			const struct GameRecord *literal = games->next->next;
			for (size_t i = 0; i < locale; i++)
				literal = literal->next;
			expectFilteredRows(&choices, games, FALSE, (const char *[]) { literal->title, NULL });
		}
		char allCaption[CHOICE_CAPTION_SIZE];
		assert(!strcmp(sessionAllChoiceLabel(&choices.genres, "All Genres", unset, allCaption),
			locale == 4 ? "[3] All Genres" : "[4] All Genres"));
		assert(!strcmp(sessionAllChoiceLabel(&choices.genres, "Tous les genres", unset, allCaption),
			locale == 4 ? "[3] Tous les genres" : "[4] Tous les genres"));
		if (locale == 0)
			assert(!strcmp(sessionAllChoiceLabel(&choices.genres, unset, unset, allCaption), "[4] [3] Inconnu"));
		selectChoice(&choices.genres, "All Genres");
		expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Record 8", NULL });
		selectChoice(&choices.genres, "Tous les genres");
		expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Record 11", NULL });
		assert(chooseSessionValue(&choices.genres, 0) && !selectedSessionGenre(&choices));
		for (struct GameRecord *game = games; game; game = game->next)
		{
			struct GenreChoices editor;
			assert(loadSessionGenreChoices(&choices, games, &editor, game->genre, locales[locale]));
			assert(!strcmp(editor.labels[0], unset));
			assert(!strcmp(genreLabel(game->genre, unset), editor.labels[editor.selected]));
			const char *value = canonicalGenre(sessionGenreEditText(&editor, editor.selected));
			strcpy(game->genre, value);
			free(editor.labels);
		}
		freeSessionChoices(&choices);

		FILE *saved = tmpfile();
		assert(saved && writeLibraryRecords(saved));
		gameLibraryClear(&liveGameLibrary);
		rewind(saved);
		BOOL skipped = FALSE;
		assert(readLibraryRecords(saved, &skipped) == 0 && !skipped && fclose(saved) == 0);
		games = liveGameLibrary.first;
		assert(refreshSessionChoices(&choices, games, TRUE, TRUE));
		for (size_t reopened = 0; reopened < sizeof(locales) / sizeof(locales[0]); reopened++)
		{
			const struct GameRecord *game = games;
			for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++, game = game->next)
			{
				struct GenreChoices editor;
				assert(game && !strcmp(game->genre, canonicalGenre(values[i])));
				assert(loadSessionGenreChoices(&choices, games, &editor, game->genre, locales[reopened]));
				assert(!strcmp(canonicalGenre(sessionGenreEditText(&editor, editor.selected)), game->genre));
				free(editor.labels);
			}
			assert(!game);
		}
		freeSessionChoices(&choices);
		gameLibraryClear(&liveGameLibrary);
	}
}

static void checkAllChipsetCollision(void)
{
	struct SessionChoices choices = {0};
	struct GameRecord games[] = {
		{ .title = "Game without chipset" },
		{ .title = "English literal", .chipset = "All Chipsets" },
		{ .title = "German literal", .chipset = "Alle Chips\344tze" },
		{ .title = "Bracketed literal", .chipset = "[1] All Chips" }
	};
	linkGames(games, sizeof(games) / sizeof(games[0]));
	assert(refreshSessionChoices(&choices, games, TRUE, TRUE));
	char caption[CHOICE_CAPTION_SIZE];
	assert(!strcmp(sessionAllChoiceLabel(&choices.chipsets, "All Chipsets", NULL, caption), "[2] All Chipsets"));
	assert(!strcmp(sessionAllChoiceLabel(&choices.chipsets, "Alle Chips\344tze", NULL, caption),
		"[2] Alle Chips\344tze"));
	selectChoice(&choices.chipsets, "All Chipsets");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "English literal", NULL });
	selectChoice(&choices.chipsets, "Alle Chips\344tze");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "German literal", NULL });
	assert(chooseSessionValue(&choices.chipsets, 0));
	expectFilteredRows(&choices, games, FALSE, (const char *[]) {
		"Game without chipset", "English literal", "German literal", "Bracketed literal", NULL
	});
	freeSessionChoices(&choices);
}

static void checkSelectionAcrossChanges(void)
{
	struct SessionChoices choices = {0};
	struct GameRecord before[] = {
		{ .title = "A", .genre = "Arcade", .chipset = "ECS" },
		{ .title = "B", .genre = "Strategy", .chipset = "AGA" }
	};
	linkGames(before, 2);
	assert(refreshSessionChoices(&choices, before, TRUE, TRUE));
	selectChoice(&choices.genres, "Strategy");
	selectChoice(&choices.chipsets, "AGA");
	assert(!chooseSessionValue(&choices.genres, 2));
	assert(!chooseSessionValue(&choices.chipsets, 99));

	/* A rename keeps the filter. A scan moves both selected values to new positions. */
	strcpy(before[1].title, "Renamed");
	assert(refreshSessionChoices(&choices, before, TRUE, FALSE));
	expectFilteredRows(&choices, before, FALSE, (const char *[]) { "Renamed", NULL });
	struct GameRecord after[] = {
		{ .title = "Scanned", .genre = "Strategy", .chipset = "AGA" },
		{ .title = "A", .genre = "Tabletop", .chipset = "ECS" }
	};
	linkGames(after, 2);
	assert(refreshSessionChoices(&choices, after, TRUE, TRUE));
	assert(choices.genres.selected == 1 && choices.chipsets.selected == 1);
	expectSelected(&choices.genres, "Strategy");
	expectSelected(&choices.chipsets, "AGA");
	expectFilteredRows(&choices, after, FALSE, (const char *[]) { "Scanned", NULL });

	strcpy(after[0].genre, "Puzzle");
	writeGenres("Strategy\n");
	assert(refreshSessionChoices(&choices, after, TRUE, FALSE));
	expectSelected(&choices.genres, "Strategy");
	expectFilteredRows(&choices, after, FALSE, (const char *[]) { NULL });
	assert(remove(genreFixturePath) == 0);
	assert(refreshSessionChoices(&choices, after, TRUE, FALSE));
	expectChoices(&choices.genres, (const char *[]) { "Puzzle", "Tabletop", "Unknown", NULL });
	expectSelected(&choices.genres, NULL);
	expectSelected(&choices.chipsets, "AGA");
	after[0].deleted = 1;
	assert(refreshSessionChoices(&choices, after, TRUE, TRUE));
	expectChoices(&choices.chipsets, (const char *[]) { "ECS", NULL });
	expectSelected(&choices.chipsets, NULL);
	expectFilteredRows(&choices, after, FALSE, (const char *[]) { "A", NULL });
	assert(refreshSessionChoices(&choices, before, TRUE, TRUE));
	expectSelected(&choices.genres, NULL);
	expectSelected(&choices.chipsets, NULL);
	freeSessionChoices(&choices);
}

static void checkDeferredEditor(void)
{
	struct SessionChoices choices = {0};
	struct GameRecord game = { .title = "", .customTitle = "", .genre = "Initial", .chipset = "OCS" };
	writeGenres("Unused File Genre\n");
	assert(refreshSessionChoices(&choices, &game, FALSE, TRUE));
	assert(!choices.genres.count);
	expectChoices(&choices.chipsets, (const char *[]) { "OCS", NULL });
	writeGenres("First Editor File\n");

	/* Loading genres on demand must leave the current chipset choices alone. */
	strcpy(game.chipset, "ECS");
	struct GenreChoices editor;
	assert(loadSessionGenreChoices(&choices, &game, &editor, game.genre, "Unknown"));
	expectEditor(&editor, (const char *[]) { "Unknown", "First Editor File", "Initial", NULL }, 2);
	expectChoices(&choices.chipsets, (const char *[]) { "OCS", NULL });
	strcpy(game.chipset, "OCS");
	free(editor.labels);

	strcpy(game.genre, "Edited");
	writeGenres("Edited File\n");
	assert(refreshSessionChoices(&choices, &game, FALSE, FALSE));
	assert(loadSessionGenreChoices(&choices, &game, &editor, game.genre, "Unknown"));
	expectEditor(&editor, (const char *[]) { "Unknown", "Edited", "Edited File", NULL }, 1);
	free(editor.labels);

	selectChoice(&choices.genres, "Edited");
	strcpy(game.genre, "Scanned");
	writeGenres("At Scan\n");
	assert(refreshSessionChoices(&choices, &game, FALSE, TRUE));
	expectSelected(&choices.genres, "Edited");
	assert(!selectedSessionGenre(&choices));
	expectFilteredRows(&choices, &game, FALSE, (const char *[]) { game.title, NULL });
	strcpy(game.genre, "First Post-scan Editor");
	assert(refreshSessionChoices(&choices, &game, FALSE, FALSE));
	writeGenres("After Scan\n");
	assert(loadSessionGenreChoices(&choices, &game, &editor, game.genre, "Unknown"));
	expectEditor(&editor, (const char *[]) { "Unknown", "After Scan", "First Post-scan Editor", NULL }, 2);
	expectSelected(&choices.genres, NULL);
	free(editor.labels);
	assert(activateSessionGenreFilter(&choices, &game) && !selectedSessionGenre(&choices));

	struct GameRecord other = { .title = "Other game", .customTitle = "", .genre = "Other", .chipset = "" };
	game.next = &other;
	selectChoice(&choices.genres, game.genre);
	assert(refreshSessionChoices(&choices, &game, FALSE, TRUE));
	expectFilteredRows(&choices, &game, FALSE, (const char *[]) { game.title, other.title, NULL });
	/* Cancel frees the editor labels while leaving the attached All rows valid. */
	assert(loadSessionGenreChoices(&choices, &game, &editor, game.genre, "Unknown"));
	free(editor.labels);
	expectSelected(&choices.genres, game.genre);
	expectFilteredRows(&choices, &game, FALSE, (const char *[]) { game.title, other.title, NULL });
	assert(activateSessionGenreFilter(&choices, &game));
	expectFilteredRows(&choices, &game, FALSE, (const char *[]) { game.title, NULL });
	assert(remove(genreFixturePath) == 0);
	freeSessionChoices(&choices);
}

static void checkOptionalReadFailure(void)
{
	struct SessionChoices choices = {0};
	struct GameRecord game = { .title = "Playable", .customTitle = "", .genre = "Installed", .chipset = "ECS" };
	assert(refreshSessionChoices(&choices, &game, TRUE, TRUE));
	selectChoice(&choices.genres, "Installed");
	selectChoice(&choices.chipsets, "ECS");
	expectFilteredRows(&choices, &game, FALSE, (const char *[]) { "Playable", NULL });
	expectChoices(&choices.genres, (const char *[]) { "Installed", "Unknown", NULL });

	writeGenres("Partial Suggestion\nAnother Suggestion\n");
	readsBeforeFailure = 1;
	assert(refreshSessionChoices(&choices, &game, TRUE, TRUE));
	readsBeforeFailure = -1;
	expectChoices(&choices.genres, (const char *[]) { "Installed", "Unknown", NULL });
	expectSelected(&choices.genres, "Installed");
	expectSelected(&choices.chipsets, "ECS");
	expectFilteredRows(&choices, &game, FALSE, (const char *[]) { "Playable", NULL });

	/* Fail the first suggestion allocation regardless of the list allocation order. */
	failSuggestionAllocation = TRUE;
	assert(!refreshSessionChoices(&choices, &game, TRUE, TRUE));
	assert(allocationsBeforeFailure == 0);
	failSuggestionAllocation = FALSE;
	allocationsBeforeFailure = -1;
	assert(choices.genresCurrent && choices.genreFilterActive);
	expectChoices(&choices.genres, (const char *[]) { "Installed", "Unknown", NULL });
	expectSelected(&choices.genres, "Installed");
	expectSelected(&choices.chipsets, "ECS");
	expectFilteredRows(&choices, &game, FALSE, (const char *[]) { "Playable", NULL });
	assert(remove(genreFixturePath) == 0);
	freeSessionChoices(&choices);
}

static void checkOwnedValues(void)
{
	struct SessionChoices choices = {0};
	struct GameRecord *game = malloc(sizeof(*game));
	assert(game);
	*game = (struct GameRecord) { .title = "Old record", .genre = "Genre", .chipset = "Chipset" };
	assert(refreshSessionChoices(&choices, game, TRUE, TRUE));
	selectChoice(&choices.genres, "Genre");
	selectChoice(&choices.chipsets, "Chipset");
	free(game);
	expectSelected(&choices.genres, "Genre");
	expectSelected(&choices.chipsets, "Chipset");
	struct GameRecord replacement = { .title = "Replacement", .customTitle = "", .genre = "Genre", .chipset = "Chipset" };
	assert(refreshSessionChoices(&choices, &replacement, TRUE, TRUE));
	expectFilteredRows(&choices, &replacement, FALSE, (const char *[]) { "Replacement", NULL });
	replacement.deleted = TRUE;
	assert(refreshSessionChoices(&choices, &replacement, TRUE, TRUE));
	expectSelected(&choices.genres, NULL);
	expectSelected(&choices.chipsets, NULL);
	expectFilteredRows(&choices, &replacement, FALSE, (const char *[]) { NULL });
	freeSessionChoices(&choices);
}

static void checkRefreshFailure(void)
{
	struct SessionChoices choices = {0};
	struct GameRecord game = { .genre = "Original", .chipset = "ECS" };
	assert(refreshSessionChoices(&choices, &game, TRUE, TRUE));
	selectChoice(&choices.genres, "Original");
	strcpy(game.genre, "Edited");
	strcpy(game.chipset, "AGA");

	allocationsBeforeFailure = 1;
	assert(!refreshSessionChoices(&choices, &game, TRUE, FALSE));
	expectSelected(&choices.genres, "Original");
	expectChoices(&choices.chipsets, (const char *[]) { "ECS", NULL });
	allocationsBeforeFailure = -1;
	assert(refreshSessionChoices(&choices, &game, TRUE, FALSE));
	expectSelected(&choices.genres, NULL);
	expectChoices(&choices.chipsets, (const char *[]) { "AGA", NULL });

	struct GenreChoices editor;
	failEditor = TRUE;
	assert(!loadSessionGenreChoices(&choices, &game, &editor, game.genre, "Unknown") && !editor.labels);
	failEditor = FALSE;
	assert(loadSessionGenreChoices(&choices, &game, &editor, game.genre, "Unknown"));
	expectEditor(&editor, (const char *[]) { "Unknown", "Edited", NULL }, 1);
	free(editor.labels);
	freeSessionChoices(&choices);
}

int main(void)
{
	checkBundledGenreMerge();
	checkSourcesAndUnset();
	checkLocalizedRoundTrip();
	checkAllChipsetCollision();
	checkSelectionAcrossChanges();
	checkDeferredEditor();
	checkOptionalReadFailure();
	checkOwnedValues();
	checkRefreshFailure();
	puts("PASS: current game and file choices, localized unset genre, filter selection and deferred editor refresh");
	return 0;
}
