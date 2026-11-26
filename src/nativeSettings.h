#ifndef GAMELAUNCH_NATIVE_SETTINGS_H
#define GAMELAUNCH_NATIVE_SETTINGS_H

#include <exec/types.h>

typedef struct settings
{
	int filter_use_enter;
	int save_stats_on_exit;
	int no_smart_spaces;
	int titles_from_dirs;
	int hide_screenshots;
	int screenshot_width;
	int screenshot_height;
	int hide_side_panel;
	int start_with_favorites;
	int useMetadataTitle;
	int lastScanSetup;  // It keeps info of the settings on the last scan
							// that influence the item data
							// It is a bitfield with the following structure
							//  ------------ no_smart_spaces
							//  |  --------- titles_from_dirs
							//  |  |  ------ useMetadataTitle
							//  |  |  |
							//  0  0  0
} gamelaunch_settings;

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

enum NativeScreenshotSize nativeScreenshotSize(const gamelaunch_settings *settings);
struct NativeSettingsDraft nativeSettingsDraft(const gamelaunch_settings *settings);
struct NativeSettingsControls nativeSettingsControls(const struct NativeSettingsDraft *draft);
BOOL applyNativeSettingsDraft(const gamelaunch_settings *current, const struct NativeSettingsDraft *draft,
	gamelaunch_settings *edited);

struct Window;

/* Reads ENVARC:gamelaunch.prefs, then PROGDIR:gamelaunch.prefs, checking the
   previous copy at each location when the primary file cannot be opened. */
void loadNativeSettings(gamelaunch_settings *settings);
BOOL saveNativeSettings(const gamelaunch_settings *settings);
BOOL editNativeSettings(struct Window *parent, gamelaunch_settings *settings);
int nativeScanSetup(const gamelaunch_settings *settings);

#endif
