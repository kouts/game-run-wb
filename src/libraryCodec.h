#ifndef LIBRARY_CODEC_H
#define LIBRARY_CODEC_H

#include <exec/types.h>

struct FileStream;
struct GameRecord;
struct GameMetadata;
struct RepositoryDirectory;

/* Read into the game list. Report skipped records so the caller can protect the file. */
/* Return 0, ENOMEM or EIO. */
int readLibraryRecords(struct FileStream *file, BOOL *skippedRows);
/* Repositories are returned in file order on success. */
int readLibrarySnapshot(struct FileStream *file, BOOL *skippedRows, struct RepositoryDirectory **locations);
BOOL writeLibraryLocations(struct FileStream *file, const struct RepositoryDirectory *locations);
BOOL writeLibraryRecords(struct FileStream *file);
/* Return the record to serialize, or NULL to omit it from the staged snapshot. */
typedef const struct GameRecord *(*UpdateLibraryRow)(const struct GameRecord *game, void *context);
BOOL writeLibraryRecordsWith(struct FileStream *file, UpdateLibraryRow update, void *context);
BOOL csvFieldIsSafe(const char *value);
BOOL parseGameNumber(const char *text, int *number);

#endif
