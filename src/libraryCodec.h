#ifndef LIBRARY_CODEC_H
#define LIBRARY_CODEC_H

#include <stddef.h>
#include <exec/types.h>

struct FileStream;
struct GameRecord;
struct GameMetadata;
struct RepositoryDirectory;
struct SavedTitleRanks;

#define LIBRARY_SNAPSHOT_MARKER "GameRunWB library 1"
/* The first line of the library snapshot, including its line feed. */
extern const char librarySnapshotMarker[sizeof(LIBRARY_SNAPSHOT_MARKER) + 1];
/*
 * Read the marker, the locations and the game rows into the game list. Report skipped rows so the
 * caller can protect the file. Return 0, ENOMEM, or EIO for a failed read, a missing marker or
 * malformed locations. Repositories are returned in file order on success.
 */
int readLibrarySnapshot(struct FileStream *file, BOOL *skippedRows, struct RepositoryDirectory **locations);
int readCompactLibrarySnapshot(struct FileStream *file, BOOL *skippedRows, struct RepositoryDirectory **locations);

#define GAME_DATA_BACKUP_MARKER "GameRunWB game data 1"
/* The first line of a game data backup, including its line feed. */
extern const char gameDataBackupMarker[sizeof(GAME_DATA_BACKUP_MARKER) + 1];
/* Take ownership of a decoded backup row. Return 0, or an error that ends the read. */
typedef int (*TakeLibraryRow)(struct GameRecord *row, void *context);
/*
 * Pass each row after the marker line to take, without changing the live library.
 * Return 0, ENOMEM, EIO when a line is not exactly what the library writer produces
 * for a scanned or standalone game, or the error from take.
 */
int readLibraryBackup(struct FileStream *file, TakeLibraryRow take, void *context);
/* Write the snapshot marker and the locations, up to the line that ends them. */
BOOL writeLibraryLocations(struct FileStream *file, const struct RepositoryDirectory *locations);
/* Return the record to serialize, or NULL to omit it from the staged snapshot. */
typedef const struct GameRecord *(*UpdateLibraryRow)(const struct GameRecord *game, void *context);
struct SnapshotTitleRanks
{
	size_t verifiedCount, writtenCount;
	struct SavedTitleRanks *pending;
};
/* Write one complete versioned library snapshot, applying the staged row updates. */
BOOL writeCompactLibrarySnapshot(struct FileStream *file, const struct RepositoryDirectory *locations,
	UpdateLibraryRow update, void *context, struct SnapshotTitleRanks *titleRanks);
/* Publish rank hints only if their snapshot was promoted. */
void finishSavedTitleRanks(struct SavedTitleRanks *ranks, BOOL published);
BOOL writeLibraryRecordsWith(struct FileStream *file, UpdateLibraryRow update, void *context);
/* A text value can be saved when it holds no line break. */
BOOL csvFieldIsSafe(const char *value);
BOOL parseGameNumber(const char *text, int *number);

#endif
