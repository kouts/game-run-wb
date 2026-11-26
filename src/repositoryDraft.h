#ifndef GAMELAUNCH_REPOSITORY_DRAFT_H
#define GAMELAUNCH_REPOSITORY_DRAFT_H

#include <exec/types.h>

#include "GameLaunchExtern.h"

/* The active list uses reverse file order for scanning. */
BOOL loadNativeRepositories(repos_list **list);
void freeNativeRepositories(repos_list *list);

struct RepositoryDraft
{
	/* Borrow entries in display and file order. Their addresses identify rows. */
	repos_list *first;
};

/* Initialize the draft to zero before its first open. A failed open leaves it intact. */
BOOL openRepositoryDraft(struct RepositoryDraft *draft);
/* The returned entry belongs to the draft. NULL leaves the draft intact. */
const repos_list *addRepositoryDraftEntry(struct RepositoryDraft *draft, const char *input);
/* Probe a saved or resolved path without DOS requesters. */
BOOL repositoryDrawerAvailable(const char *path);
BOOL removeRepositoryDraftEntry(struct RepositoryDraft *draft, const repos_list *selected);
/* On success, transfer the draft to the active scan list and empty the draft.
 * On failure, the draft and active list can be reused as-is. */
BOOL saveRepositoryDraft(struct RepositoryDraft *draft, repos_list **active);
void discardRepositoryDraft(struct RepositoryDraft *draft);

#endif
