#ifndef GAMELAUNCH_NATIVE_SETTINGS_H
#define GAMELAUNCH_NATIVE_SETTINGS_H

#include <exec/types.h>

struct NativeScanPreferences
{
	int metadataTitles;
	int drawerTitles;
	int literalSpacing;
	/* Title options recorded after the last successful scan. */
	int lastTitleMode;
};

struct NativeScreenshotPreferences
{
	int width;
	int height;
	int hidden;
};

struct NativeSettings
{
	struct NativeScanPreferences scan;
	struct NativeScreenshotPreferences screenshots;
	int searchOnEnter;
	int startWithFavourites;
	int saveStatsOnExit;
	int hideDetailsAtStartup;
};

enum NativeScreenshotSize { SCREENSHOT_SMALL, SCREENSHOT_LARGE, SCREENSHOT_CUSTOM };

/* Dialog state. Visibility options are positive: TRUE means the content is shown. */
struct NativeSettingsDraft
{
	enum NativeScreenshotSize screenshotSize;
	int width, height;
	BOOL filterUseEnter, saveStatsOnExit, addSmartSpaces, titlesFromDirs, showScreenshots,
		showDetailsAtStartup, startWithFavourites, useDataTitle;
};

struct NativeSettingsControls
{
	BOOL presetEnabled, dimensionsEnabled, smartSpacesEnabled;
};

enum NativeScreenshotSize nativeScreenshotSize(const struct NativeScreenshotPreferences *screenshots);
struct NativeSettingsDraft nativeSettingsDraft(const struct NativeSettings *settings);
struct NativeSettingsControls nativeSettingsControls(const struct NativeSettingsDraft *draft);
BOOL applyNativeSettingsDraft(const struct NativeSettings *current, const struct NativeSettingsDraft *draft,
	struct NativeSettings *edited);

struct Window;

/* Reads ENVARC:gamelaunch.prefs, then PROGDIR:gamelaunch.prefs, checking the
   previous copy at each location when the primary file cannot be opened. */
void loadNativeSettings(struct NativeSettings *settings);
BOOL saveNativeSettings(const struct NativeSettings *settings);
BOOL editNativeSettings(struct Window *parent, struct NativeSettings *settings);
int nativeScanSetup(const struct NativeSettings *settings);

#endif
