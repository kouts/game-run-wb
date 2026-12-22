#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_list.h"
#include "session_choices.h"
#include "library_records_file.h"
#include "library_games.h"
#include "library_codec.h"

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

static const char genreFixturePath[] = "PROGDIR:genre-suggestions.txt";

static int allocationsBeforeFailure = -1;
static int readsBeforeFailure = -1;
static BOOL failEditor;

char *choiceTestGets(char *line, int size, FILE *file)
{
	if (readsBeforeFailure == 0)
		return NULL;
	if (readsBeforeFailure > 0)
		readsBeforeFailure--;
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

static BOOL expectRow(void *context, struct GameRecord *game, const char *title)
{
	const char *const **expected = context;
	assert(game && **expected && !strcmp(title, **expected));
	(*expected)++;
	return TRUE;
}

static void expectFilteredRows(const struct SessionChoices *choices, struct GameRecord *games, BOOL hidden,
	const char *const *expected)
{
	struct GameListState state = {0};
	struct GameListFilters filters = {
		.genre = sessionChoiceValue(&choices->genres, choices->genres.selected),
		.chipset = sessionChoiceValue(&choices->chipsets, choices->chipsets.selected),
		.group = hidden ? LIBRARY_VIEW_HIDDEN : LIBRARY_VIEW_ALL
	};
	assert(visitGameList(&state, &filters, games, NULL, expectRow, &expected).complete);
	assert(!*expected);
}

static void checkEmptyAndMissingChoices(void)
{
	struct SessionChoices choices = {0};
	const char *const empty[] = { NULL };
	struct GameRecord games[] = {
		{ .title = "Hidden", .hidden = 1, .genre = "Unknown" },
		{ .title = "Standalone", .deleted = GAME_STANDALONE },
		{ .genre = "Removed Genre", .chipset = "Removed Chipset", .deleted = GAME_SCAN_UNSEEN },
		{ .genre = "Other Genre", .chipset = "Other Chipset", .deleted = 1 }
	};
	linkGames(games, sizeof(games) / sizeof(games[0]));
	assert(refreshSessionChoices(&choices, NULL));
	expectChoices(&choices.genres, empty);
	expectChoices(&choices.chipsets, empty);
	char caption[CHOICE_CAPTION_SIZE];
	assert(!sessionUnsetChoiceLabel(&choices.genres, "Unknown", "Unspecified", caption));
	assert(!sessionUnsetChoiceLabel(&choices.chipsets, "", "Unspecified", caption));
	struct GenreChoices editor;
	assert(loadSessionGenreChoices(&choices, &editor, "", "Unspecified"));
	expectEditor(&editor, (const char *[]) { "Unspecified", NULL }, 0);
	assert(!*sessionGenreEditText(&editor, 0));
	freeGenreChoices(&editor);

	assert(refreshSessionChoices(&choices, games));
	expectChoices(&choices.genres, (const char *[]) { "Unknown", NULL });
	expectChoices(&choices.chipsets, (const char *[]) { "", NULL });
	assert(!strcmp(sessionUnsetChoiceLabel(&choices.genres, "Unknown", "Unspecified", caption), "Unspecified"));
	assert(!strcmp(sessionUnsetChoiceLabel(&choices.chipsets, "", "Unspecified", caption), "Unspecified"));
	selectChoice(&choices.genres, "Unknown");
	selectChoice(&choices.chipsets, "");
	expectFilteredRows(&choices, games, TRUE, (const char *[]) { "Hidden", NULL });

	strcpy(games[0].genre, "Puzzle");
	strcpy(games[1].genre, "Puzzle");
	strcpy(games[1].chipset, "AGA");
	assert(refreshSessionChoices(&choices, games));
	expectChoices(&choices.genres, (const char *[]) { "Puzzle", NULL });
	expectChoices(&choices.chipsets, (const char *[]) { "AGA", "", NULL });
	expectSelected(&choices.genres, NULL);
	expectSelected(&choices.chipsets, "");
	selectChoice(&choices.genres, "Puzzle");
	selectChoice(&choices.chipsets, "AGA");
	expectFilteredRows(&choices, games, TRUE, empty);
	assert(chooseSessionValue(&choices.chipsets, 0));
	expectFilteredRows(&choices, games, TRUE, (const char *[]) { "Hidden", NULL });
	selectChoice(&choices.chipsets, "");
	strcpy(games[0].chipset, "AGA");
	assert(refreshSessionChoices(&choices, games));
	expectChoices(&choices.chipsets, (const char *[]) { "AGA", NULL });
	expectSelected(&choices.genres, "Puzzle");
	expectSelected(&choices.chipsets, NULL);

	assert(refreshSessionChoices(&choices, games + 2));
	expectChoices(&choices.genres, empty);
	expectChoices(&choices.chipsets, empty);
	freeSessionChoices(&choices);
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
	assert(refreshSessionChoices(&choices, games));
	expectChoices(&choices.genres, (const char *[]) { "Arcade", "Pinball", "pinball", NULL });

	selectChoice(&choices.genres, "Arcade");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Cabinet", NULL });
	selectChoice(&choices.genres, "Pinball");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Table", NULL });
	selectChoice(&choices.genres, "pinball");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Custom", NULL });

	struct GenreChoices editor;
	assert(loadGameInfoGenreChoices(&editor, "Arcade", "Unspecified"));
	assert(editor.count == 145 && editor.selected == 144 && !editor.labels[145]);
	assert(!strcmp(editor.labels[0], "Unspecified") &&
		!strcmp(canonicalGenre(sessionGenreEditText(&editor, 0)), "Unknown"));
	assert(!strcmp(sessionGenreEditText(&editor, editor.selected), "Arcade"));
	FILE *file = fopen(genreFixturePath, "rb");
	assert(file);
	char line[GAME_GENRE_CAPACITY + 1];
	for (size_t i = 1; i < editor.selected; i++)
	{
		assert(fgets(line, sizeof(line), file));
		char *end = strchr(line, '\n');
		assert(end);
		*end = '\0';
		size_t index = 1;
		while (index < editor.selected && strcmp(editor.labels[index], line))
			index++;
		assert(index < editor.selected);
	}
	assert(!fgets(line, sizeof(line), file) && !ferror(file) && fclose(file) == 0);
	freeGenreChoices(&editor);

	assert(loadGameInfoGenreChoices(&editor, "Pinball", "Unspecified"));
	assert(editor.count == 144 && !strcmp(sessionGenreEditText(&editor, editor.selected), "Pinball"));
	freeGenreChoices(&editor);

	assert(loadSessionGenreChoices(&choices, &editor, "pinball", "Unspecified"));
	assert(editor.count == 146 && !strcmp(sessionGenreEditText(&editor, editor.selected), "pinball"));
	freeGenreChoices(&editor);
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

	assert(refreshSessionChoices(&choices, games));
	expectChoices(&choices.genres, (const char *[]) {
		"Arcade", "Hidden Genre", "Inconnu", "Unknown", "arcade", NULL
	});
	expectChoices(&choices.chipsets, (const char *[]) { "ECS", "AGA", "aga", "CD32", "", NULL });

	selectChoice(&choices.genres, "Unknown");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Blank", "Legacy", NULL });
	selectChoice(&choices.genres, "Inconnu");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Literal translation", NULL });
	assert(chooseSessionValue(&choices.genres, 0));
	selectChoice(&choices.chipsets, "CD32");
	expectFilteredRows(&choices, games, TRUE, (const char *[]) { "Hidden", NULL });

	struct GenreChoices editor;
	assert(loadSessionGenreChoices(&choices, &editor, "", "Inconnu"));
	expectEditor(&editor, (const char *[]) {
		"[1] Inconnu", "Arcade", "File Genre", "Hidden Genre", "Inconnu", "Last Genre", "arcade", longest, NULL
	}, 0);
	assert(!strcmp(genreLabel("", "Inconnu"), "Inconnu"));
	assert(!strcmp(genreLabel("Unknown", "Unbekannt"), "Unbekannt"));
	assert(!strcmp(genreLabel("Inconnu", "Unbekannt"), "Inconnu"));
	assert(!strcmp(canonicalGenre(sessionGenreEditText(&editor, 0)), "Unknown"));
	assert(!strcmp(canonicalGenre(sessionGenreEditText(&editor, 4)), "Inconnu"));
	freeGenreChoices(&editor);

	assert(loadSessionGenreChoices(&choices, &editor, "Inconnu", "Unbekannt"));
	assert(editor.selected == 4 && !strcmp(editor.labels[0], "Unbekannt"));
	freeGenreChoices(&editor);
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
		assert(refreshSessionChoices(&choices, games));
		assert(!choices.genres.selected);
		selectChoice(&choices.genres, "Unknown");
		expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Record 0", "Record 1", NULL });

		char caption[CHOICE_CAPTION_SIZE];
		const char *unset = sessionUnsetChoiceLabel(&choices.genres, "Unknown", locales[locale], caption);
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
		assert(chooseSessionValue(&choices.genres, 0) && !choices.genres.selected);
		for (struct GameRecord *game = games; game; game = game->next)
		{
			struct GenreChoices editor;
			assert(loadSessionGenreChoices(&choices, &editor, game->genre, locales[locale]));
			assert(!strcmp(editor.labels[0], unset));
			assert(!strcmp(genreLabel(game->genre, unset), editor.labels[editor.selected]));
			const char *value = canonicalGenre(sessionGenreEditText(&editor, editor.selected));
			strcpy(game->genre, value);
			freeGenreChoices(&editor);
		}
		freeSessionChoices(&choices);

		FILE *saved = tmpfile();
		assert(saved && writeLibraryRecordsFile(saved));
		gameLibraryClear(&liveGameLibrary);
		rewind(saved);
		BOOL skipped = FALSE;
		assert(readLibraryRecordsFile(saved, &skipped) == 0 && !skipped && fclose(saved) == 0);
		games = liveGameLibrary.first;
		assert(refreshSessionChoices(&choices, games));
		for (size_t reopened = 0; reopened < sizeof(locales) / sizeof(locales[0]); reopened++)
		{
			const struct GameRecord *game = games;
			for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++, game = game->next)
			{
				struct GenreChoices editor;
				assert(game && !strcmp(game->genre, canonicalGenre(values[i])));
				assert(loadSessionGenreChoices(&choices, &editor, game->genre, locales[reopened]));
				assert(!strcmp(canonicalGenre(sessionGenreEditText(&editor, editor.selected)), game->genre));
				freeGenreChoices(&editor);
			}
			assert(!game);
		}
		freeSessionChoices(&choices);
		gameLibraryClear(&liveGameLibrary);
	}
}

static void checkChipsetCaptionCollisions(void)
{
	struct SessionChoices choices = {0};
	struct GameRecord games[] = {
		{ .title = "Game without chipset" },
		{ .title = "English literal", .chipset = "All Chipsets" },
		{ .title = "German literal", .chipset = "Alle Chips\344tze" },
		{ .title = "Bracketed literal", .chipset = "[1] All Chips" },
		{ .title = "Missing caption literal", .chipset = "Unspecified" },
		{ .title = "Translated missing literal", .chipset = "Keine Angabe" }
	};
	linkGames(games, sizeof(games) / sizeof(games[0]));
	assert(refreshSessionChoices(&choices, games));
	char allCaption[CHOICE_CAPTION_SIZE], unsetCaption[CHOICE_CAPTION_SIZE];
	const char *unset = sessionUnsetChoiceLabel(&choices.chipsets, "", "Unspecified", unsetCaption);
	assert(!strcmp(unset, "[2] Unspecified"));
	assert(!strcmp(sessionAllChoiceLabel(&choices.chipsets, "All Chipsets", unset, allCaption), "[3] All Chipsets"));
	unset = sessionUnsetChoiceLabel(&choices.chipsets, "", "Keine Angabe", unsetCaption);
	assert(!strcmp(unset, "[2] Keine Angabe"));
	assert(!strcmp(sessionAllChoiceLabel(&choices.chipsets, "Alle Chips\344tze", unset, allCaption),
		"[3] Alle Chips\344tze"));
	selectChoice(&choices.chipsets, "All Chipsets");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "English literal", NULL });
	selectChoice(&choices.chipsets, "Alle Chips\344tze");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "German literal", NULL });
	selectChoice(&choices.chipsets, "Unspecified");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Missing caption literal", NULL });
	selectChoice(&choices.chipsets, "Keine Angabe");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Translated missing literal", NULL });
	selectChoice(&choices.chipsets, "");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Game without chipset", NULL });
	assert(chooseSessionValue(&choices.chipsets, 0));
	expectFilteredRows(&choices, games, FALSE, (const char *[]) {
		"Game without chipset", "English literal", "German literal", "Bracketed literal",
		"Missing caption literal", "Translated missing literal", NULL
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
	assert(refreshSessionChoices(&choices, before));
	selectChoice(&choices.genres, "Strategy");
	selectChoice(&choices.chipsets, "AGA");
	assert(!chooseSessionValue(&choices.genres, 2));
	assert(!chooseSessionValue(&choices.chipsets, 99));

	/* A rename keeps the filter. A scan moves both selected values to new positions. */
	strcpy(before[1].title, "Renamed");
	assert(refreshSessionChoices(&choices, before));
	expectFilteredRows(&choices, before, FALSE, (const char *[]) { "Renamed", NULL });
	struct GameRecord after[] = {
		{ .title = "Scanned", .genre = "Strategy", .chipset = "AGA" },
		{ .title = "A", .genre = "Tabletop", .chipset = "ECS" }
	};
	linkGames(after, 2);
	assert(refreshSessionChoices(&choices, after));
	assert(choices.genres.selected == 1 && choices.chipsets.selected == 1);
	expectSelected(&choices.genres, "Strategy");
	expectSelected(&choices.chipsets, "AGA");
	expectFilteredRows(&choices, after, FALSE, (const char *[]) { "Scanned", NULL });

	strcpy(after[0].genre, "Puzzle");
	writeGenres("Strategy\n");
	assert(refreshSessionChoices(&choices, after));
	assert(remove(genreFixturePath) == 0);
	expectChoices(&choices.genres, (const char *[]) { "Puzzle", "Tabletop", NULL });
	expectSelected(&choices.genres, NULL);
	expectSelected(&choices.chipsets, "AGA");
	after[0].deleted = 1;
	assert(refreshSessionChoices(&choices, after));
	expectChoices(&choices.chipsets, (const char *[]) { "ECS", NULL });
	expectSelected(&choices.chipsets, NULL);
	expectFilteredRows(&choices, after, FALSE, (const char *[]) { "A", NULL });
	assert(refreshSessionChoices(&choices, before));
	expectSelected(&choices.genres, NULL);
	expectSelected(&choices.chipsets, NULL);
	freeSessionChoices(&choices);
}

static void checkEditorsReadSuggestionsOnOpen(void)
{
	struct SessionChoices choices = {0};
	struct GameRecord game = { .title = "Playable", .genre = "Initial", .chipset = "OCS" };
	struct GenreChoices editor;

	/* Refreshing the filters leaves the file untouched. */
	writeGenres("At Startup\n");
	readsBeforeFailure = 1;
	assert(refreshSessionChoices(&choices, &game));
	assert(readsBeforeFailure == 1);
	readsBeforeFailure = -1;
	selectChoice(&choices.genres, game.genre);
	selectChoice(&choices.chipsets, game.chipset);
	writeGenres("At Edit\n");
	assert(loadGameInfoGenreChoices(&editor, game.genre, "Unknown"));
	expectEditor(&editor, (const char *[]) { "Unknown", "At Edit", "Initial", NULL }, 2);
	freeGenreChoices(&editor);
	expectSelected(&choices.genres, "Initial");
	expectSelected(&choices.chipsets, "OCS");

	/* Assigning a suggestion makes it available as a filter after Save. */
	strcpy(game.genre, "At Edit");
	assert(refreshSessionChoices(&choices, &game));
	expectChoices(&choices.genres, (const char *[]) { "At Edit", NULL });
	expectSelected(&choices.genres, NULL);
	expectSelected(&choices.chipsets, "OCS");

	/* Both dialogs read changed suggestions on their next open. */
	writeGenres("At Reopen\n");
	assert(loadGameInfoGenreChoices(&editor, game.genre, "Unknown"));
	expectEditor(&editor, (const char *[]) { "Unknown", "At Reopen", "At Edit", NULL }, 2);
	freeGenreChoices(&editor);
	assert(loadSessionGenreChoices(&choices, &editor, "", "Unknown"));
	expectEditor(&editor, (const char *[]) { "Unknown", "At Edit", "At Reopen", NULL }, 0);
	freeGenreChoices(&editor);
	assert(remove(genreFixturePath) == 0);
	freeSessionChoices(&choices);
}

static void checkGameInfoLegacyChoice(void)
{
	struct GenreChoices editor;
	assert(loadGameInfoGenreChoices(&editor, "Unspecified", "Unspecified"));
	expectEditor(&editor, (const char *[]) { "[1] Unspecified", "Unspecified", NULL }, 1);
	assert(!strcmp(sessionGenreEditText(&editor, editor.selected), "Unspecified"));
	freeGenreChoices(&editor);

	assert(loadGameInfoGenreChoices(&editor, "Unknown", "Unspecified"));
	expectEditor(&editor, (const char *[]) { "Unspecified", NULL }, 0);
	freeGenreChoices(&editor);
}

static void checkOptionalReadFailure(void)
{
	struct SessionChoices choices = {0};
	struct GameRecord game = { .title = "Playable", .customTitle = "", .genre = "Installed", .chipset = "ECS" };
	assert(refreshSessionChoices(&choices, &game));
	selectChoice(&choices.genres, "Installed");
	selectChoice(&choices.chipsets, "ECS");
	expectFilteredRows(&choices, &game, FALSE, (const char *[]) { "Playable", NULL });
	expectChoices(&choices.genres, (const char *[]) { "Installed", NULL });

	writeGenres("Partial Suggestion\nAnother Suggestion\n");
	struct GenreChoices editor;
	readsBeforeFailure = 1;
	assert(loadSessionGenreChoices(&choices, &editor, "", "Unspecified"));
	expectEditor(&editor, (const char *[]) { "Unspecified", "Installed", NULL }, 0);
	freeGenreChoices(&editor);
	readsBeforeFailure = 1;
	assert(loadGameInfoGenreChoices(&editor, game.genre, "Unspecified"));
	expectEditor(&editor, (const char *[]) { "Unspecified", "Installed", NULL }, 1);
	freeGenreChoices(&editor);
	readsBeforeFailure = -1;
	expectChoices(&choices.genres, (const char *[]) { "Installed", NULL });
	expectSelected(&choices.genres, "Installed");
	expectSelected(&choices.chipsets, "ECS");
	expectFilteredRows(&choices, &game, FALSE, (const char *[]) { "Playable", NULL });

	/* A failed suggestion allocation leaves the filters and editor ownership intact. */
	allocationsBeforeFailure = 0;
	assert(!loadGameInfoGenreChoices(&editor, game.genre, "Unspecified"));
	assert(!editor.labels && !editor.suggestions.values);
	allocationsBeforeFailure = -1;
	expectChoices(&choices.genres, (const char *[]) { "Installed", NULL });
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
	assert(refreshSessionChoices(&choices, game));
	selectChoice(&choices.genres, "Genre");
	selectChoice(&choices.chipsets, "Chipset");
	free(game);
	expectSelected(&choices.genres, "Genre");
	expectSelected(&choices.chipsets, "Chipset");
	struct GameRecord replacement = { .title = "Replacement", .customTitle = "", .genre = "Genre", .chipset = "Chipset" };
	assert(refreshSessionChoices(&choices, &replacement));
	expectFilteredRows(&choices, &replacement, FALSE, (const char *[]) { "Replacement", NULL });
	replacement.deleted = TRUE;
	assert(refreshSessionChoices(&choices, &replacement));
	expectSelected(&choices.genres, NULL);
	expectSelected(&choices.chipsets, NULL);
	expectFilteredRows(&choices, &replacement, FALSE, (const char *[]) { NULL });
	freeSessionChoices(&choices);
}

static void checkRefreshFailure(void)
{
	struct SessionChoices choices = {0};
	struct GameRecord game = { .genre = "Original", .chipset = "ECS" };
	assert(refreshSessionChoices(&choices, &game));
	selectChoice(&choices.genres, "Original");
	selectChoice(&choices.chipsets, "ECS");
	strcpy(game.genre, "Edited");
	strcpy(game.chipset, "AGA");

	const struct SessionChoiceValue *genres = choices.genres.values;
	const struct SessionChoiceValue *chipsets = choices.chipsets.values;
	allocationsBeforeFailure = 1;
	assert(!refreshSessionChoices(&choices, &game));
	assert(choices.genres.values == genres && choices.chipsets.values == chipsets);
	expectSelected(&choices.genres, "Original");
	expectSelected(&choices.chipsets, "ECS");
	allocationsBeforeFailure = -1;
	assert(refreshSessionChoices(&choices, &game));
	expectSelected(&choices.genres, NULL);
	expectChoices(&choices.chipsets, (const char *[]) { "AGA", NULL });

	struct GenreChoices editor;
	failEditor = TRUE;
	assert(!loadSessionGenreChoices(&choices, &editor, game.genre, "Unknown") && !editor.labels);
	failEditor = FALSE;
	assert(loadSessionGenreChoices(&choices, &editor, game.genre, "Unknown"));
	expectEditor(&editor, (const char *[]) { "Unknown", "Edited", NULL }, 1);
	freeGenreChoices(&editor);
	freeSessionChoices(&choices);
}

static void checkTopLevelGenres(void)
{
	struct SessionChoices choices = {0};
	struct GameRecord games[] = {
		{ .title = "Plain", .genre = "Action" },
		{ .title = "Shooter", .genre = "Action / Shooter / Horizontal" },
		{ .title = "Fighter", .genre = "Action / Fighter 2D" },
		{ .title = "Longer name", .genre = "Actionx" },
		{ .title = "Leading", .genre = " / Odd" },
		{ .title = "Blank" },
		{ .title = "Legacy", .genre = "Unknown" },
		{ .title = "Custom", .genre = "Unknown / Custom" },
		{ .title = "Deeper", .genre = "Unknown / Custom / Deep" },
		{ .title = "Near", .genre = "Unknownx / Near" },
		{ .title = "Platformer", .genre = "Platform / Action" }
	};
	linkGames(games, sizeof(games) / sizeof(games[0]));
	assert(topLevelGenreLength("Action / Shooter") == 6 && topLevelGenreLength("Action") == 6);
	assert(topLevelGenreLength("Unknown / Custom") == 16 && topLevelGenreLength("Unknownx / Near") == 8);
	assert(refreshSessionChoices(&choices, games));
	/* Only blank and exact Unknown are missing; genres under Unknown keep their full value. */
	expectChoices(&choices.genres, (const char *[]) { " / Odd", "Action", "Actionx", "Platform", "Unknown",
		"Unknown / Custom", "Unknown / Custom / Deep", "Unknownx", NULL });
	assert(!strcmp(genreLabel("Unknown / Custom", "Unspecified"), "Unknown / Custom"));

	selectChoice(&choices.genres, "Action");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Plain", "Shooter", "Fighter", NULL });
	selectChoice(&choices.genres, "Actionx");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Longer name", NULL });
	selectChoice(&choices.genres, "Unknown");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Blank", "Legacy", NULL });
	selectChoice(&choices.genres, "Unknown / Custom");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Custom", NULL });
	selectChoice(&choices.genres, "Unknown / Custom / Deep");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Deeper", NULL });
	selectChoice(&choices.genres, "Unknownx");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Near", NULL });
	selectChoice(&choices.genres, "Platform");
	strcpy(games[0].genre, "Platform");
	assert(refreshSessionChoices(&choices, games));
	expectSelected(&choices.genres, "Platform");
	expectFilteredRows(&choices, games, FALSE, (const char *[]) { "Plain", "Platformer", NULL });

	freeSessionChoices(&choices);
}

int main(void)
{
	checkTopLevelGenres();
	checkBundledGenreMerge();
	checkEmptyAndMissingChoices();
	checkSourcesAndUnset();
	checkLocalizedRoundTrip();
	checkChipsetCaptionCollisions();
	checkSelectionAcrossChanges();
	checkEditorsReadSuggestionsOnOpen();
	checkGameInfoLegacyChoice();
	checkOptionalReadFailure();
	checkOwnedValues();
	checkRefreshFailure();
	puts("PASS: active library choices, localized filter captions, selection and editor refresh timing");
	return 0;
}
