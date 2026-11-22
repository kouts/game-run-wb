#ifndef IGAME_NATIVE_REPOSITORIES_H
#define IGAME_NATIVE_REPOSITORIES_H

#include <exec/types.h>

#include "iGameExtern.h"

struct Window;

/* The linked list is in MUI scan order, from the last saved line to the first. */
BOOL loadNativeRepositories(repos_list **list);
void freeNativeRepositories(repos_list *list);
BOOL editNativeRepositories(struct Window *parent, repos_list **list);

#endif
