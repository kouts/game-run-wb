#ifndef GAMELAUNCH_SAVED_LIST_FILE_H
#define GAMELAUNCH_SAVED_LIST_FILE_H

#define SAVED_LIST_FILE DEFAULT_GAMESLIST_FILE ".csv"
#define SAVED_LIST_UPDATE_DRAWER PROGDIR ".gamelaunch-save"

struct SavedListSession
{
	unsigned char writeState;
};

enum SavedListLoadResult
{
	SAVED_LIST_READY, SAVED_LIST_RECOVERY_FAILED, SAVED_LIST_READ_FAILED, SAVED_LIST_NO_MEMORY
};

enum SavedListSaveResult
{
	SAVED_LIST_SAVED, SAVED_LIST_SAVE_FAILED, SAVED_LIST_WARN_PROTECTED, SAVED_LIST_PROTECTED
};

/* Load once at startup before requesting saves in this session. */
enum SavedListLoadResult loadSavedList(struct SavedListSession *session);
enum SavedListSaveResult saveSavedList(struct SavedListSession *session);

#endif
