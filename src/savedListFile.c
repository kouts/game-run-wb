/* Startup, session protection and replacement for the default gameslist.csv. */

#include <errno.h>

#include <proto/dos.h>

#include "fileReplacement.h"
#include "fileStream.h"
#include "savedListFile.h"
#include "libraryCodec.h"
#include "repositoryDraft.h"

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
	struct RepositoryDirectory *repositories = NULL;
	/* An open can fail before calling DOS, leaving IoErr() untouched. */
	SetIoErr(0);
	struct FileStream *file = openFileStream(SAVED_LIST_FILE, FILE_STREAM_READ, SAVED_LIST_BUFFER_SIZE);
	if (file)
	{
		int error = readLibrarySnapshot(file, &skippedRows, &repositories);
		if (!closeFileStream(file) && !error)
			error = EIO;
		if (error)
		{
			freeNativeRepositories(repositories);
			return error == ENOMEM ? SAVED_LIST_NO_MEMORY : SAVED_LIST_READ_FAILED;
		}
	}
	else
	{
		LONG error = IoErr();
		if (error == ERROR_NO_FREE_STORE)
			return SAVED_LIST_NO_MEMORY;
		if (error != ERROR_OBJECT_NOT_FOUND)
			return SAVED_LIST_READ_FAILED;
	}

	freeNativeRepositories(session->repositories);
	session->repositories = repositories;
	session->writeState = skippedRows ? WRITE_PROTECTED : WRITE_ALLOWED;
	return SAVED_LIST_READY;
}

struct LibrarySnapshot
{
	const struct RepositoryDirectory *repositories;
	UpdateLibraryRow update;
	void *context;
};

static BOOL writeList(struct FileStream *file, const void *data)
{
	const struct LibrarySnapshot *snapshot = data;
	return writeLibraryLocations(file, snapshot->repositories) &&
		writeLibraryRecordsWith(file, snapshot->update, snapshot->context);
}

static enum SavedListSaveResult replaceSavedList(const struct LibrarySnapshot *snapshot)
{
	BPTR handle = acquireUpdate(&activeDrawer);
	if (!handle)
		return SAVED_LIST_SAVE_FAILED;

	struct ReplacementResult result = {0};
	if (recoverUpdate(&activeDrawer))
		result = replaceFileContents(&activeDrawer.paths, &dosReplacementFiles,
			REPLACEMENT_BACKUP_IF_PRESENT, SAVED_LIST_BUFFER_SIZE, writeList, snapshot);
	if (!result.opened)
		discard(activeDrawer.paths.staged);
	BOOL released = releaseUpdate(&activeDrawer, handle);
	if (!result.replaced)
		return SAVED_LIST_SAVE_FAILED;
	return released && !result.cleanupFailed ? SAVED_LIST_SAVED : SAVED_LIST_SAVED_CLEANUP_FAILED;
}

static enum SavedListSaveResult saveList(struct SavedListSession *session, const struct LibrarySnapshot *snapshot)
{
	if (session->writeState == WRITE_ALLOWED)
		return replaceSavedList(snapshot);
	if (session->writeState == WRITE_PROTECTED)
	{
		session->writeState = WRITE_PROTECTION_WARNED;
		return SAVED_LIST_WARN_PROTECTED;
	}
	return SAVED_LIST_PROTECTED;
}

enum SavedListSaveResult saveSavedList(struct SavedListSession *session)
{
	const struct LibrarySnapshot snapshot = { .repositories = session->repositories };
	return saveList(session, &snapshot);
}

enum SavedListSaveResult saveUpdatedGameList(struct SavedListSession *session, UpdateLibraryRow update, void *context)
{
	const struct LibrarySnapshot snapshot = { session->repositories, update, context };
	return saveList(session, &snapshot);
}

struct EditedRow
{
	const struct GameRecord *game, *replacement;
};

static const struct GameRecord *replaceEditedRow(const struct GameRecord *game, void *context)
{
	const struct EditedRow *edit = context;
	return game == edit->game ? edit->replacement : game;
}

enum SavedListSaveResult saveEditedGameList(struct SavedListSession *session,
	const struct GameRecord *game, const struct GameRecord *draft)
{
	struct EditedRow edit = { game, draft };
	return saveUpdatedGameList(session, replaceEditedRow, &edit);
}

enum SavedListSaveResult saveRepositoryScan(struct SavedListSession *session, struct RepositoryDraft *draft)
{
	const struct LibrarySnapshot snapshot = { .repositories = draft->first };
	enum SavedListSaveResult result = saveList(session, &snapshot);
	if (result == SAVED_LIST_SAVED || result == SAVED_LIST_SAVED_CLEANUP_FAILED)
	{
		freeNativeRepositories(session->repositories);
		session->repositories = draft->first;
		*draft = (struct RepositoryDraft){0};
	}
	return result;
}

enum SavedListSaveResult saveRemovedStandaloneGame(struct SavedListSession *session,
	const struct GameRecord *game)
{
	if (!game || !gameIsStandalone(game))
		return SAVED_LIST_SAVE_FAILED;
	return saveEditedGameList(session, game, NULL);
}
