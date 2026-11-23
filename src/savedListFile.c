/* Startup, session protection and replacement for the default gameslist.csv. */

#include <errno.h>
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

static BOOL recoverSavedList(void)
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
enum { WRITE_ALLOWED, WRITE_PROTECTED, WRITE_PROTECTION_WARNED };

enum SavedListLoadResult loadSavedList(struct SavedListSession *session)
{
	if (!recoverSavedList())
		return SAVED_LIST_RECOVERY_FAILED;

	BOOL skippedRows = FALSE;
	FILE *file = fopen(SAVED_LIST_FILE, "r");
	if (file)
	{
		/* The stream owns the optional buffer and falls back to its default. */
		(void)setvbuf(file, NULL, _IOFBF, SAVED_LIST_BUFFER_SIZE);
		int error = slavesListReadCSV(file, &skippedRows);
		fclose(file);
		if (error)
			return error == ENOMEM ? SAVED_LIST_NO_MEMORY : SAVED_LIST_READ_FAILED;
	}
	else if (IoErr() != ERROR_OBJECT_NOT_FOUND)
		return SAVED_LIST_READ_FAILED;

	session->writeState = skippedRows ? WRITE_PROTECTED : WRITE_ALLOWED;
	return SAVED_LIST_READY;
}

static BOOL writeList(FILE *file, const void *unused)
{
	(void)setvbuf(file, NULL, _IOFBF, SAVED_LIST_BUFFER_SIZE);
	return slavesListWriteCSV(file);
}

static BOOL replaceSavedList(void)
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

enum SavedListSaveResult saveSavedList(struct SavedListSession *session)
{
	if (session->writeState == WRITE_ALLOWED)
		return replaceSavedList() ? SAVED_LIST_SAVED : SAVED_LIST_SAVE_FAILED;
	if (session->writeState == WRITE_PROTECTED)
	{
		session->writeState = WRITE_PROTECTION_WARNED;
		return SAVED_LIST_WARN_PROTECTED;
	}
	return SAVED_LIST_PROTECTED;
}
