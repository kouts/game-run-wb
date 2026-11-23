/* Shared replacement and recovery for the default gameslist.csv. */

#include <stdio.h>

#include <proto/dos.h>

#include "fileReplacement.h"
#include "iGameExtern.h"
#include "savedListFile.h"
#include "slavesList.h"

static const struct ReplacementPaths paths = {
	SAVED_LIST_FILE,
	SAVED_LIST_UPDATE_DRAWER "/previous.csv",
	SAVED_LIST_UPDATE_DRAWER "/next.csv",
};
static const char lockFile[] = SAVED_LIST_UPDATE_DRAWER "/write.lock";

static BOOL discard(const char *path)
{
	return dosReplacementFiles.discard(path) != REPLACEMENT_ERROR;
}

/* A MODE_NEWFILE handle holds an exclusive lock until Close, including on a stale marker. */
static BPTR acquireUpdate(void)
{
	BPTR drawer = CreateDir(SAVED_LIST_UPDATE_DRAWER);
	if (drawer)
		UnLock(drawer);
	else if (IoErr() != ERROR_OBJECT_EXISTS)
		return 0;

	return Open(lockFile, MODE_NEWFILE);
}

static BOOL releaseUpdate(BPTR update)
{
	BOOL closed = Close(update);
	BOOL removed = discard(lockFile);
	BOOL cleaned = discard(SAVED_LIST_UPDATE_DRAWER);
	return closed && removed && cleaned;
}

/* Resolve the state left by stopping before, during, or after promotion. */
static BOOL recoverUpdate(void)
{
	return recoverFileReplacement(&paths, &dosReplacementFiles, TRUE, NULL) &&
		discard(paths.staged);
}

BOOL recoverSavedList(void)
{
	enum ReplacementStatus pending = dosReplacementFiles.inspect(SAVED_LIST_UPDATE_DRAWER);
	if (pending != REPLACEMENT_OK)
		return pending == REPLACEMENT_MISSING;
	BPTR update = acquireUpdate();
	if (!update)
		return FALSE;
	BOOL recovered = recoverUpdate();
	BOOL released = releaseUpdate(update);
	return recovered && released;
}

enum { SAVED_LIST_BUFFER_SIZE = 8192 };

int readSavedList(FILE *file, BOOL *skippedRows)
{
	/* The stream owns the optional buffer and falls back to its default. */
	(void)setvbuf(file, NULL, _IOFBF, SAVED_LIST_BUFFER_SIZE);
	return slavesListReadCSV(file, skippedRows);
}

static BOOL writeList(FILE *file, const void *unused)
{
	(void)setvbuf(file, NULL, _IOFBF, SAVED_LIST_BUFFER_SIZE);
	return slavesListWriteCSV(file);
}

BOOL replaceSavedList(void)
{
	BPTR update = acquireUpdate();
	if (!update)
		return FALSE;

	struct ReplacementResult result = {0};
	if (recoverUpdate())
		result = replaceFileContents(&paths, &dosReplacementFiles, REPLACEMENT_BACKUP_IF_PRESENT,
			"wb", writeList, NULL);
	if (!result.opened)
		discard(paths.staged);
	BOOL released = releaseUpdate(update);
	return result.replaced && released;
}
