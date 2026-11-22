#ifndef IGAME_NATIVE_SETTINGS_H
#define IGAME_NATIVE_SETTINGS_H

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
	int no_guigfx;
	int start_with_favorites;
	int useIgameDataTitle;
	int show_url_links;
	int lastScanSetup;  // It keeps info of the settings on the last scan
							// that influence the item data
							// It is a bitfield with the following structure
							//  ------------ no_smart_spaces
							//  |  --------- titles_from_dirs
							//  |  |  ------ useIgameDataTitle
							//  |  |  |
							//  0  0  0
} igame_settings;

enum NativeScreenshotSize { SCREENSHOT_SMALL, SCREENSHOT_LARGE, SCREENSHOT_CUSTOM };

struct NativeSettingsDraft
{
	enum NativeScreenshotSize screenshotSize;
	int width, height;
	BOOL filterUseEnter, saveStatsOnExit, noSmartSpaces, titlesFromDirs, hideScreenshots,
		hideSidePanel, startWithFavourites, useDataTitle;
};

struct NativeSettingsControls
{
	BOOL presetEnabled, dimensionsEnabled, smartSpacesEnabled;
};

enum NativeScreenshotSize nativeScreenshotSize(const igame_settings *settings);
struct NativeSettingsControls nativeSettingsControls(const struct NativeSettingsDraft *draft);
BOOL applyNativeSettingsDraft(const igame_settings *current, const struct NativeSettingsDraft *draft,
	igame_settings *edited);

struct Window;

void loadNativeSettings(igame_settings *settings);
BOOL saveNativeSettings(const igame_settings *settings);
BOOL editNativeSettings(struct Window *parent, igame_settings *settings);
int nativeScanSetup(const igame_settings *settings);

#endif
