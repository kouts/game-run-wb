#ifndef IGAME_SAVED_LIST_FILE_H
#define IGAME_SAVED_LIST_FILE_H

#include <stdio.h>

#include <exec/types.h>

#define SAVED_LIST_FILE DEFAULT_GAMESLIST_FILE ".csv"
#define SAVED_LIST_UPDATE_DRAWER PROGDIR ".igame-save"

BOOL recoverSavedList(void);
int readSavedList(FILE *, BOOL *);
BOOL replaceSavedList(void);

#endif
