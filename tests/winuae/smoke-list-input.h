#define SMOKE_LIST_DRAWER "LauncherTest:"
#define SMOKE_LIST_SNAPSHOTS SMOKE_LIST_DRAWER "library-snapshots/"
#define SMOKE_LIST_SAVES SMOKE_LIST_SNAPSHOTS "saves.log"
enum { SMOKE_LIST_PATH_SIZE = sizeof(SMOKE_LIST_DRAWER) + SAVED_LIST_NAME_LIMIT };

static BOOL smokeListNameValid(const char *name)
{
	/* Keep in sync with SMOKE_LIBRARY_RESERVED in smoke.py. */
	static const char *const reserved[] = {
		"library-snapshots", SMOKE_PACKAGE_ARCHIVE, "run", "run-native-app", "fail-after-app",
		"a.csv", "metadata-import-results.txt",
		"product-identity.h",
		"native-input", "native-input.c", "launch-clock.h", "snapshot-frame", "snapshot-frame.c",
		"asl-picker.ppm", "asl-picker.log", "add-game-picker.ppm", "add-game-picker.log",
		"add-game-form.ppm", "add-game-form.log", "game-information.ppm", "game-information.log",
		"game-edit-values.txt",
		"launch-options-tooltypes.ppm", "launch-options-tooltypes.log",
		"game-edit-fixture", "game-edit-fixture.c", "edits", "screenshots", "expected-slaves.txt", "rows.prefs",
		"game-edit-controls.txt", "game-edit-setup.log", "native-geometry.txt", "rows.tsv", "probe.log",
		"app.log", "app-result.txt", "app-result.tmp", "result.txt", "version.txt", "source.sha256",
		"guest-tools.txt", "capture.log", "launcher-window.ppm", "live-search", "enter-search",
		"benchmark-memory-input.h", "game-edit-input.h", "preview-input.h", "repositories-input.h",
		"saved-list-input.h", "scan-bench-input.h", "scan-phases-status-input.h", "search-input.h",
		"settings-input.h", "skipped-rows-input.h", "smoke-list-input.h", "ui-list-raster-input.h",
		"ui-perf-input.h", "ui-perf-wire-input.h",
	};
	if (!savedListNameValid(name))
		return FALSE;
	char folded[SAVED_LIST_NAME_LIMIT + 1];
	size_t length = strlen(name);
	for (size_t i = 0; i < length; i++)
		folded[i] = name[i] >= 'A' && name[i] <= 'Z' ? name[i] + ('a' - 'A') : name[i];
	folded[length] = '\0';
	for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); i++)
		if (!strcmp(folded, reserved[i]))
			return FALSE;
	return TRUE;
}

static BOOL smokeListPath(char path[SMOKE_LIST_PATH_SIZE], const char *name)
{
	if (!smokeListNameValid(name))
	{
		puts("FAIL: invalid smoke saved-list filename");
		return FALSE;
	}
	strcpy(path, SMOKE_LIST_DRAWER);
	strcat(path, name);
	return TRUE;
}

static BOOL smokeListPresent(const char *path)
{
	BPTR lock = Lock(path, ACCESS_READ);
	if (!lock)
		printf("FAIL: could not find smoke library %s\n", path);
	else
		UnLock(lock);
	return lock != 0;
}

static BOOL smokeStagingAbsent(void)
{
	BPTR drawer = Lock(SMOKE_LIST_DRAWER ".gameslist-save", SHARED_LOCK);
	LONG error = IoErr();
	if (drawer)
		UnLock(drawer);
	return !drawer && error == ERROR_OBJECT_NOT_FOUND;
}

/* The disposable app records each result after promotion and staging cleanup. */
enum { SMOKE_SAVE_UNREADABLE = -1, SMOKE_SAVE_FAILED = -2 };

static int smokeListSaves(void)
{
	FILE *file = fopen(SMOKE_LIST_SAVES, "rb");
	if (!file)
		return SMOKE_SAVE_UNREADABLE;
	int count = 0, byte;
	while ((byte = fgetc(file)) == 'S')
		count++;
	BOOL complete = byte == EOF && !ferror(file);
	int closed = fclose(file);
	if (byte == 'F')
		return SMOKE_SAVE_FAILED;
	return closed == 0 && complete ? count : SMOKE_SAVE_UNREADABLE;
}

static BOOL captureSmokeListWithin(const char *path, const char *stage, int saves, int seconds)
{
	int actual;
	for (int retry = 0; ; retry++)
	{
		actual = smokeListSaves();
		if (actual == SMOKE_SAVE_FAILED)
		{
			printf("FAIL: %s native saved-list replacement failed\n", stage);
			return FALSE;
		}
		if (actual == saves)
			break;
		if (actual > saves || retry == seconds * 10)
		{
			printf("FAIL: %s expected %d successful saves, got %d\n", stage, saves, actual);
			return FALSE;
		}
		Delay(5);
	}
	char destination[80];
	snprintf(destination, sizeof(destination), SMOKE_LIST_SNAPSHOTS "%s.%s", stage,
		!strcmp(path, SMOKE_LIST_DRAWER CSV_LIST_NAME) ? "csv" : "raw");
	FILE *input = fopen(path, "rb");
	if (!input)
		return FALSE;
	FILE *output = fopen(destination, "wb");
	BOOL copied = output != NULL;
	if (output)
	{
		char buffer[1024];
		size_t count;
		while ((count = fread(buffer, 1, sizeof(buffer), input)) != 0)
			if (fwrite(buffer, 1, count, output) != count)
			{
				copied = FALSE;
				break;
			}
		if (fclose(output))
			copied = FALSE;
	}
	if (ferror(input) || !copied)
	{
		fclose(input);
		printf("FAIL: could not capture %s\n", stage);
		return FALSE;
	}
	return fclose(input) == 0;
}

static BOOL captureSmokeList(const char *path, const char *stage, int saves)
{
	return captureSmokeListWithin(path, stage, saves, 10);
}
