#define SMOKE_LIST_DRAWER "LauncherTest:"
#define SMOKE_LIST_SNAPSHOTS SMOKE_LIST_DRAWER "library-snapshots/"
#define SMOKE_LIST_SAVES SMOKE_LIST_SNAPSHOTS "saves.log"
#define SMOKE_LIST_PATH SMOKE_LIST_DRAWER CSV_LIST_NAME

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
	snprintf(destination, sizeof(destination), SMOKE_LIST_SNAPSHOTS "%s.csv", stage);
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
