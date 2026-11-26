/* ReAction preferences are stored as key=value lines in gamelaunch.prefs. */

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fileReplacement.h"
#include "nativeSettings.h"

#define DEFAULT_SETTINGS_FILE "gamelaunch.prefs"

enum { SMALL_WIDTH = 160, SMALL_HEIGHT = 128, LARGE_WIDTH = 320, LARGE_HEIGHT = 256 };

static const struct Preference
{
	const char *key;
	size_t offset;
	int defaultValue;
} preferences[] = {
	{ "filter_use_enter", offsetof(gamelaunch_settings, filter_use_enter), TRUE },
	{ "hide_side_panel", offsetof(gamelaunch_settings, hide_side_panel), FALSE },
	{ "start_with_favorites", offsetof(gamelaunch_settings, start_with_favorites), FALSE },
	{ "save_stats_on_exit", offsetof(gamelaunch_settings, save_stats_on_exit), TRUE },
	{ "no_smart_spaces", offsetof(gamelaunch_settings, no_smart_spaces), FALSE },
	{ "titles_from_dirs", offsetof(gamelaunch_settings, titles_from_dirs), TRUE },
	{ "hide_screenshots", offsetof(gamelaunch_settings, hide_screenshots), TRUE },
	{ "screenshot_width", offsetof(gamelaunch_settings, screenshot_width), SMALL_WIDTH },
	{ "screenshot_height", offsetof(gamelaunch_settings, screenshot_height), SMALL_HEIGHT },
	{ "use_metadata_title", offsetof(gamelaunch_settings, useMetadataTitle), TRUE },
	{ "last_scan_setup", offsetof(gamelaunch_settings, lastScanSetup), 0 },
};

static const struct PreferenceFiles
{
	struct ReplacementPaths paths;
	const char *lock;
} envarc = {
	{
		"ENVARC:" DEFAULT_SETTINGS_FILE,
		"ENVARC:" DEFAULT_SETTINGS_FILE ".previous",
		"ENVARC:" DEFAULT_SETTINGS_FILE ".pending",
	},
	"ENVARC:" DEFAULT_SETTINGS_FILE ".lock",
}, program = {
	{
		"PROGDIR:" DEFAULT_SETTINGS_FILE,
		"PROGDIR:" DEFAULT_SETTINGS_FILE ".previous",
		"PROGDIR:" DEFAULT_SETTINGS_FILE ".pending",
	},
	"PROGDIR:" DEFAULT_SETTINGS_FILE ".lock",
};

int nativeScanSetup(const gamelaunch_settings *settings)
{
	int bits = settings->useMetadataTitle ? 1 : 0;
	if (settings->titles_from_dirs)
		bits |= settings->no_smart_spaces ? 6 : 2;
	return bits;
}

static BOOL readInteger(const char *text, int *value)
{
	char *end;
	errno = 0;
	long parsed = strtol(text, &end, 10);
	if (end == text || errno == ERANGE || parsed < INT_MIN || parsed > INT_MAX)
		return FALSE;
	while (isspace((unsigned char)*end))
		end++;
	if (*end != '\0')
		return FALSE;
	*value = (int)parsed;
	return TRUE;
}

static void readPreferences(FILE *file, gamelaunch_settings *settings)
{
	char line[512];
	while (fgets(line, sizeof(line), file))
	{
		if (!strchr(line, '\n') && !feof(file))
		{
			int c;
			while ((c = fgetc(file)) != '\n' && c != EOF)
				;
			continue;
		}
		char *value = strchr(line, '=');
		if (!value)
			continue;
		*value++ = '\0';
		int parsed;
		if (!readInteger(value, &parsed))
			continue;
		for (size_t i = 0; i < sizeof(preferences) / sizeof(*preferences); i++)
			if (!strcmp(line, preferences[i].key))
			{
				int *field = (int *)((char *)settings + preferences[i].offset);
				*field = parsed;
				break;
			}
	}
}

static FILE *openPreferences(const struct PreferenceFiles *files)
{
	FILE *file = fopen(files->paths.current, "r");
	return file ? file : fopen(files->paths.previous, "r");
}

void loadNativeSettings(gamelaunch_settings *settings)
{
	memset(settings, 0, sizeof(*settings));
	for (size_t i = 0; i < sizeof(preferences) / sizeof(*preferences); i++)
	{
		int *field = (int *)((char *)settings + preferences[i].offset);
		*field = preferences[i].defaultValue;
	}
	FILE *file = openPreferences(&envarc);
	if (!file)
		file = openPreferences(&program);
	if (file)
	{
		readPreferences(file, settings);
		fclose(file);
	}
	if (settings->screenshot_width <= 0)
		settings->screenshot_width = SMALL_WIDTH;
	if (settings->screenshot_height <= 0)
		settings->screenshot_height = SMALL_HEIGHT;
	if (!settings->lastScanSetup)
		settings->lastScanSetup = nativeScanSetup(settings);
}

static BOOL writePreferences(FILE *file, const void *data)
{
	const gamelaunch_settings *settings = data;
	for (size_t i = 0; i < sizeof(preferences) / sizeof(*preferences); i++)
	{
		const int *field = (const int *)((const char *)settings + preferences[i].offset);
		if (fprintf(file, "%s=%d\n", preferences[i].key, *field) < 0)
			return FALSE;
	}
	return TRUE;
}

static enum ReplacementStatus inspectPreference(const char *path)
{
	FILE *file = fopen(path, "r");
	if (!file)
		return REPLACEMENT_MISSING;
	fclose(file);
	return REPLACEMENT_OK;
}

static enum ReplacementStatus movePreference(const char *source, const char *target)
{
	return rename(source, target) == 0 ? REPLACEMENT_OK : REPLACEMENT_ERROR;
}

static enum ReplacementStatus discardPreference(const char *path)
{
	return remove(path) == 0 ? REPLACEMENT_OK : REPLACEMENT_ERROR;
}

static const struct ReplacementFiles preferenceFiles = {
	.inspect = inspectPreference,
	.move = movePreference,
	.discard = discardPreference,
};

BOOL saveNativeSettings(const gamelaunch_settings *settings)
{
	const struct PreferenceFiles *files = &envarc;
	FILE *file = openPreferences(files);
	if (file)
		fclose(file);
	else
		files = &program;
	/* The AmigaDOS MODE_NEWFILE handle holds an exclusive lock through promotion. */
	FILE *lock = fopen(files->lock, "w");
	if (!lock)
		return FALSE;
	struct ReplacementResult result = {0};
	BOOL hasCurrent;
	if (recoverFileReplacement(&files->paths, &preferenceFiles, FALSE, &hasCurrent))
		result = replaceFileContents(&files->paths, &preferenceFiles,
			hasCurrent ? REPLACEMENT_BACKUP_REQUIRED : REPLACEMENT_NO_BACKUP,
			"w", writePreferences, settings);
	fclose(lock);
	remove(files->lock);
	return result.replaced;
}

enum NativeScreenshotSize nativeScreenshotSize(const gamelaunch_settings *settings)
{
	if (settings->screenshot_width == SMALL_WIDTH && settings->screenshot_height == SMALL_HEIGHT)
		return SCREENSHOT_SMALL;
	if (settings->screenshot_width == LARGE_WIDTH && settings->screenshot_height == LARGE_HEIGHT)
		return SCREENSHOT_LARGE;
	return SCREENSHOT_CUSTOM;
}

struct NativeSettingsDraft nativeSettingsDraft(const gamelaunch_settings *settings)
{
	return (struct NativeSettingsDraft) {
		.screenshotSize = nativeScreenshotSize(settings),
		.width = settings->screenshot_width,
		.height = settings->screenshot_height,
		.filterUseEnter = settings->filter_use_enter != 0,
		.saveStatsOnExit = settings->save_stats_on_exit != 0,
		.addSmartSpaces = !settings->no_smart_spaces,
		.titlesFromDirs = settings->titles_from_dirs != 0,
		.showScreenshots = !settings->hide_screenshots,
		.showDetailsAtStartup = !settings->hide_side_panel,
		.startWithFavourites = settings->start_with_favorites != 0,
		.useDataTitle = settings->useMetadataTitle != 0,
	};
}

struct NativeSettingsControls nativeSettingsControls(const struct NativeSettingsDraft *draft)
{
	return (struct NativeSettingsControls) {
		.presetEnabled = draft->showScreenshots,
		.dimensionsEnabled = draft->showScreenshots && draft->screenshotSize == SCREENSHOT_CUSTOM,
		.smartSpacesEnabled = draft->titlesFromDirs,
	};
}

/* Maps the positive dialog state back to the stored preference values. */
BOOL applyNativeSettingsDraft(const gamelaunch_settings *current, const struct NativeSettingsDraft *draft,
	gamelaunch_settings *edited)
{
	int width = draft->width, height = draft->height;
	switch (draft->screenshotSize)
	{
		case SCREENSHOT_SMALL:
			width = SMALL_WIDTH;
			height = SMALL_HEIGHT;
			break;
		case SCREENSHOT_LARGE:
			width = LARGE_WIDTH;
			height = LARGE_HEIGHT;
			break;
		default:
			if (width <= 0 || height <= 0)
			{
				if (draft->showScreenshots)
					return FALSE;
				width = current->screenshot_width;
				height = current->screenshot_height;
			}
			break;
	}
	*edited = *current;
	edited->screenshot_width = width;
	edited->screenshot_height = height;
	edited->filter_use_enter = draft->filterUseEnter ? 1 : 0;
	edited->save_stats_on_exit = draft->saveStatsOnExit ? 1 : 0;
	edited->no_smart_spaces = draft->addSmartSpaces ? 0 : 1;
	edited->titles_from_dirs = draft->titlesFromDirs ? 1 : 0;
	edited->hide_screenshots = draft->showScreenshots ? 0 : 1;
	edited->hide_side_panel = draft->showDetailsAtStartup ? 0 : 1;
	edited->start_with_favorites = draft->startWithFavourites ? 1 : 0;
	edited->useMetadataTitle = draft->useDataTitle ? 1 : 0;
	return TRUE;
}
