/* Startup, session protection and replacement for the saved library. */

#include <errno.h>
#include <string.h>

#include <dos/dosextens.h>
#include <proto/dos.h>

#include "fileReplacement.h"
#include "fileStream.h"
#include "savedListFile.h"
#include "libraryCodec.h"
#include "repositoryDraft.h"
#include "textUtilities.h"

struct UpdateDrawer
{
	const char *drawer, *lock;
	struct ReplacementPaths paths;
};

static const struct UpdateDrawer activeDrawer = {
	SAVED_LIST_UPDATE_DRAWER, SAVED_LIST_UPDATE_DRAWER "/write.lock",
	{ SAVED_LIST_FILE, SAVED_LIST_UPDATE_DRAWER "/" SAVED_LIST_PREVIOUS, SAVED_LIST_UPDATE_DRAWER "/" SAVED_LIST_STAGED }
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
	liveGameLibrary.verifiedTitleRankCount = 0;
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
		int error = readCompactLibrarySnapshot(file, &skippedRows, &repositories);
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
	BOOL playHistoryOnly;
	struct SnapshotTitleRanks *titleRanks;
};

static BOOL writeList(struct FileStream *file, const void *data)
{
	const struct LibrarySnapshot *snapshot = data;
	return writeCompactLibrarySnapshot(file, snapshot->repositories, snapshot->update, snapshot->context,
		snapshot->titleRanks);
}

static enum SavedListSaveResult replaceSavedList(struct LibrarySnapshot snapshot)
{
	BPTR handle = acquireUpdate(&activeDrawer);
	if (!handle)
		return SAVED_LIST_SAVE_FAILED;

	struct ReplacementResult result = {0};
	struct SnapshotTitleRanks titleRanks = { .verifiedCount = liveGameLibrary.verifiedTitleRankCount };
	snapshot.titleRanks = &titleRanks;
	if (recoverUpdate(&activeDrawer))
		result = replaceFileContents(&activeDrawer.paths, &dosReplacementFiles,
			REPLACEMENT_BACKUP_IF_PRESENT, SAVED_LIST_BUFFER_SIZE, writeList, &snapshot);
	if (!result.opened)
		discard(activeDrawer.paths.staged);
	BOOL released = releaseUpdate(&activeDrawer, handle);
	finishSavedTitleRanks(titleRanks.pending, result.replaced);
	if (!result.replaced)
		return SAVED_LIST_SAVE_FAILED;
	liveGameLibrary.verifiedTitleRankCount = titleRanks.writtenCount;
	return released && !result.cleanupFailed ? SAVED_LIST_SAVED : SAVED_LIST_SAVED_CLEANUP_FAILED;
}

static enum SavedListSaveResult saveList(struct SavedListSession *session, const struct LibrarySnapshot *snapshot)
{
	if (!snapshot->playHistoryOnly)
		liveGameLibrary.verifiedTitleRankCount = 0;
	if (session->writeState == WRITE_ALLOWED)
		return replaceSavedList(*snapshot);
	if (session->writeState == WRITE_PROTECTED)
	{
		session->writeState = WRITE_PROTECTION_WARNED;
		return SAVED_LIST_WARN_PROTECTED;
	}
	return SAVED_LIST_PROTECTED;
}

enum SavedListSaveResult saveSavedList(struct SavedListSession *session)
{
	return saveUpdatedGameList(session, NULL, NULL);
}

enum SavedListSaveResult savePlayHistory(struct SavedListSession *session)
{
	const struct LibrarySnapshot snapshot = { .repositories = session->repositories, .playHistoryOnly = TRUE };
	return saveList(session, &snapshot);
}

__attribute__((noinline))
enum SavedListSaveResult saveUpdatedGameList(struct SavedListSession *session, UpdateLibraryRow update, void *context)
{
	const struct LibrarySnapshot snapshot = {
		.repositories = session->repositories, .update = update, .context = context
	};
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

static const struct GameRecord *countBackupRow(const struct GameRecord *game, void *context)
{
	if (!gameIsActive(game))
		return NULL;
	++*(long *)context;
	return game;
}

/* Lock the saved list into *library, or leave 0 when it does not exist. FALSE for any other failure. */
static BOOL lockSavedList(BPTR *library)
{
	return (*library = Lock(SAVED_LIST_FILE, SHARED_LOCK)) != 0 || IoErr() == ERROR_OBJECT_NOT_FOUND;
}

long writeGameDataBackup(const char *path)
{
	if (strlen(path) >= GAME_PATH_CAPACITY)
		return -1;
	/* DOS refuses an exclusive lock or a replacement while the saved list is locked. */
	BPTR library;
	/* A saved list that exists but cannot be locked refuses every backup. */
	if (!lockSavedList(&library))
		return -1;
	BOOL absent = !library;
	/*
	 * The destination is resolved once from its held drawer, which is the
	 * current directory until it opens. A drawer path ending in a slash names
	 * that drawer.
	 */
	char buffer[GAME_PATH_CAPACITY];
	const char *name = (const char *)FilePart(path);
	size_t length = name - path;
	memcpy(buffer, path, length);
	buffer[length] = '\0';
	BPTR parent = Lock(buffer, SHARED_LOCK), program = GetProgramDir();
	struct FileStream *file = NULL;
	/* Before the saved list exists, its name stays reserved in the program drawer. */
	if (parent && !(absent && equalTextIgnoringCase(name, SAVED_LIST_NAME) && program &&
		SameLock(parent, program) == LOCK_SAME))
	{
		BPTR previous = CurrentDir(parent);
		LONG error;
		/*
		 * An existing file, also through a soft link, opens from its exclusive lock.
		 * A saved list first saved meanwhile is locked until the backup opens; a
		 * saved list reached through the target cannot be locked, so it refuses.
		 */
		BPTR target = Lock((STRPTR)name, EXCLUSIVE_LOCK);
		if (target)
		{
			if (absent && !lockSavedList(&library))
				UnLock(target);
			else
				file = openLockedFileStream(target, SAVED_LIST_BUFFER_SIZE);
		}
		/*
		 * Only a missing name is created. While the saved list is absent, the
		 * drawer must also report no soft link under that name, which could lead
		 * there: the FFS reports a missing name, the RAM handler the wrong type.
		 */
		else if (IoErr() == ERROR_OBJECT_NOT_FOUND && (!absent ||
			(ReadLink(((struct FileLock *)BADDR(parent))->fl_Task, parent, (STRPTR)name, buffer, sizeof(buffer)) <= 0 &&
			((error = IoErr()) == ERROR_OBJECT_NOT_FOUND || error == ERROR_OBJECT_WRONG_TYPE))))
			file = openFileStream(name, FILE_STREAM_WRITE, SAVED_LIST_BUFFER_SIZE);
		CurrentDir(previous);
	}
	UnLock(parent);
	UnLock(library);
	if (!file)
		return -1;
	long games = 0;
	BOOL written = writeStream(file, gameDataBackupMarker, sizeof(gameDataBackupMarker) - 1) &&
		writeLibraryRecordsWith(file, countBackupRow, &games);
	return closeFileStream(file) && written ? games : -1;
}
