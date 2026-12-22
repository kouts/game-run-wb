#ifndef LIBRARY_CODEC_H
#define LIBRARY_CODEC_H

#include <stddef.h>
#include <exec/types.h>

struct FileStream;
struct GameRecord;
struct RepositoryDirectory;

/* The binary snapshot starts with these bytes. The last one is the format version. */
#define LIBRARY_SNAPSHOT_MARKER "GRWBLIB\3"
/*
 * Read the locations and the game rows into the game list. Report skipped rows so the caller can
 * protect the file. Return 0, ENOMEM, or EIO for a failed read, a missing marker or malformed
 * framing. The caller frees the locations read so far, which are in file order, on any result.
 */
int readLibrarySnapshot(struct FileStream *file, BOOL *skippedRows, struct RepositoryDirectory **locations);

/* The first line of a game data backup. */
#define GAME_DATA_BACKUP_MARKER "GameRunWB game data 1"
/* Take ownership of a decoded backup row. Return 0, or an error that ends the read. */
typedef int (*TakeLibraryRow)(struct GameRecord *row, void *context);
/*
 * Pass each row after the marker line to take, without changing the live library.
 * Return 0, ENOMEM, EIO when a line is not exactly what the library writer produces
 * for a scanned or standalone game, or the error from take.
 */
int readLibraryBackup(struct FileStream *file, TakeLibraryRow take, void *context);
/* Return the record to serialize, or NULL to omit it from the staged file. */
typedef const struct GameRecord *(*UpdateLibraryRow)(const struct GameRecord *game, void *context);
/* Write one complete file, applying the staged row updates. */
BOOL writeLibrarySnapshot(struct FileStream *file, const struct RepositoryDirectory *locations,
	UpdateLibraryRow update, void *context);
BOOL writeLibraryBackup(struct FileStream *file, UpdateLibraryRow update, void *context);
/* A text value can be saved when it holds no line break. */
BOOL csvFieldIsSafe(const char *value);
BOOL parseGameNumber(const char *text, int *number);

#endif
