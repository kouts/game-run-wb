/* Settings, game lists and repositories share this replacement lifecycle. */

#include "file_replacement.h"
#include "file_stream.h"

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
	const struct ReplacementFiles *files, enum ReplacementBackup backup, size_t bufferSize,
	ReplacementWriter write, const void *data)
{
	struct FileStream *stream = openFileStream(paths->staged, FILE_STREAM_WRITE, bufferSize);
	if (!stream)
		return (struct ReplacementResult) {0};

	BOOL success = write(stream, data);
	/* Closing flushes the buffer and reports any failed write. */
	if (!closeFileStream(stream))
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

	BOOL cleanupFailed = FALSE;
	if (backedUp)
	{
		if (success)
			cleanupFailed = files->discard(paths->previous) == REPLACEMENT_ERROR;
		else
			files->move(paths->previous, paths->current);
	}
	if (files->discard(paths->staged) == REPLACEMENT_ERROR)
		cleanupFailed = TRUE;
	return (struct ReplacementResult) { .opened = TRUE, .replaced = success, .cleanupFailed = cleanupFailed };
}
