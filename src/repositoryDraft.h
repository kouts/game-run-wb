#ifndef GAMELAUNCH_REPOSITORY_DRAFT_H
#define GAMELAUNCH_REPOSITORY_DRAFT_H

#include <exec/types.h>

#include "libraryGames.h"

#define REPOSITORY_PREFS_PATH "PROGDIR:repos.prefs"

struct RepositoryDirectory
{
	struct RepositoryDirectory *next;
	char path[GAME_PATH_CAPACITY];
};

void freeNativeRepositories(struct RepositoryDirectory *list);

struct RepositoryDraft
{
	/* Borrow entries in display and file order. Their addresses identify rows. */
	struct RepositoryDirectory *first;
};

/* Initialize the draft to zero before its first open. A failed open leaves it intact. */
BOOL openRepositoryDraft(struct RepositoryDraft *draft);
/* The returned entry belongs to the draft. NULL leaves the draft intact. */
const struct RepositoryDirectory *addRepositoryDraftEntry(struct RepositoryDraft *draft, const char *input);
/* Probe a saved or resolved path without DOS requesters. */
BOOL repositoryDrawerAvailable(const char *path);
BOOL removeRepositoryDraftEntry(struct RepositoryDraft *draft, const struct RepositoryDirectory *selected);
/* Save a snapshot in display order. The draft stays intact. */
BOOL saveRepositoryDraft(const struct RepositoryDraft *draft);
/* Transfer the draft entries in reverse display order, the scan traversal order. */
struct RepositoryDirectory *takeRepositoryScanList(struct RepositoryDraft *draft);
void discardRepositoryDraft(struct RepositoryDraft *draft);

#endif
