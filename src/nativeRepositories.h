#ifndef GAMELAUNCH_NATIVE_REPOSITORIES_H
#define GAMELAUNCH_NATIVE_REPOSITORIES_H

#include "repositoryDraft.h"

struct Window;

/* Returns the scan list in traversal order. The caller owns the entries. */
struct RepositoryDirectory *chooseNativeScanDrawers(struct Window *parent);

#endif
