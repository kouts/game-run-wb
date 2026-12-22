#ifndef REPOSITORY_DRAFT_H
#define REPOSITORY_DRAFT_H

#include <dos/dos.h>
#include <exec/types.h>

#include "library_games.h"

struct RepositoryDirectory
{
	struct RepositoryDirectory *next;
	char path[GAME_PATH_CAPACITY];
	char resolved[GAME_PATH_CAPACITY];
};

void freeNativeRepositories(struct RepositoryDirectory *list);

struct RepositoryDraft
{
	/* Borrow entries in display and file order. Their addresses identify rows. */
	struct RepositoryDirectory *first;
	BOOL hadLocations;
	BOOL changed;
};

/* Initialize the draft to zero before its first open. A failed open leaves it intact. */
BOOL openRepositoryDraft(struct RepositoryDraft *draft, const struct RepositoryDirectory *saved);
/* The returned entry belongs to the draft. NULL leaves the draft intact. */
const struct RepositoryDirectory *addRepositoryDraftEntry(struct RepositoryDraft *draft, const char *input);
/* Set the window DOS requesters open on and return the previous one. NO_REQUESTERS suppresses them. */
#define NO_REQUESTERS ((APTR)~0UL)
APTR setRequesterWindow(APTR window);
/* The type of the locked entry: positive for a drawer, negative for a file, or 0 when it cannot be read. */
LONG lockedEntryType(BPTR lock);
/* Probe a saved or resolved path without DOS requesters. */
BOOL repositoryDrawerAvailable(const char *path);
BOOL removeRepositoryDraftEntry(struct RepositoryDraft *draft, const struct RepositoryDirectory *selected);
BOOL repositoryDraftCanAccept(const struct RepositoryDraft *draft);
void discardRepositoryDraft(struct RepositoryDraft *draft);

#endif
