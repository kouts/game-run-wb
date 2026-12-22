#ifndef FILE_REPLACEMENT_H
#define FILE_REPLACEMENT_H

#include <stddef.h>
#include <exec/types.h>

struct FileStream;

struct ReplacementPaths
{
	const char *current, *previous, *staged;
};

enum ReplacementStatus { REPLACEMENT_ERROR, REPLACEMENT_MISSING, REPLACEMENT_OK };

struct ReplacementFiles
{
	enum ReplacementStatus (*inspect)(const char *path);
	enum ReplacementStatus (*move)(const char *source, const char *target);
	enum ReplacementStatus (*discard)(const char *path);
};

enum ReplacementBackup {
	REPLACEMENT_BACKUP_IF_PRESENT, /* Tolerate a missing current file. */
	REPLACEMENT_BACKUP_REQUIRED,   /* Fail if the current file cannot be backed up. */
	REPLACEMENT_NO_BACKUP         /* Caller already established that current is absent. */
};

struct ReplacementResult
{
	BOOL opened, replaced, cleanupFailed;
};

typedef BOOL (*ReplacementWriter)(struct FileStream *stream, const void *data);

/* Hold the owner's writer lock during both recovery and replacement.
 * allowMissingBackup permits the backup to disappear before recovery discards it.
 * hasCurrent optionally reports the recovered current state. */
BOOL recoverFileReplacement(const struct ReplacementPaths *paths, const struct ReplacementFiles *files,
	BOOL allowMissingBackup, BOOL *hasCurrent);
/* An unopened stage stays untouched. Owners may remove it if their policy permits
 * it. Preferences preserve a directory that blocks opening the stage. */
struct ReplacementResult replaceFileContents(const struct ReplacementPaths *paths,
	const struct ReplacementFiles *files, enum ReplacementBackup backup, size_t bufferSize,
	ReplacementWriter write, const void *data);

extern const struct ReplacementFiles dosReplacementFiles;
extern const struct ReplacementFiles preferenceFiles;

#endif
