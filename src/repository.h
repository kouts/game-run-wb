#ifndef GAMELAUNCH_REPOSITORY_H
#define GAMELAUNCH_REPOSITORY_H

#include <exec/types.h>

#include "GameLaunchExtern.h"
#include "nativeSettings.h"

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

/* Supply the saved repositories or a selected drawer. Update the title checkpoint on success. */
struct RepositoryScanResult scanRepositories(const repos_list *repositories, const char *drawer,
	gamelaunch_settings *settings, const struct RepositoryScanProgress *progress);

#endif
