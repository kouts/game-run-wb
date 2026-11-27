#ifndef GAMELAUNCH_NATIVE_LOCALE_H
#define GAMELAUNCH_NATIVE_LOCALE_H

#include "GameLaunch_message_data.h"

void openNativeLocale(void);
void closeNativeLocale(void);

/* Catalog text stays valid until closeNativeLocale(). */
const char *gameLaunchMessage(enum GameLaunchMessageId id);

#endif
