#ifndef NATIVE_SETTINGS_H
#define NATIVE_SETTINGS_H

#include <exec/types.h>

struct NativeSettings
{
	int searchOnEnter;
	int startWithFavourites;
	int saveStatsOnExit;
	int hideDetailsAtStartup;
};

struct Window;

/* Reads ENVARC:whd-launcher.prefs, then PROGDIR:whd-launcher.prefs, checking the
   previous copy at each location when the primary file cannot be opened. */
void loadNativeSettings(struct NativeSettings *settings);
BOOL saveNativeSettings(const struct NativeSettings *settings);
BOOL editNativeSettings(struct Window *parent, struct NativeSettings *settings);

#endif
