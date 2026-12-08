#define SCAN_BENCH_DRAWER "SYS:ScanBench/"
#define CSV_LIST_NAME "gameslist.csv"
enum { SAVED_LIST_NAME_LIMIT = 30, SAVED_LIST_PATH_SIZE = sizeof(SCAN_BENCH_DRAWER) + SAVED_LIST_NAME_LIMIT };

static BOOL savedListNameValid(const char *name)
{
	/* Keep in sync with the host guard in benchmark_rows.py. */
	static const char *const reserved[] = {
		APP_FILE_STEM_LOWER, APP_FILE_STEM_LOWER ".iff", "launcher", "genres", "uilibrary",
		APP_PREFERENCES_FILE, APP_PREFERENCES_FILE ".previous", APP_PREFERENCES_FILE ".pending",
		APP_PREFERENCES_FILE ".lock",
		"repos.prefs", "repos.prefs.previous", "repos.prefs.next", "repos.prefs.lock",
	};
	char folded[SAVED_LIST_NAME_LIMIT + 1];
	size_t length = strlen(name);
	if (!length || length > SAVED_LIST_NAME_LIMIT)
		return FALSE;
	for (size_t i = 0; i < length; i++)
	{
		char c = name[i];
		BOOL alphanumeric = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
		if (!alphanumeric && (!i || (c != '.' && c != '_' && c != '-')))
			return FALSE;
		folded[i] = c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
	}
	folded[length] = '\0';
	for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); i++)
		if (!strcmp(folded, reserved[i]))
			return FALSE;
	if (!strcmp(folded, CSV_LIST_NAME) && strcmp(name, CSV_LIST_NAME))
		return FALSE;
	return TRUE;
}

static BOOL savedListPath(char path[SAVED_LIST_PATH_SIZE], const char *name)
{
	if (!savedListNameValid(name))
		return FALSE;
	strcpy(path, SCAN_BENCH_DRAWER);
	strcat(path, name);
	return TRUE;
}
