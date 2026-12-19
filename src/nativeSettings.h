#ifndef NATIVE_SETTINGS_H
#define NATIVE_SETTINGS_H

#include <exec/types.h>

struct NativeScreenshotPreferences
{
	int width;
	int height;
};

struct NativeSettings
{
	struct NativeScreenshotPreferences screenshots;
	int searchOnEnter;
	int startWithFavourites;
	int saveStatsOnExit;
	int hideDetailsAtStartup;
};

enum NativeScreenshotSize { SCREENSHOT_SMALL, SCREENSHOT_MEDIUM, SCREENSHOT_LARGE, SCREENSHOT_CUSTOM };

extern const struct NativeScreenshotPreferences previewSizes[SCREENSHOT_CUSTOM];

/* Dialog state. Visibility options are positive: TRUE means the content is shown. */
struct NativeSettingsDraft
{
	enum NativeScreenshotSize screenshotSize;
	int width, height;
	BOOL filterUseEnter, saveStatsOnExit, showDetailsAtStartup, startWithFavourites;
};

enum NativeScreenshotSize nativeScreenshotSize(const struct NativeScreenshotPreferences *screenshots);
struct NativeSettingsDraft nativeSettingsDraft(const struct NativeSettings *settings);
BOOL applyNativeSettingsDraft(const struct NativeSettingsDraft *draft, struct NativeSettings *edited);

struct Window;

/* Reads ENVARC:whd-launcher.prefs, then PROGDIR:whd-launcher.prefs, checking the
   previous copy at each location when the primary file cannot be opened. */
void loadNativeSettings(struct NativeSettings *settings);
BOOL saveNativeSettings(const struct NativeSettings *settings);
BOOL editNativeSettings(struct Window *parent, struct NativeSettings *settings);

#endif
