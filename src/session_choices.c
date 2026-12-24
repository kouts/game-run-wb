#include "format_text.h"

/* Library filter choices and editor genre suggestions. */

#include <stdlib.h>
#include <string.h>

#include "ascii_text.h"
#include "file_stream.h"
#include "session_choices.h"
#include "library_games.h"

struct SessionChoiceValue
{
	char text[GAME_GENRE_CAPACITY];
};

static const char genreSuggestionPath[] = "PROGDIR:genre-suggestions.txt";
/* A literal, so it is stored once with the other uses of the text. */
#define UNSET_GENRE "Unknown"

const char *canonicalGenre(const char *value)
{
	return value[0] ? value : UNSET_GENRE;
}

const char *genreLabel(const char *value, const char *unsetLabel)
{
	return strcmp(canonicalGenre(value), UNSET_GENRE) ? value : unsetLabel;
}

size_t topLevelGenreLength(const char *genre)
{
	/* A leading separator does not make an empty top level. */
	const char *separator = genre[0] ? strchr(genre + 1, ' ') : NULL;
	while (separator && strncmp(separator, " / ", 3))
		separator = strchr(separator + 1, ' ');
	size_t length = separator ? (size_t)(separator - genre) : strlen(genre);
	/* Unknown is the missing genre, so a genre under it keeps its full value. */
	if (separator && length == sizeof(UNSET_GENRE) - 1 && !strncmp(genre, UNSET_GENRE, length))
		return strlen(genre);
	return length;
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

const char *sessionUnsetChoiceLabel(const struct SessionChoiceList *list, const char *unsetValue,
	const char *unsetLabel, char caption[CHOICE_CAPTION_SIZE])
{
	if (!choiceIndex(list, unsetValue))
		return NULL;
	return !strcmp(unsetLabel, unsetValue) ? unsetLabel : distinctChoiceLabel(list, unsetLabel, NULL, caption);
}

const char *sessionAllChoiceLabel(const struct SessionChoiceList *list, const char *allLabel,
	const char *unsetLabel, char caption[CHOICE_CAPTION_SIZE])
{
	return distinctChoiceLabel(list, allLabel, unsetLabel, caption);
}

static BOOL addChoice(struct SessionChoiceList *list, const char *value, BOOL sorted)
{
	size_t i = 0;
	for (; i < list->count; i++)
	{
		int order = textOrder(list->values[i].text, value);
		if (order == 0)
			return TRUE;
		if (sorted && order > 0)
			break;
	}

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
	for (size_t moved = list->count; moved > i; moved--)
		strcpy(list->values[moved].text, list->values[moved - 1].text);
	strcpy(list->values[i].text, value);
	list->count++;
	return TRUE;
}

static BOOL readGenreFile(struct SessionChoiceList *suggestions)
{
	struct FileStream *file = openFileStream(genreSuggestionPath, FILE_STREAM_READ, 512);
	if (!file)
		return TRUE;

	char line[GAME_GENRE_CAPACITY + 2];
	BOOL success = TRUE;
	while (readStreamLine(file, line, sizeof(line)))
	{
		size_t end = strlen(line);
		if (end && line[end - 1] == '\n')
			end--;
		else if (end == sizeof(line) - 1)
		{
			skipStreamLine(file);
			continue;
		}
		if (end && line[end - 1] == '\r')
			end--;
		line[end] = '\0';
		if (end && end < GAME_GENRE_CAPACITY && line[0] != '#' && !strchr(line, '\r') &&
		    !addChoice(suggestions, line, TRUE))
		{
			success = FALSE;
			break;
		}
	}
	BOOL readable = !streamFailed(file);
	closeFileStream(file);
	/* A failed stream contributes no suggestions. */
	if (!success || !readable)
	{
		free(suggestions->values);
		*suggestions = (struct SessionChoiceList) {0};
	}
	return success;
}

static BOOL collectChoices(struct SessionChoiceList *genres, struct SessionChoiceList *chipsets,
	const struct GameRecord *games)
{
	BOOL missingChipset = FALSE;
	for (const struct GameRecord *game = games; game; game = game->next)
	{
		if (!gameIsActive(game))
			continue;
		const char *genre = canonicalGenre(game->genre);
		char topLevel[GAME_GENRE_CAPACITY];
		size_t length = topLevelGenreLength(genre);
		memcpy(topLevel, genre, length);
		topLevel[length] = '\0';
		if (!addChoice(genres, topLevel, TRUE))
			return FALSE;
		if (!game->chipset[0])
			missingChipset = TRUE;
		else if (!addChoice(chipsets, game->chipset, FALSE))
			return FALSE;
	}
	return !missingChipset || addChoice(chipsets, "", FALSE);
}

__attribute__((noinline))
static void replaceChoices(struct SessionChoiceList *current, struct SessionChoiceList *updated)
{
	updated->selected = choiceIndex(updated, sessionChoiceValue(current, current->selected));
	free(current->values);
	*current = *updated;
}

BOOL refreshSessionChoices(struct SessionChoices *choices, const struct GameRecord *games)
{
	struct SessionChoiceList genres = {0}, chipsets = {0};
	if (!collectChoices(&genres, &chipsets, games))
	{
		free(genres.values);
		free(chipsets.values);
		return FALSE;
	}
	replaceChoices(&choices->genres, &genres);
	replaceChoices(&choices->chipsets, &chipsets);
	return TRUE;
}

void freeSessionChoices(struct SessionChoices *choices)
{
	free(choices->genres.values);
	free(choices->chipsets.values);
	*choices = (struct SessionChoices) {0};
}

void freeGenreChoices(struct GenreChoices *choices)
{
	free(choices->labels);
	free(choices->suggestions.values);
	*choices = (struct GenreChoices) {0};
}

static BOOL loadGenreChoices(struct GenreChoices *choices, const struct SessionChoiceList *assigned,
	const char *current, const char *unsetLabel)
{
	*choices = (struct GenreChoices) {0};
	struct SessionChoiceList *genres = &choices->suggestions;
	if (!readGenreFile(genres))
		return FALSE;
	if (assigned)
		for (size_t i = 1; i <= assigned->count; i++)
			if (!addChoice(genres, sessionChoiceValue(assigned, i), TRUE))
			{
				freeGenreChoices(choices);
				return FALSE;
			}

	/* Allow the clear caption, the game's legacy value, and the sentinel. */
	const char **labels = calloc(genres->count + 3, sizeof(*labels));
	if (!labels)
	{
		freeGenreChoices(choices);
		return FALSE;
	}
	current = canonicalGenre(current);
	const char *legacy = !assigned && strcmp(current, UNSET_GENRE) ? current : NULL;
	labels[0] = !strcmp(unsetLabel, UNSET_GENRE) ? unsetLabel :
		distinctChoiceLabel(genres, unsetLabel, legacy, choices->unsetCaption);
	size_t index = 1;
	for (size_t i = 1; i <= genres->count; i++)
	{
		const char *value = sessionChoiceValue(genres, i);
		if (!strcmp(value, UNSET_GENRE))
			continue;
		if (!strcmp(value, current))
			choices->selected = index;
		labels[index++] = value;
	}
	if (legacy && !choices->selected)
	{
		choices->selected = index;
		labels[index++] = legacy;
	}
	choices->labels = labels;
	choices->count = index;
	return TRUE;
}

BOOL loadSessionGenreChoices(const struct SessionChoices *session, struct GenreChoices *choices,
	const char *current, const char *unsetLabel)
{
	return loadGenreChoices(choices, &session->genres, current, unsetLabel);
}

BOOL loadGameInfoGenreChoices(struct GenreChoices *choices, const char *current, const char *unsetLabel)
{
	return loadGenreChoices(choices, NULL, current, unsetLabel);
}

const char *sessionGenreEditText(const struct GenreChoices *choices, size_t index)
{
	if (!index || index >= choices->count)
		return "";
	return choices->labels[index];
}
