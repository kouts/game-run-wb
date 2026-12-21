#ifndef SAVED_LIST_FILE_H
#define SAVED_LIST_FILE_H

#include "libraryCodec.h"

#define SAVED_LIST_NAME "games_data.snapshot"
#define SAVED_LIST_FILE "PROGDIR:" SAVED_LIST_NAME
#define SAVED_LIST_UPDATE_DRAWER "PROGDIR:.games_data.snapshot-save"
#define SAVED_LIST_PREVIOUS "previous.snapshot"
#define SAVED_LIST_STAGED "next.snapshot"

struct GameRecord;
struct RepositoryDirectory;
struct RepositoryDraft;

struct SavedListSession
{
	struct RepositoryDirectory *repositories;
	unsigned char writeState;
};

enum SavedListLoadResult
{
	SAVED_LIST_READY, SAVED_LIST_RECOVERY_FAILED, SAVED_LIST_READ_FAILED, SAVED_LIST_NO_MEMORY
};

enum SavedListSaveResult
{
	SAVED_LIST_SAVED, SAVED_LIST_SAVED_CLEANUP_FAILED, SAVED_LIST_SAVE_FAILED,
	SAVED_LIST_WARN_PROTECTED, SAVED_LIST_PROTECTED
};

/* Zero-initialize the session and load once at startup before requesting saves. */
enum SavedListLoadResult loadSavedList(struct SavedListSession *session);
enum SavedListSaveResult saveSavedList(struct SavedListSession *session);
/* Save after changing only play counts and recently played ranks. */
enum SavedListSaveResult savePlayHistory(struct SavedListSession *session);
/* Serialize draft rows during one replacement. The caller publishes after promotion. */
enum SavedListSaveResult saveUpdatedGameList(struct SavedListSession *session, UpdateLibraryRow update, void *context);
enum SavedListSaveResult saveEditedGameList(struct SavedListSession *session,
	const struct GameRecord *game, const struct GameRecord *draft);
/* Save the draft with the game rows, transferring its entries on promotion. */
enum SavedListSaveResult saveRepositoryScan(struct SavedListSession *session, struct RepositoryDraft *draft);
/* Omit a standalone row. The caller publishes and releases it after promotion. */
enum SavedListSaveResult saveRemovedStandaloneGame(struct SavedListSession *session,
	const struct GameRecord *game);

/*
 * Write the marker line and every active game row to path, without the
 * locations header. The saved list is refused under any equivalent path,
 * including before it exists, and so is a path of GAME_PATH_CAPACITY bytes or more.
 * Return the number of games once the file has closed, or -1.
 */
long writeGameDataBackup(const char *path);

#endif
