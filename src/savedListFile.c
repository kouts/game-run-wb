/* Startup, session protection and replacement for the default gameslist.csv. */

#include <errno.h>
#include <stdio.h>

#include <proto/dos.h>

#include "fileReplacement.h"
#include "GameLaunchExtern.h"
#include "savedListFile.h"
#include "libraryCodec.h"

struct UpdateDrawer
{
	const char *drawer, *lock;
	struct ReplacementPaths paths;
};

static const struct UpdateDrawer activeDrawer = {
	SAVED_LIST_UPDATE_DRAWER, SAVED_LIST_UPDATE_DRAWER "/write.lock",
	{ SAVED_LIST_FILE, SAVED_LIST_UPDATE_DRAWER "/previous.csv", SAVED_LIST_UPDATE_DRAWER "/next.csv" }
};

static BOOL discard(const char *path)
{
	return dosReplacementFiles.discard(path) != REPLACEMENT_ERROR;
}

/* A MODE_NEWFILE handle holds an exclusive lock until Close, including on a stale marker. */
static BPTR acquireUpdate(const struct UpdateDrawer *update)
{
	BPTR drawer = CreateDir(update->drawer);
	if (drawer)
		UnLock(drawer);
	else if (IoErr() != ERROR_OBJECT_EXISTS)
		return 0;

	return Open(update->lock, MODE_NEWFILE);
}

static BOOL releaseUpdate(const struct UpdateDrawer *update, BPTR handle)
{
	BOOL closed = Close(handle);
	BOOL removed = discard(update->lock);
	BOOL cleaned = discard(update->drawer);
	return closed && removed && cleaned;
}

/* Resolve the state left by stopping before, during, or after promotion. */
static BOOL recoverUpdate(const struct UpdateDrawer *update)
{
	return recoverFileReplacement(&update->paths, &dosReplacementFiles, TRUE, NULL) &&
		discard(update->paths.staged);
}

static BOOL recoverDrawer(const struct UpdateDrawer *update)
{
	BPTR handle = acquireUpdate(update);
	if (!handle)
		return FALSE;
	BOOL recovered = recoverUpdate(update);
	BOOL released = releaseUpdate(update, handle);
	return recovered && released;
}

static enum SavedListLoadResult recoverSavedList(void)
{
	enum ReplacementStatus pending = dosReplacementFiles.inspect(activeDrawer.drawer);
	if (pending == REPLACEMENT_ERROR)
		return SAVED_LIST_RECOVERY_FAILED;
	if (pending == REPLACEMENT_OK && !recoverDrawer(&activeDrawer))
		return SAVED_LIST_RECOVERY_FAILED;
	return SAVED_LIST_READY;
}

enum { SAVED_LIST_BUFFER_SIZE = 8192 };
enum { WRITE_ALLOWED, WRITE_PROTECTED, WRITE_PROTECTION_WARNED };

enum SavedListLoadResult loadSavedList(struct SavedListSession *session)
{
	session->writeState = WRITE_PROTECTED;
	enum SavedListLoadResult recovery = recoverSavedList();
	if (recovery != SAVED_LIST_READY)
		return recovery;

	BOOL skippedRows = FALSE;
	/* fopen can fail before calling DOS, leaving both error channels untouched. */
	SetIoErr(0);
	errno = 0;
	FILE *file = fopen(SAVED_LIST_FILE, "r");
	if (file)
	{
		/* The stream owns the optional buffer and falls back to its default. */
		(void)setvbuf(file, NULL, _IOFBF, SAVED_LIST_BUFFER_SIZE);
		int error = readLibraryRecords(file, &skippedRows);
		fclose(file);
		if (error)
			return error == ENOMEM ? SAVED_LIST_NO_MEMORY : SAVED_LIST_READ_FAILED;
	}
	else
	{
		LONG error = IoErr();
		if (errno == ENOMEM || error == ERROR_NO_FREE_STORE)
			return SAVED_LIST_NO_MEMORY;
		if (error != ERROR_OBJECT_NOT_FOUND)
			return SAVED_LIST_READ_FAILED;
	}

	session->writeState = skippedRows ? WRITE_PROTECTED : WRITE_ALLOWED;
	return SAVED_LIST_READY;
}

static BOOL writeList(FILE *file, const void *unused)
{
	(void)setvbuf(file, NULL, _IOFBF, SAVED_LIST_BUFFER_SIZE);
	return writeLibraryRecords(file);
}

static BOOL replaceSavedList(void)
{
	BPTR handle = acquireUpdate(&activeDrawer);
	if (!handle)
		return FALSE;

	struct ReplacementResult result = {0};
	if (recoverUpdate(&activeDrawer))
		result = replaceFileContents(&activeDrawer.paths, &dosReplacementFiles,
			REPLACEMENT_BACKUP_IF_PRESENT, "wb", writeList, NULL);
	if (!result.opened)
		discard(activeDrawer.paths.staged);
	BOOL released = releaseUpdate(&activeDrawer, handle);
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
