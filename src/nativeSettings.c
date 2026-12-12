#include "formatText.h"

/* ReAction preferences are stored as key=value lines in whd-launcher.prefs. */

#include <limits.h>
#include <stddef.h>
#include <string.h>

#include <proto/dos.h>

#include "asciiText.h"
#include "fileReplacement.h"
#include "fileStream.h"
#include "nativeSettings.h"

#define PREFERENCES_BASENAME "whd-launcher.prefs"

enum { SMALL_WIDTH = 120, SMALL_HEIGHT = 96 };

const struct NativeScreenshotPreferences previewSizes[SCREENSHOT_CUSTOM] = {
	{ SMALL_WIDTH, SMALL_HEIGHT }, { 160, 128 }, { 200, 160 },
};

static const struct Preference
{
	const char *key;
	unsigned char offset, defaultValue;
} preferences[] = {
	{ "filter_use_enter", offsetof(struct NativeSettings, searchOnEnter), TRUE },
	{ "hide_side_panel", offsetof(struct NativeSettings, hideDetailsAtStartup), FALSE },
	{ "start_with_favorites", offsetof(struct NativeSettings, startWithFavourites), FALSE },
	{ "save_stats_on_exit", offsetof(struct NativeSettings, saveStatsOnExit), TRUE },
	{ "screenshot_width", offsetof(struct NativeSettings, screenshots) +
		offsetof(struct NativeScreenshotPreferences, width), SMALL_WIDTH },
	{ "screenshot_height", offsetof(struct NativeSettings, screenshots) +
		offsetof(struct NativeScreenshotPreferences, height), SMALL_HEIGHT },
};

/* Keep the generated names alive throughout recovery and promotion.
 * Only these two fixed base paths are used. Size for the longer one. */
#define ENV_PREFS "ENVARC:" PREFERENCES_BASENAME
#define LOCAL_PREFS "PROGDIR:" PREFERENCES_BASENAME
_Static_assert(sizeof(ENV_PREFS) <= sizeof(LOCAL_PREFS), "Preferences path capacity");
struct PreferenceFiles
{
	struct ReplacementPaths paths;
	char previous[sizeof(LOCAL_PREFS ".previous")];
	char staged[sizeof(LOCAL_PREFS ".pending")];
	char lock[sizeof(LOCAL_PREFS ".lock")];
};

static void preferencePaths(struct PreferenceFiles *files, const char *path)
{
	files->paths = (struct ReplacementPaths){ path, files->previous, files->staged };
	strcpy(files->previous, path);
	strcpy(files->staged, path);
	strcpy(files->lock, path);
	size_t length = strlen(path);
	strcpy(files->previous + length, ".previous");
	strcpy(files->staged + length, ".pending");
	strcpy(files->lock + length, ".lock");
}

static BOOL readInteger(const char *text, int *value)
{
	const char *end;
	long parsed;
	if (!parseDecimal(text, &end, &parsed) || parsed < INT_MIN || parsed > INT_MAX)
		return FALSE;
	while (isAsciiSpace(*end))
		end++;
	if (*end != '\0')
		return FALSE;
	*value = (int)parsed;
	return TRUE;
}

static void readPreferences(struct FileStream *file, struct NativeSettings *settings)
{
	char line[512];
	while (readStreamLine(file, line, sizeof(line)))
	{
		if (!strchr(line, '\n') && !streamAtEnd(file))
		{
			int c;
			while ((c = readStreamByte(file)) != '\n' && c != FILE_STREAM_END)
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

enum { PREFERENCES_BUFFER_SIZE = 512 };

static struct FileStream *openPreferences(const char *path)
{
	struct PreferenceFiles files;
	preferencePaths(&files, path);
	struct FileStream *file = openFileStream(files.paths.current, FILE_STREAM_READ, PREFERENCES_BUFFER_SIZE);
	return file ? file : openFileStream(files.paths.previous, FILE_STREAM_READ, PREFERENCES_BUFFER_SIZE);
}

void loadNativeSettings(struct NativeSettings *settings)
{
	memset(settings, 0, sizeof(*settings));
	for (size_t i = 0; i < sizeof(preferences) / sizeof(*preferences); i++)
	{
		int *field = (int *)((char *)settings + preferences[i].offset);
		*field = preferences[i].defaultValue;
	}
	struct FileStream *file = openPreferences(ENV_PREFS);
	if (!file)
		file = openPreferences(LOCAL_PREFS);
	if (file)
	{
		readPreferences(file, settings);
		closeFileStream(file);
	}
	if (settings->screenshots.width <= 0)
		settings->screenshots.width = SMALL_WIDTH;
	if (settings->screenshots.height <= 0)
		settings->screenshots.height = SMALL_HEIGHT;
}

static BOOL writePreferences(struct FileStream *file, const void *data)
{
	const struct NativeSettings *settings = data;
	for (size_t i = 0; i < sizeof(preferences) / sizeof(*preferences); i++)
	{
		const int *field = (const int *)((const char *)settings + preferences[i].offset);
		char line[64];
		formatText(line, sizeof(line), "%s=%ld\n", preferences[i].key, (long)*field);
		if (!writeStream(file, line, strlen(line)))
			return FALSE;
	}
	return TRUE;
}

/* Any file that cannot be opened for reading counts as missing. */
static enum ReplacementStatus inspectPreference(const char *path)
{
	BPTR file = Open(path, MODE_OLDFILE);
	if (!file)
		return REPLACEMENT_MISSING;
	Close(file);
	return REPLACEMENT_OK;
}

static enum ReplacementStatus movePreference(const char *source, const char *target)
{
	return Rename(source, target) ? REPLACEMENT_OK : REPLACEMENT_ERROR;
}

static enum ReplacementStatus discardPreference(const char *path)
{
	return DeleteFile(path) ? REPLACEMENT_OK : REPLACEMENT_ERROR;
}

static const struct ReplacementFiles preferenceFiles = {
	.inspect = inspectPreference,
	.move = movePreference,
	.discard = discardPreference,
};

BOOL saveNativeSettings(const struct NativeSettings *settings)
{
	struct PreferenceFiles files;
	preferencePaths(&files, ENV_PREFS);
	if (inspectPreference(files.paths.current) != REPLACEMENT_OK &&
	    inspectPreference(files.paths.previous) != REPLACEMENT_OK)
		preferencePaths(&files, LOCAL_PREFS);
	/* The AmigaDOS MODE_NEWFILE handle holds an exclusive lock through promotion. */
	BPTR lock = Open(files.lock, MODE_NEWFILE);
	if (!lock)
		return FALSE;
	struct ReplacementResult result = {0};
	BOOL hasCurrent;
	if (recoverFileReplacement(&files.paths, &preferenceFiles, FALSE, &hasCurrent))
		result = replaceFileContents(&files.paths, &preferenceFiles,
			hasCurrent ? REPLACEMENT_BACKUP_REQUIRED : REPLACEMENT_NO_BACKUP,
			PREFERENCES_BUFFER_SIZE, writePreferences, settings);
	Close(lock);
	DeleteFile(files.lock);
	return result.replaced;
}

enum NativeScreenshotSize nativeScreenshotSize(const struct NativeScreenshotPreferences *screenshots)
{
	for (unsigned i = 0; i < SCREENSHOT_CUSTOM; i++)
		if (screenshots->width == previewSizes[i].width && screenshots->height == previewSizes[i].height)
			return i;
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
		.showDetailsAtStartup = !settings->hideDetailsAtStartup,
		.startWithFavourites = settings->startWithFavourites != 0,
	};
}

/* Maps the positive dialog state back to the stored preference values. */
BOOL applyNativeSettingsDraft(const struct NativeSettingsDraft *draft, struct NativeSettings *edited)
{
	unsigned size = draft->screenshotSize;
	struct NativeScreenshotPreferences dimensions = { draft->width, draft->height };
	if (size < SCREENSHOT_CUSTOM)
		dimensions = previewSizes[size];
	else if (size != SCREENSHOT_CUSTOM || dimensions.width <= 0 || dimensions.height <= 0)
		return FALSE;
	edited->screenshots = dimensions;
	edited->searchOnEnter = draft->filterUseEnter ? 1 : 0;
	edited->saveStatsOnExit = draft->saveStatsOnExit ? 1 : 0;
	edited->hideDetailsAtStartup = draft->showDetailsAtStartup ? 0 : 1;
	edited->startWithFavourites = draft->startWithFavourites ? 1 : 0;
	return TRUE;
}
