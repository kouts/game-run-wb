#ifndef REPOSITORY_H
#define REPOSITORY_H

#include <exec/types.h>

#include "saved_list_file.h"

BOOL isSlaveFile(const char *path);

struct RepositoryScanProgress
{
	/* The name is borrowed for the duration of the call. */
	void (*drawer)(void *context, const char *name);
	void *context;
};

struct RepositoryScanResult
{
	LONG error;
	enum SavedListSaveResult save;
	ULONG added;
};

/* Scan an accepted draft (possibly empty) and replace the saved snapshot.
 * The caller discards the draft afterwards, including after a failed save.
 */
struct RepositoryScanResult scanAndSaveRepositories(struct SavedListSession *session, struct RepositoryDraft *draft,
	const struct RepositoryScanProgress *progress);

#endif
