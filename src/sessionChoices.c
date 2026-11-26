/* Genre and chipset choices retained for the GameLaunch session. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sessionChoices.h"
#include "chipsetList.h"
#include "genresList.h"
#include "slavesList.h"

static BOOL hiddenGenresComplete;

static BOOL rememberGenre(const char *name)
{
	return !name[0] || genresListSearchByTitle(name, MAX_GENRE_NAME_SIZE) ||
		addGenreInList(name) != NULL;
}

static BOOL readGenreFile(void)
{
	FILE *file = fopen(DEFAULT_GENRES_FILE, "r");
	if (!file)
		return TRUE;

	char line[MAX_GENRE_NAME_SIZE + 2];
	BOOL success = TRUE;
	while (fgets(line, sizeof(line), file))
	{
		size_t end = strcspn(line, "\r\n");
		if (!line[end] && end == sizeof(line) - 1)
		{
			int ch;
			do {
				ch = fgetc(file);
			} while (ch != '\n' && ch != EOF);
			continue;
		}
		line[end] = '\0';
		if (end < MAX_GENRE_NAME_SIZE && !rememberGenre(line))
		{
			success = FALSE;
			break;
		}
	}
	fclose(file);
	return success;
}

BOOL learnSessionGenres(const slavesList *edited, const char *unknown)
{
	const slavesList *end = edited ? edited->next : NULL;
	for (const slavesList *game = edited ? edited : getSlavesListHead(); game != end; game = game->next)
		if (!rememberGenre(game->genre))
			return FALSE;
	if (!readGenreFile() || !rememberGenre(unknown))
		return FALSE;
	sortGenresList();
	return TRUE;
}

BOOL learnSessionChipsets(const slavesList *edited)
{
	const slavesList *end = edited ? edited->next : NULL;
	for (const slavesList *game = edited ? edited : getSlavesListHead(); game != end; game = game->next)
		if (!addChipsetInList(game->chipset))
			return FALSE;
	return TRUE;
}

BOOL ensureHiddenSessionGenres(const char *unknown)
{
	if (!hiddenGenresComplete)
		hiddenGenresComplete = learnSessionGenres(NULL, unknown);
	return hiddenGenresComplete;
}

BOOL refreshHiddenSessionGenres(const slavesList *edited, const char *unknown)
{
	if (!edited)
	{
		/* Retain existing choices and defer the post-scan walk until an editor needs them. */
		hiddenGenresComplete = FALSE;
		return TRUE;
	}
	if (!hiddenGenresComplete)
		return TRUE;
	hiddenGenresComplete = learnSessionGenres(edited, unknown);
	return hiddenGenresComplete;
}

BOOL loadSessionGenreChoices(struct GenreChoices *choices, const char *current, const char *unknown)
{
	size_t count = 2;
	for (const genresList *genre = getGenresListHead(); genre; genre = genre->next)
		count++;
	choices->labels = calloc(count, sizeof(*choices->labels));
	if (!choices->labels)
		return FALSE;

	size_t index = 1;
	choices->labels[0] = unknown;
	for (const genresList *genre = getGenresListHead(); genre; genre = genre->next)
	{
		if (!strcmp(genre->title, unknown))
			continue;
		if (!strcmp(genre->title, current))
			choices->selected = index;
		choices->labels[index++] = genre->title;
	}
	choices->count = index;
	return TRUE;
}
