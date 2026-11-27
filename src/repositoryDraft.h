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

/* The active list uses reverse file order for scanning. */
BOOL loadNativeRepositories(struct RepositoryDirectory **list);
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
/* On success, transfer the draft to the active scan list and empty the draft.
 * On failure, the draft and active list can be reused as-is. */
BOOL saveRepositoryDraft(struct RepositoryDraft *draft, struct RepositoryDirectory **active);
void discardRepositoryDraft(struct RepositoryDraft *draft);

#endif
