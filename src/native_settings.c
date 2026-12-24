#include "format_text.h"

/* ReAction preferences are stored as key=value lines in whd-launcher.prefs. */

#include <limits.h>
#include <stddef.h>
#include <string.h>

#include <proto/dos.h>

#include "ascii_text.h"
#include "file_replacement.h"
#include "file_stream.h"
#include "native_settings.h"

#define PREFERENCES_BASENAME "whd-launcher.prefs"

static const struct Preference
{
	const char *key;
	unsigned char offset, defaultValue;
} preferences[] = {
	{ "filter_use_enter", offsetof(struct NativeSettings, searchOnEnter), TRUE },
	{ "hide_side_panel", offsetof(struct NativeSettings, view.hideDetails), FALSE },
	{ "start_with_favorites", offsetof(struct NativeSettings, view.favourites), FALSE },
	{ "save_stats_on_exit", offsetof(struct NativeSettings, saveStatsOnExit), TRUE },
	{ "remember_view", offsetof(struct NativeSettings, rememberView), FALSE },
	{ "window_left", offsetof(struct NativeSettings, view.left), 0 },
	{ "window_top", offsetof(struct NativeSettings, view.top), 0 },
	{ "window_width", offsetof(struct NativeSettings, view.width), 0 },
	{ "window_height", offsetof(struct NativeSettings, view.height), 0 },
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
			skipStreamLine(file);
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

static void readSettings(struct NativeSettings *settings, struct FileStream *file)
{
	/* The table supplies every field before any file overrides are applied. */
	for (size_t i = 0; i < sizeof(preferences) / sizeof(*preferences); i++)
	{
		int *field = (int *)((char *)settings + preferences[i].offset);
		*field = preferences[i].defaultValue;
	}
	if (file)
	{
		readPreferences(file, settings);
		closeFileStream(file);
	}
}

void loadNativeSettings(struct NativeSettings *settings)
{
	struct FileStream *file = openPreferences(ENV_PREFS);
	readSettings(settings, file ? file : openPreferences(LOCAL_PREFS));
	/* Without Remember my view, every start uses the default view. */
	if (!settings->rememberView)
		settings->view = (struct NativeView){0};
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

BOOL saveNativeSettings(const struct NativeSettings *settings, size_t offset, size_t size)
{
	struct PreferenceFiles files;
	preferencePaths(&files, ENV_PREFS);
	if (preferenceFiles.inspect(files.paths.current) != REPLACEMENT_OK &&
	    preferenceFiles.inspect(files.paths.previous) != REPLACEMENT_OK)
		preferencePaths(&files, LOCAL_PREFS);
	/* The AmigaDOS MODE_NEWFILE handle holds an exclusive lock through promotion. */
	BPTR lock = Open(files.lock, MODE_NEWFILE);
	if (!lock)
		return FALSE;
	struct ReplacementResult result = {0};
	BOOL hasCurrent;
	/* Change only the given fields of the file as it is now, keeping what another running copy saved.
	 * The view is not saved once that file turns Remember my view off. */
	if (recoverFileReplacement(&files.paths, &preferenceFiles, FALSE, &hasCurrent))
	{
		struct FileStream *file = hasCurrent ?
			openFileStream(files.paths.current, FILE_STREAM_READ, PREFERENCES_BUFFER_SIZE) : NULL;
		if (file || !hasCurrent)
		{
			struct NativeSettings latest;
			readSettings(&latest, file);
			memcpy((char *)&latest + offset, (const char *)settings + offset, size);
			result.replaced = offset == offsetof(struct NativeSettings, view) && !latest.rememberView;
			if (!result.replaced)
				result = replaceFileContents(&files.paths, &preferenceFiles,
						hasCurrent ? REPLACEMENT_BACKUP_REQUIRED : REPLACEMENT_NO_BACKUP,
						PREFERENCES_BUFFER_SIZE, writePreferences, &latest);
		}
	}
	Close(lock);
	DeleteFile(files.lock);
	return result.replaced;
}
