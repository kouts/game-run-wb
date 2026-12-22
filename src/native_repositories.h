#ifndef NATIVE_REPOSITORIES_H
#define NATIVE_REPOSITORIES_H

#include "repository_draft.h"

struct Window;

/* True publishes the draft to the caller, including an accepted empty draft. */
BOOL chooseNativeScanDrawers(struct Window *parent, struct RepositoryDraft *draft,
	const struct RepositoryDirectory *repositories);

/* The Library backup command. True after the chosen file holds every active game. */
BOOL backUpGameData(struct Window *window);

#endif
