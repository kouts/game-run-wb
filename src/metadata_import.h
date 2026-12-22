#ifndef METADATA_IMPORT_H
#define METADATA_IMPORT_H

#include "saved_list_file.h"

struct MetadataImportResult
{
	LONG error;
	enum SavedListSaveResult save;
	ULONG updated, skipped;
};

/*
 * Fill gaps in matching games from a MrV2K catalogue, or with restore from a GameRunWB
 * game data backup, and publish them through one library save. A read, parse or save
 * failure leaves the library unchanged. Updated counts each changed game once, and
 * nothing is written when no game changes.
 */
struct MetadataImportResult importGameData(struct SavedListSession *session, const char *path, BOOL restore);

#endif
