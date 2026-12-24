#ifndef NATIVE_SETTINGS_H
#define NATIVE_SETTINGS_H

#include <stddef.h>

#include <exec/types.h>

/* The window as Remember my view saves it on quit. Zero is the default view. */
struct NativeView
{
	int hideDetails;
	int favourites;
	int left, top, width, height;
};

/* The first three are the Settings menu choices. native_main.c indexes them by command. */
struct NativeSettings
{
	int searchOnEnter;
	int saveStatsOnExit;
	int rememberView;
	struct NativeView view;
};

/* Reads ENVARC:whd-launcher.prefs, then PROGDIR:whd-launcher.prefs, checking the
   previous copy at each location when the primary file cannot be opened. */
void loadNativeSettings(struct NativeSettings *settings);
/* Save only the size bytes at offset in settings, into the file as it is when saving. */
BOOL saveNativeSettings(const struct NativeSettings *settings, size_t offset, size_t size);

#endif
