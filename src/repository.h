#ifndef IGAME_REPOSITORY_H
#define IGAME_REPOSITORY_H

#include <exec/types.h>

#include "iGameExtern.h"
#include "nativeSettings.h"

BOOL isSlaveFile(const char *path);
LONG scanGameRepository(const char *path, const igame_settings *settings,
	BOOL refreshTitles, void (*progress)(const char *));

enum RepositoryScanSave { REPOSITORY_SAVE_SKIP, REPOSITORY_SAVE_PROTECTED, REPOSITORY_SAVE_WRITE };

struct RepositoryScanResult
{
	LONG error;
	enum RepositoryScanSave save;
};

/* Supply the saved repositories or a selected drawer. Update the title checkpoint on success. */
struct RepositoryScanResult scanRepositories(const repos_list *repositories, const char *drawer,
	igame_settings *settings, BOOL canSave);

#endif
