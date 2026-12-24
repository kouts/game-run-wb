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

/* The keys in file order, each with its field below. */
static const char preferenceKeys[] = "filter_use_enter\0hide_side_panel\0start_with_favorites\0"
	"save_stats_on_exit\0remember_view\0window_left\0window_top\0window_width\0window_height";
static const unsigned char preferenceFields[] = {
	offsetof(struct NativeSettings, searchOnEnter),
	offsetof(struct NativeSettings, view.hideDetails),
	offsetof(struct NativeSettings, view.favourites),
	offsetof(struct NativeSettings, saveStatsOnExit),
	offsetof(struct NativeSettings, rememberView),
	offsetof(struct NativeSettings, view.left),
	offsetof(struct NativeSettings, view.top),
	offsetof(struct NativeSettings, view.width),
	offsetof(struct NativeSettings, view.height),
};

/* Keep the generated names alive throughout recovery and promotion.
 * Only these two fixed base paths are used. Size for the longer one. */
#define ENV_PREFS "ENVARC:" PREFERENCES_BASENAME
#define LOCAL_PREFS "PROGDIR:" PREFERENCES_BASENAME
_Static_assert(sizeof(ENV_PREFS) <= sizeof(LOCAL_PREFS), "Preferences path capacity");
/* The previous copy, the staged copy and the writer lock, named after the base path. */
enum { PREFERENCE_PREVIOUS, PREFERENCE_STAGED, PREFERENCE_LOCK, PREFERENCE_NAMES };
struct PreferenceFiles
{
	struct ReplacementPaths paths;
	char names[PREFERENCE_NAMES][sizeof(LOCAL_PREFS ".previous")];
};

static void preferencePaths(struct PreferenceFiles *files, const char *path)
{
	files->paths = (struct ReplacementPaths){ path, files->names[PREFERENCE_PREVIOUS], files->names[PREFERENCE_STAGED] };
	const char *suffix = ".previous\0.pending\0.lock";
	for (int i = 0; i < PREFERENCE_NAMES; i++)
	{
		strcpy(files->names[i], path);
		strcpy(files->names[i] + strlen(path), suffix);
		suffix += strlen(suffix) + 1;
	}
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
		const char *key = preferenceKeys;
		for (size_t i = 0; i < sizeof(preferenceFields); i++, key += strlen(key) + 1)
			if (!strcmp(line, key))
			{
				int *field = (int *)((char *)settings + preferenceFields[i]);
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

static BOOL readSettings(struct NativeSettings *settings, struct FileStream *file)
{
	/* Every field has its default before any file overrides are applied. */
	*settings = (struct NativeSettings){ .searchOnEnter = TRUE, .saveStatsOnExit = TRUE };
	if (!file)
		return TRUE;
	readPreferences(file, settings);
	BOOL failed = streamFailed(file);
	return closeFileStream(file) && !failed;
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
	const char *key = preferenceKeys;
	for (size_t i = 0; i < sizeof(preferenceFields); i++, key += strlen(key) + 1)
	{
		const int *field = (const int *)((const char *)settings + preferenceFields[i]);
		char line[64];
		formatText(line, sizeof(line), "%s=%ld\n", key, (long)*field);
		if (!writeStream(file, line, strlen(line)))
			return FALSE;
	}
	return TRUE;
}

BOOL saveNativeSettings(const void *value, size_t offset, size_t size)
{
	struct PreferenceFiles files;
	preferencePaths(&files, ENV_PREFS);
	if (preferenceFiles.inspect(files.paths.current) != REPLACEMENT_OK &&
	    preferenceFiles.inspect(files.paths.previous) != REPLACEMENT_OK)
		preferencePaths(&files, LOCAL_PREFS);
	/* The AmigaDOS MODE_NEWFILE handle holds an exclusive lock through promotion. */
	BPTR lock = Open(files.names[PREFERENCE_LOCK], MODE_NEWFILE);
	if (!lock)
		return FALSE;
	BOOL saved = FALSE;
	BOOL hasCurrent;
	/* Change only the given fields of the file as it is now, keeping what another running copy saved.
	 * The view is not saved once that file turns Remember my view off. */
	if (recoverFileReplacement(&files.paths, &preferenceFiles, FALSE, &hasCurrent))
	{
		struct FileStream *file = hasCurrent ?
			openFileStream(files.paths.current, FILE_STREAM_READ, PREFERENCES_BUFFER_SIZE) : NULL;
		struct NativeSettings latest;
		if ((file || !hasCurrent) && readSettings(&latest, file))
		{
			memcpy((char *)&latest + offset, value, size);
			saved = offset == offsetof(struct NativeSettings, view) && !latest.rememberView;
			if (!saved)
				saved = replaceFileContents(&files.paths, &preferenceFiles,
						hasCurrent ? REPLACEMENT_BACKUP_REQUIRED : REPLACEMENT_NO_BACKUP,
						PREFERENCES_BUFFER_SIZE, writePreferences, &latest).replaced;
		}
	}
	Close(lock);
	DeleteFile(files.names[PREFERENCE_LOCK]);
	return saved;
}
