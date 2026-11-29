#include "formatText.h"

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

#define PREFERENCES_BASENAME "gamelaunch.prefs"

enum { SMALL_WIDTH = 160, SMALL_HEIGHT = 128, LARGE_WIDTH = 320, LARGE_HEIGHT = 256 };

static const struct Preference
{
	const char *key;
	size_t offset;
	int defaultValue;
} preferences[] = {
	{ "filter_use_enter", offsetof(struct NativeSettings, searchOnEnter), TRUE },
	{ "hide_side_panel", offsetof(struct NativeSettings, hideDetailsAtStartup), FALSE },
	{ "start_with_favorites", offsetof(struct NativeSettings, startWithFavourites), FALSE },
	{ "save_stats_on_exit", offsetof(struct NativeSettings, saveStatsOnExit), TRUE },
	{ "no_smart_spaces", offsetof(struct NativeSettings, scan) +
		offsetof(struct NativeScanPreferences, literalSpacing), FALSE },
	{ "titles_from_dirs", offsetof(struct NativeSettings, scan) +
		offsetof(struct NativeScanPreferences, drawerTitles), TRUE },
	{ "hide_screenshots", offsetof(struct NativeSettings, screenshots) +
		offsetof(struct NativeScreenshotPreferences, hidden), TRUE },
	{ "screenshot_width", offsetof(struct NativeSettings, screenshots) +
		offsetof(struct NativeScreenshotPreferences, width), SMALL_WIDTH },
	{ "screenshot_height", offsetof(struct NativeSettings, screenshots) +
		offsetof(struct NativeScreenshotPreferences, height), SMALL_HEIGHT },
	{ "use_metadata_title", offsetof(struct NativeSettings, scan) +
		offsetof(struct NativeScanPreferences, metadataTitles), TRUE },
	{ "last_scan_setup", offsetof(struct NativeSettings, scan) +
		offsetof(struct NativeScanPreferences, lastTitleMode), 0 },
};

static const struct PreferenceFiles
{
	struct ReplacementPaths paths;
	const char *lock;
} envarc = {
	{
		"ENVARC:" PREFERENCES_BASENAME,
		"ENVARC:" PREFERENCES_BASENAME ".previous",
		"ENVARC:" PREFERENCES_BASENAME ".pending",
	},
	"ENVARC:" PREFERENCES_BASENAME ".lock",
}, program = {
	{
		"PROGDIR:" PREFERENCES_BASENAME,
		"PROGDIR:" PREFERENCES_BASENAME ".previous",
		"PROGDIR:" PREFERENCES_BASENAME ".pending",
	},
	"PROGDIR:" PREFERENCES_BASENAME ".lock",
};

int nativeScanSetup(const struct NativeSettings *settings)
{
	enum { METADATA_TITLES = 1, DRAWER_TITLES = 2, LITERAL_SPACING = 4 };
	const struct NativeScanPreferences *scan = &settings->scan;
	int mode = scan->metadataTitles ? METADATA_TITLES : 0;
	if (scan->drawerTitles)
		mode |= DRAWER_TITLES | (scan->literalSpacing ? LITERAL_SPACING : 0);
	return mode;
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

static void readPreferences(FILE *file, struct NativeSettings *settings)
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

void loadNativeSettings(struct NativeSettings *settings)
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
	if (settings->screenshots.width <= 0)
		settings->screenshots.width = SMALL_WIDTH;
	if (settings->screenshots.height <= 0)
		settings->screenshots.height = SMALL_HEIGHT;
	if (!settings->scan.lastTitleMode)
		settings->scan.lastTitleMode = nativeScanSetup(settings);
}

static BOOL writePreferences(FILE *file, const void *data)
{
	const struct NativeSettings *settings = data;
	for (size_t i = 0; i < sizeof(preferences) / sizeof(*preferences); i++)
	{
		const int *field = (const int *)((const char *)settings + preferences[i].offset);
		if (formatFile(file, "%s=%d\n", preferences[i].key, *field) < 0)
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

BOOL saveNativeSettings(const struct NativeSettings *settings)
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

enum NativeScreenshotSize nativeScreenshotSize(const struct NativeScreenshotPreferences *screenshots)
{
	if (screenshots->width == SMALL_WIDTH && screenshots->height == SMALL_HEIGHT)
		return SCREENSHOT_SMALL;
	if (screenshots->width == LARGE_WIDTH && screenshots->height == LARGE_HEIGHT)
		return SCREENSHOT_LARGE;
	return SCREENSHOT_CUSTOM;
}

struct NativeSettingsDraft nativeSettingsDraft(const struct NativeSettings *settings)
{
	return (struct NativeSettingsDraft) {
		.screenshotSize = nativeScreenshotSize(&settings->screenshots),
		.width = settings->screenshots.width,
		.height = settings->screenshots.height,
		.filterUseEnter = settings->searchOnEnter != 0,
		.saveStatsOnExit = settings->saveStatsOnExit != 0,
		.addSmartSpaces = !settings->scan.literalSpacing,
		.titlesFromDirs = settings->scan.drawerTitles != 0,
		.showScreenshots = !settings->screenshots.hidden,
		.showDetailsAtStartup = !settings->hideDetailsAtStartup,
		.startWithFavourites = settings->startWithFavourites != 0,
		.useDataTitle = settings->scan.metadataTitles != 0,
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
BOOL applyNativeSettingsDraft(const struct NativeSettings *current, const struct NativeSettingsDraft *draft,
	struct NativeSettings *edited)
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
				width = current->screenshots.width;
				height = current->screenshots.height;
			}
			break;
	}
	*edited = *current;
	edited->screenshots.width = width;
	edited->screenshots.height = height;
	edited->searchOnEnter = draft->filterUseEnter ? 1 : 0;
	edited->saveStatsOnExit = draft->saveStatsOnExit ? 1 : 0;
	edited->scan.literalSpacing = draft->addSmartSpaces ? 0 : 1;
	edited->scan.drawerTitles = draft->titlesFromDirs ? 1 : 0;
	edited->screenshots.hidden = draft->showScreenshots ? 0 : 1;
	edited->hideDetailsAtStartup = draft->showDetailsAtStartup ? 0 : 1;
	edited->startWithFavourites = draft->startWithFavourites ? 1 : 0;
	edited->scan.metadataTitles = draft->useDataTitle ? 1 : 0;
	return TRUE;
}
