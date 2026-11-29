#ifndef GAMELAUNCH_SESSION_CHOICES_H
#define GAMELAUNCH_SESSION_CHOICES_H

#include <stddef.h>
#include <exec/types.h>

#include "libraryGames.h"

struct SessionChoiceValue;

struct SessionChoiceList
{
	struct SessionChoiceValue *values;
	size_t count, capacity;
	size_t selected; /* Zero means All. */
};

struct SessionChoices
{
	struct SessionChoiceList genres, chipsets;
};

#define CHOICE_CAPTION_SIZE (GAME_GENRE_CAPACITY + 3 + 3 * sizeof(unsigned long))

struct GenreChoices
{
	const char **labels;
	const struct SessionChoiceList *genres;
	size_t unsetIndex;
	ULONG selected;
	size_t count;
	char unsetCaption[CHOICE_CAPTION_SIZE];
};

/* Zero-initialize before use. A successful refresh keeps selected values where possible. */
BOOL refreshSessionChoices(struct SessionChoices *choices, const struct GameRecord *games);
void freeSessionChoices(struct SessionChoices *choices);

/* Choices are indexed from 1 through count, with All at index 0. */
const char *sessionChoiceValue(const struct SessionChoiceList *list, size_t index);
BOOL chooseSessionValue(struct SessionChoiceList *list, size_t index);

const char *canonicalGenre(const char *value);
const char *genreLabel(const char *value, const char *unsetLabel);
const char *sessionUnsetGenreLabel(const struct SessionChoiceList *genres, const char *unsetLabel,
	char caption[CHOICE_CAPTION_SIZE]);
const char *sessionAllChoiceLabel(const struct SessionChoiceList *list, const char *allLabel,
	const char *unsetLabel, char caption[CHOICE_CAPTION_SIZE]);

/* Build editor labels from a refreshed session. Free the array before changing the session. */
BOOL loadSessionGenreChoices(const struct SessionChoices *session, struct GenreChoices *choices,
	const char *current, const char *unsetLabel);
const char *sessionGenreEditText(const struct GenreChoices *choices, size_t index);

#endif
