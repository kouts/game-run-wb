#ifndef METADATA_IMPORT_H
#define METADATA_IMPORT_H

#include "savedListFile.h"

struct MetadataImportResult
{
	LONG error;
	enum SavedListSaveResult save;
	ULONG updated, skipped;
};

struct MetadataImportResult importGameMetadata(struct SavedListSession *session, const char *path);

#endif
