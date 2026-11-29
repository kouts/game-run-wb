#ifndef GAMELAUNCH_REPOSITORY_H
#define GAMELAUNCH_REPOSITORY_H

#include <exec/types.h>

#include "nativeSettings.h"

struct RepositoryDirectory;

BOOL isSlaveFile(const char *path);

struct RepositoryScanProgress
{
	/* The name is borrowed for the duration of the call. */
	void (*drawer)(void *context, const char *name);
	void *context;
};

enum RepositoryScanSave { REPOSITORY_SAVE_SKIP, REPOSITORY_SAVE_REQUEST };

struct RepositoryScanResult
{
	LONG error;
	enum RepositoryScanSave save;
};

/* Scan the supplied nonempty list and update the title checkpoint on success. */
struct RepositoryScanResult scanRepositories(const struct RepositoryDirectory *repositories,
	struct NativeSettings *settings, const struct RepositoryScanProgress *progress);

#endif
