/* Drive the protected list through the same Intuition controls as an ordinary list. */

static BOOL readSkippedRowsMarker(const char *path)
{
	for (int retry = 0; retry < 75; retry++)
	{
		FILE *file = fopen(path, "r");
		if (file)
		{
			char line[16];
			BOOL read = fgets(line, sizeof(line), file) != NULL;
			fclose(file);
			if (read)
				return !strcmp(line, "PASS\n");
		}
		Delay(4);
	}
	printf("FAIL: no success marker at %s\n", path);
	return FALSE;
}

static BOOL checkProtectedSave(const char *action, const char *original, int attempts)
{
	for (int retry = 0; retry < 75; retry++)
	{
		int count = 0;
		FILE *log = fopen("GameLaunchTest:saved-list-attempts.log", "r");
		if (log)
		{
			char line[8];
			while (fgets(line, sizeof(line), log) && !strcmp(line, "P\n"))
				count++;
			BOOL protected = feof(log) && !ferror(log);
			fclose(log);
			if (!protected || count > attempts)
				break;
		}
		if (count == attempts)
		{
			char current[700];
			BPTR drawer = Lock("GameLaunchTest:.gamelaunch-save", SHARED_LOCK);
			LONG error = IoErr();
			if (drawer)
				UnLock(drawer);
			if (!drawer && error == ERROR_OBJECT_NOT_FOUND &&
			    expectGameEditFileText(current, sizeof(current)) && !strcmp(original, current))
			{
				printf("PASS: %s kept the original CSV and used %d protected save attempts\n", action, count);
				return TRUE;
			}
			break;
		}
		Delay(4);
	}
	printf("FAIL: %s changed the CSV, touched staging, or had an unexpected save attempt\n", action);
	return FALSE;
}

static BOOL dismissSavedListWarning(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState warning;
	for (int retry = 0; retry < 100; retry++)
	{
		if (snapshotWindow(screen, &warning, "GameLaunch error"))
			return click(io, screen, warning.left + warning.width / 2,
				warning.top + warning.height - warning.borderBottom - 8) &&
				waitForGameEditClose(screen, "GameLaunch error");
		Delay(4);
	}
	puts("FAIL: scan did not show the saved-list protection requester");
	return FALSE;
}

static BOOL exerciseSkippedRows(struct IOStdReq *io, struct Screen *screen, BOOL saveOnExit)
{
	char original[700];
	struct WindowState main;
	if (!expectTitle(screen, "GameLaunch") || !expectGameEditFileText(original, sizeof(original)) ||
	    !snapshot(screen, &main) || !scanRepositories(io, screen, &main) ||
	    !dismissSavedListWarning(io, screen) || !checkProtectedSave("scan", original, 1))
		return FALSE;
	Delay(10);
	if (!gameEditKey(io, 0x4d, 0) || !expectTitle(screen, "GameLaunch - alpha") ||
	    !gameEditKey(io, 0x4d, 0) || !expectTitle(screen, "GameLaunch - beta") ||
	    !gameEditKey(io, 0x4d, 0) || !expectTitle(screen, "GameLaunch - scanned fixture"))
	{
		puts("FAIL: Down did not visit the two loaded rows and the new scan row");
		return FALSE;
	}
	puts("PASS: the protected scan added a selectable row in memory");
	if (!gameEditKey(io, 0x4c, 0) || !expectTitle(screen, "GameLaunch - beta") ||
	    !gameEditKey(io, 0x4c, 0) || !expectTitle(screen, "GameLaunch - alpha"))
	{
		puts("FAIL: Up did not return to alpha for Item Information");
		return FALSE;
	}
	if (!editInfoFixture(io, screen, TRUE) || !expectTitle(screen, "GameLaunch") ||
	    !gameEditKey(io, 0x4d, 0) || !expectTitle(screen, "GameLaunch - beta") ||
	    !checkProtectedSave("Item Information", original, 2))
	{
		puts("FAIL: Item Information did not hide alpha and leave beta selectable");
		return FALSE;
	}
	if (!editPropertiesFixture(io, screen, TRUE) || !checkProtectedSave("Properties", original, 3))
	{
		puts("FAIL: Properties did not apply the change to beta");
		return FALSE;
	}
	if (!addGameEditFixture(io, screen, TRUE) || !expectTitle(screen, "GameLaunch - added") ||
	    !checkProtectedSave("Add a Game", original, 4))
	{
		puts("FAIL: Add a Game did not select the new executable");
		return FALSE;
	}

	if (!gameEditKey(io, KEY_RETURN, 0) || !readSkippedRowsMarker("GameLaunchTest:joystick-launch.txt") ||
	    !checkProtectedSave("launch", original, saveOnExit ? 4 : 5) ||
	    !snapshot(screen, &main) || !pressWindowMenuKey(io, screen, &main, KEY_QUIT) ||
	    !readSkippedRowsMarker("GameLaunchTest:app-result.txt"))
		return FALSE;
	return checkProtectedSave("Quit", original, 5);
}
