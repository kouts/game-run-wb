#ifndef SESSION_CHOICES_H
#define SESSION_CHOICES_H

#include <stddef.h>
#include <exec/types.h>

#include "library_games.h"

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
	struct SessionChoiceList suggestions;
	ULONG selected;
	size_t count;
	char unsetCaption[CHOICE_CAPTION_SIZE];
};

/* Zero-initialize before use. A successful refresh keeps selected values where possible. */
BOOL refreshSessionChoices(struct SessionChoices *choices, const struct GameRecord *games);
void freeSessionChoices(struct SessionChoices *choices);

/* Index 0 returns NULL for All. Missing values use "Unknown" for Genre and "" for Chipset. */
const char *sessionChoiceValue(const struct SessionChoiceList *list, size_t index);
BOOL chooseSessionValue(struct SessionChoiceList *list, size_t index);

const char *canonicalGenre(const char *value);
const char *genreLabel(const char *value, const char *unsetLabel);
/* The length of a genre's top level: "Action" in "Action / Shooter". Genre filters use top levels.
 * A genre under the reserved Unknown, such as "Unknown / Custom", is its own top level. */
size_t topLevelGenreLength(const char *genre);
/* Return NULL when the list has no missing-value entry. */
const char *sessionUnsetChoiceLabel(const struct SessionChoiceList *list, const char *unsetValue,
	const char *unsetLabel, char caption[CHOICE_CAPTION_SIZE]);
const char *sessionAllChoiceLabel(const struct SessionChoiceList *list, const char *allLabel,
	const char *unsetLabel, char caption[CHOICE_CAPTION_SIZE]);

/* Load the genre file and include the assigned genres for Add Standalone Game. */
BOOL loadSessionGenreChoices(const struct SessionChoices *session, struct GenreChoices *choices,
	const char *current, const char *unsetLabel);
/* Offer the file suggestions and keep this game's current value available. */
BOOL loadGameInfoGenreChoices(struct GenreChoices *choices, const char *current, const char *unsetLabel);
void freeGenreChoices(struct GenreChoices *choices);
const char *sessionGenreEditText(const struct GenreChoices *choices, size_t index);

#endif
