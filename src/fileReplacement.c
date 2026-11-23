/* Settings, game lists and repositories share this replacement lifecycle. */

#include "fileReplacement.h"

BOOL recoverFileReplacement(const struct ReplacementPaths *paths, const struct ReplacementFiles *files,
	BOOL allowMissingBackup, BOOL *hasCurrent)
{
	enum ReplacementStatus current = REPLACEMENT_MISSING;
	if (hasCurrent)
	{
		current = files->inspect(paths->current);
		if (current == REPLACEMENT_ERROR)
			return FALSE;
		*hasCurrent = current == REPLACEMENT_OK;
	}

	enum ReplacementStatus previous = files->inspect(paths->previous);
	if (previous != REPLACEMENT_OK)
		return previous == REPLACEMENT_MISSING;
	if (!hasCurrent)
		current = files->inspect(paths->current);
	if (current == REPLACEMENT_ERROR)
		return FALSE;
	if (current == REPLACEMENT_OK)
	{
		enum ReplacementStatus discarded = files->discard(paths->previous);
		return discarded == REPLACEMENT_OK || (allowMissingBackup && discarded == REPLACEMENT_MISSING);
	}
	if (files->move(paths->previous, paths->current) != REPLACEMENT_OK)
		return FALSE;
	if (hasCurrent)
		*hasCurrent = TRUE;
	return TRUE;
}

struct ReplacementResult replaceFileContents(const struct ReplacementPaths *paths,
	const struct ReplacementFiles *files, enum ReplacementBackup backup, const char *mode,
	ReplacementWriter write, const void *data)
{
	FILE *file = fopen(paths->staged, mode);
	if (!file)
		return (struct ReplacementResult) {0};

	BOOL success = write(file, data);
	/* vclib can leave a flush failure on the stream without returning it. */
	if (success && (fflush(file) != 0 || ferror(file)))
		success = FALSE;
	if (fclose(file) != 0)
		success = FALSE;

	BOOL backedUp = FALSE;
	if (success && backup != REPLACEMENT_NO_BACKUP)
	{
		enum ReplacementStatus moved = files->move(paths->current, paths->previous);
		backedUp = moved == REPLACEMENT_OK;
		success = backedUp || (backup == REPLACEMENT_BACKUP_IF_PRESENT && moved == REPLACEMENT_MISSING);
	}
	if (success)
		success = files->move(paths->staged, paths->current) == REPLACEMENT_OK;

	if (backedUp)
	{
		if (success)
			files->discard(paths->previous);
		else
			files->move(paths->previous, paths->current);
	}
	files->discard(paths->staged);
	return (struct ReplacementResult) { .opened = TRUE, .replaced = success };
}
