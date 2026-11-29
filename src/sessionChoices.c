#include "formatText.h"

/* Genre and chipset choices derived from the current GameLaunch library. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sessionChoices.h"
#include "libraryGames.h"

struct SessionChoiceValue
{
	char text[GAME_GENRE_CAPACITY];
};

static const char genreSuggestionPath[] = "PROGDIR:genres";
static const char unsetGenre[] = "Unknown";

const char *canonicalGenre(const char *value)
{
	return value[0] ? value : unsetGenre;
}

const char *genreLabel(const char *value, const char *unsetLabel)
{
	return strcmp(canonicalGenre(value), unsetGenre) ? value : unsetLabel;
}

const char *sessionChoiceValue(const struct SessionChoiceList *list, size_t index)
{
	return index && index <= list->count ? list->values[index - 1].text : NULL;
}

BOOL chooseSessionValue(struct SessionChoiceList *list, size_t index)
{
	if (index > list->count || index == list->selected)
		return FALSE;
	list->selected = index;
	return TRUE;
}

static size_t choiceIndex(const struct SessionChoiceList *list, const char *value)
{
	if (value)
		for (size_t i = 0; i < list->count; i++)
			if (!strcmp(list->values[i].text, value))
				return i + 1;
	return 0;
}

static BOOL choiceLabelTaken(const struct SessionChoiceList *list, const char *label,
	const char *other)
{
	return choiceIndex(list, label) || (other && !strcmp(label, other));
}

static BOOL choiceMarkerTaken(const struct SessionChoiceList *list, const char *marker, const char *other)
{
	size_t length = strlen(marker);
	if (other && !strncmp(other, marker, length))
		return TRUE;
	for (size_t i = 0; i < list->count; i++)
		if (!strncmp(list->values[i].text, marker, length))
			return TRUE;
	return FALSE;
}

static const char *distinctChoiceLabel(const struct SessionChoiceList *list, const char *label,
	const char *other, char caption[CHOICE_CAPTION_SIZE])
{
	if (!choiceLabelTaken(list, label, other))
		return label;

	/* Reserve a leading marker that stays distinct even when the chooser clips the label. */
	char marker[3 * sizeof(unsigned long) + 3];
	unsigned long number = 1;
	do
		formatText(marker, sizeof(marker), "[%lu]", number++);
	while (choiceMarkerTaken(list, marker, other));
	formatText(caption, CHOICE_CAPTION_SIZE, "%s %s", marker, label);
	return caption;
}

const char *sessionUnsetGenreLabel(const struct SessionChoiceList *genres, const char *unsetLabel,
	char caption[CHOICE_CAPTION_SIZE])
{
	return !strcmp(unsetLabel, unsetGenre) ? unsetLabel : distinctChoiceLabel(genres, unsetLabel, NULL, caption);
}

const char *sessionAllChoiceLabel(const struct SessionChoiceList *list, const char *allLabel,
	const char *unsetLabel, char caption[CHOICE_CAPTION_SIZE])
{
	return distinctChoiceLabel(list, allLabel, unsetLabel, caption);
}

static BOOL addChoice(struct SessionChoiceList *list, const char *value)
{
	if (!value[0] || choiceIndex(list, value))
		return TRUE;

	if (list->count == list->capacity)
	{
		size_t limit = (size_t)-1 / sizeof(*list->values);
		if (list->capacity > limit / 2)
			return FALSE;
		size_t capacity = list->capacity ? list->capacity * 2 : 8;
		struct SessionChoiceValue *values = realloc(list->values, capacity * sizeof(*values));
		if (!values)
			return FALSE;
		list->values = values;
		list->capacity = capacity;
	}
	strcpy(list->values[list->count++].text, value);
	return TRUE;
}

static BOOL readGenreFile(struct SessionChoiceList *genres)
{
	FILE *file = fopen(genreSuggestionPath, "r");
	if (!file)
		return TRUE;

	struct SessionChoiceList suggestions = {0};
	char line[GAME_GENRE_CAPACITY + 2];
	BOOL success = TRUE;
	while (fgets(line, sizeof(line), file))
	{
		size_t end = strlen(line);
		if (end && line[end - 1] == '\n')
			end--;
		else if (end == sizeof(line) - 1)
		{
			int ch;
			do {
				ch = fgetc(file);
			} while (ch != '\n' && ch != EOF);
			continue;
		}
		if (end && line[end - 1] == '\r')
			end--;
		line[end] = '\0';
		if (end < GAME_GENRE_CAPACITY && line[0] != '#' && !strchr(line, '\r') &&
		    !addChoice(&suggestions, line))
		{
			success = FALSE;
			break;
		}
	}
	BOOL readable = !ferror(file);
	fclose(file);
	/* A failed stream contributes no suggestions. The library choices remain usable. */
	if (success && readable)
		for (size_t i = 0; i < suggestions.count && success; i++)
			success = addChoice(genres, suggestions.values[i].text);
	free(suggestions.values);
	return success;
}

static int __saveds compareGenres(const void *left, const void *right)
{
	const struct SessionChoiceValue *a = left, *b = right;
	return strcmp(a->text, b->text);
}

/* A null list leaves that choice type alone, including the optional genre file. */
static BOOL collectChoices(struct SessionChoiceList *genres, struct SessionChoiceList *chipsets,
	const struct GameRecord *games)
{
	if (genres && !addChoice(genres, unsetGenre))
		return FALSE;
	for (const struct GameRecord *game = games; game; game = game->next)
	{
		if (game->deleted)
			continue;
		if ((genres && game->genre[0] && !addChoice(genres, game->genre)) ||
		    (chipsets && game->chipset[0] && !addChoice(chipsets, game->chipset)))
			return FALSE;
	}
	if (!genres)
		return TRUE;
	if (!readGenreFile(genres))
		return FALSE;
	qsort(genres->values, genres->count, sizeof(*genres->values), compareGenres);
	return TRUE;
}

static void replaceChoices(struct SessionChoiceList *current, struct SessionChoiceList *updated)
{
	updated->selected = choiceIndex(updated, sessionChoiceValue(current, current->selected));
	free(current->values);
	*current = *updated;
}

BOOL refreshSessionChoices(struct SessionChoices *choices, const struct GameRecord *games,
	BOOL genresVisible, BOOL reloaded)
{
	BOOL needGenres = genresVisible || (!reloaded && choices->genresCurrent);
	struct SessionChoiceList genres = {0}, chipsets = {0};
	if (!collectChoices(needGenres ? &genres : NULL, &chipsets, games))
	{
		free(genres.values);
		free(chipsets.values);
		return FALSE;
	}
	if (needGenres)
		replaceChoices(&choices->genres, &genres);
	replaceChoices(&choices->chipsets, &chipsets);
	choices->genresCurrent = needGenres;
	choices->genreFilterActive = genresVisible || (!reloaded && choices->genreFilterActive);
	return TRUE;
}

static BOOL ensureSessionGenres(struct SessionChoices *choices, const struct GameRecord *games)
{
	if (choices->genresCurrent)
		return TRUE;

	struct SessionChoiceList updated = {0};
	if (!collectChoices(&updated, NULL, games))
	{
		free(updated.values);
		return FALSE;
	}
	replaceChoices(&choices->genres, &updated);
	choices->genresCurrent = TRUE;
	return TRUE;
}

BOOL activateSessionGenreFilter(struct SessionChoices *choices, const struct GameRecord *games)
{
	if (!ensureSessionGenres(choices, games))
		return FALSE;
	choices->genreFilterActive = TRUE;
	return TRUE;
}

const char *selectedSessionGenre(const struct SessionChoices *choices)
{
	return choices->genreFilterActive ? sessionChoiceValue(&choices->genres, choices->genres.selected) : NULL;
}

void freeSessionChoices(struct SessionChoices *choices)
{
	free(choices->genres.values);
	free(choices->chipsets.values);
	*choices = (struct SessionChoices) {0};
}

BOOL loadSessionGenreChoices(struct SessionChoices *session, const struct GameRecord *games,
	struct GenreChoices *choices, const char *current, const char *unsetLabel)
{
	*choices = (struct GenreChoices) {0};
	struct SessionChoiceList *genres = &session->genres;
	if (!ensureSessionGenres(session, games))
		return FALSE;

	const char **labels = calloc(genres->count + 1, sizeof(*labels));
	if (!labels)
		return FALSE;
	choices->genres = genres;
	choices->unsetIndex = choiceIndex(genres, unsetGenre);
	labels[0] = sessionUnsetGenreLabel(genres, unsetLabel, choices->unsetCaption);
	current = canonicalGenre(current);
	size_t index = 1;
	for (size_t i = 1; i <= genres->count; i++)
	{
		const char *value = sessionChoiceValue(genres, i);
		if (i == choices->unsetIndex)
			continue;
		if (!strcmp(value, current))
			choices->selected = index;
		labels[index++] = value;
	}
	choices->labels = labels;
	choices->count = index;
	return TRUE;
}

const char *sessionGenreEditText(const struct GenreChoices *choices, size_t index)
{
	if (!index || index >= choices->count)
		return "";
	return sessionChoiceValue(choices->genres, index + (index >= choices->unsetIndex));
}
