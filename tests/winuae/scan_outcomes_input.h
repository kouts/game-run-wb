#ifndef SCAN_OUTCOMES_INPUT_H
#define SCAN_OUTCOMES_INPUT_H

#define SCAN_OUTCOMES_FIRST "LauncherTest:FirstScan"
#define SCAN_OUTCOMES_MORE "LauncherTest:MoreScan"
#define SCAN_OUTCOMES_OVERLAP SCAN_OUTCOMES_MORE "/GameTwo"
#define SCAN_OUTCOMES_FAILED "LauncherTest:FailedScan"
#define SCAN_OUTCOMES_ALL SCAN_OUTCOMES_FIRST "\n" SCAN_OUTCOMES_OVERLAP "\n" SCAN_OUTCOMES_MORE "\n"
#define SCAN_OUTCOMES_READDED SCAN_OUTCOMES_OVERLAP "\n" SCAN_OUTCOMES_MORE "\n" SCAN_OUTCOMES_FIRST "\n"

static BOOL waitForScanOutcomeStatus(const char *expected)
{
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		Delay(GAME_EDIT_POLL_TICKS);
		FILE *file = fopen("LauncherTest:scan-status.txt", "rb");
		if (file)
		{
			BOOL matches = readRepositoryContents(file, expected);
			fclose(file);
			if (matches)
				return TRUE;
		}
	}
	printf("FAIL: scan status did not reach '%s'\n", expected);
	return FALSE;
}

static BOOL expectScanOutcomeRequesterCount(unsigned expected, const char *stage)
{
	FILE *file = fopen("LauncherTest:scan-success-requesters.txt", "rb");
	if (!file)
	{
		if (!expected)
			return TRUE;
		printf("FAIL: could not read successful scan requester capture after %s\n", stage);
		return FALSE;
	}
	char actual[1024];
	size_t size = fread(actual, 1, sizeof(actual) - 1, file);
	BOOL complete = size < sizeof(actual) - 1 && !ferror(file);
	fclose(file);
	actual[size] = '\0';
	unsigned count = 0;
	for (size_t i = 0; i < size; i++)
		count += actual[i] == '\n';
	if (!complete || count != expected * 3)
	{
		printf("FAIL: expected %u successful scan requester(s) after %s, observed %u\n",
			expected, stage, count / 3);
		return FALSE;
	}
	return TRUE;
}

static BOOL acknowledgeScanOutcome(struct IOStdReq *io, struct Screen *screen,
	const char *message, const char *restoredStatus, unsigned total)
{
	char expected[512];
	snprintf(expected, sizeof(expected), "%s\nOK\n%s\n", scanDialogTitle, message);
	struct WindowState requester = {0};
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		if (snapshotWindow(screen, &requester, scanDialogTitle) && requester.active)
			break;
		Delay(GAME_EDIT_POLL_TICKS);
	}
	if (!requester.active || strcmp(requester.title, scanDialogTitle) ||
	    !expectScanOutcomeRequesterCount(total, "successful scan"))
	{
		printf("FAIL: successful requester state title='%s' active=%d\n",
			requester.title, requester.active);
		return FALSE;
	}
	FILE *file = fopen("LauncherTest:scan-success-requesters.txt", "rb");
	char actual[1024];
	size_t size = file ? fread(actual, 1, sizeof(actual) - 1, file) : 0;
	BOOL captured = file && size < sizeof(actual) - 1 && !ferror(file);
	if (file)
		fclose(file);
	actual[size] = '\0';
	if (!captured || size < strlen(expected) || strcmp(actual + size - strlen(expected), expected))
	{
		printf("FAIL: the successful scan requester text did not match '%s'\n", message);
		return FALSE;
	}
	/* Intuition's documented system-request shortcut activates the sole OK gadget. */
	if (!waitForScanOutcomeStatus(restoredStatus) || !gameEditKey(io, 0x35, IEQUALIFIER_LCOMMAND))
		return FALSE;
	/* Read-only observation starts immediately after Left Amiga+B closes EasyRequest. */
	struct WindowState main;
	return waitForNativeList(screen, &main) && waitForScanOutcomeStatus(restoredStatus) &&
	       expectScanOutcomeRequesterCount(total, "Left Amiga+B dismissal");
}

static BOOL readScanOutcomeSnapshot(char *bytes, size_t capacity, size_t *size)
{
	FILE *file = fopen(SMOKE_LIST_PATH, "rb");
	if (!file)
	{
		puts("FAIL: could not read the scan outcomes snapshot");
		return FALSE;
	}
	*size = fread(bytes, 1, capacity, file);
	BOOL complete = *size < capacity && !ferror(file);
	fclose(file);
	if (!complete)
	{
		puts("FAIL: could not read the complete scan outcomes snapshot");
		return FALSE;
	}
	bytes[*size] = '\0';
	return TRUE;
}

static BOOL expectScanOutcomeSnapshot(const char *expected, size_t expectedSize, const char *stage)
{
	char actual[2048];
	size_t size;
	if (readScanOutcomeSnapshot(actual, sizeof(actual), &size) &&
	    size == expectedSize && !memcmp(actual, expected, size))
		return TRUE;
	printf("FAIL: saved snapshot changed after %s\n", stage);
	return FALSE;
}

static BOOL expectScanOutcomeRecords(int expected, const char *lastPath, const char *absent, const char *stage)
{
	FILE *file = fopen(SMOKE_LIST_PATH, "rb");
	if (!file)
		return FALSE;
	struct SnapshotRow row;
	int records = 0, status = skipSnapshotLocations(file) ? readSnapshotRow(file, &row) : -1;
	BOOL matches = TRUE, freshLast = FALSE;
	while (status == 1)
	{
		records++;
		if (absent && strstr(row.path, absent))
			matches = FALSE;
		freshLast = lastPath && !strcmp(row.path, lastPath) && !strcmp(row.title, "Game One") && !row.fields;
		status = readSnapshotRow(file, &row);
	}
	fclose(file);
	if (status || !matches || records != expected || (lastPath && !freshLast))
	{
		printf("FAIL: saved scan records differ after %s\n", stage);
		return FALSE;
	}
	return TRUE;
}

static BOOL expectOverlapScanRecords(void)
{
	static const char *const paths[] = {
		SCAN_OUTCOMES_FIRST "/GameOne/Run.slave", SCAN_OUTCOMES_OVERLAP "/Run.slave",
		SCAN_OUTCOMES_MORE "/GameThree/Run.slave"
	};
	FILE *file = fopen(SMOKE_LIST_PATH, "rb");
	if (!file)
		return FALSE;
	struct SnapshotRow row;
	unsigned int seen = 0;
	int status = skipSnapshotLocations(file) ? readSnapshotRow(file, &row) : -1;
	while (status == 1)
	{
		unsigned int i = 0;
		while (i < 3 && strcmp(row.path, paths[i]))
			i++;
		if (i == 3 || (seen & (1u << i)))
			break;
		seen |= 1u << i;
		status = readSnapshotRow(file, &row);
	}
	fclose(file);
	return status == 0 && seen == 7;
}

/* Both headings occupy the client area above the ListBrowser.
 * The repository observer checks the row data separately. */
static BOOL readScanOutcomeHeading(struct Screen *screen, const struct RepositoryState *state, ULONG *hash)
{
	const struct RepositoryControl *list = &state->control[RP_LIST];
	int left = list->x + 2, right = list->x + list->width - 2;
	int top = state->window.top + state->window.borderTop, bottom = list->y;
	if (left < 0 || top < 0 || right > screen->Width || bottom > screen->Height ||
	    left >= right || top >= bottom)
	{
		puts("FAIL: the Game Locations heading is outside the dialog");
		return FALSE;
	}
	WaitBlit();
	*hash = 2166136261UL;
	for (int y = top; y < bottom; y++)
		for (int x = left; x < right; x++)
		{
			LONG pen = ReadPixel(&screen->RastPort, x, y);
			if (pen < 0)
				return FALSE;
			*hash = (*hash ^ (ULONG)pen) * 16777619UL;
		}
	return TRUE;
}

static BOOL removeFirstScanOutcomeLocation(struct IOStdReq *io, struct Screen *screen,
	struct RepositoryState *state, const char *rows)
{
	const struct RepositoryControl *list = &state->control[RP_LIST];
	return click(io, screen, list->x + list->width / 3, list->y + 2 + state->window.fontHeight / 2) &&
	       expectRepositoryState(screen, state, rows, 0, FALSE, "select location") &&
	       answerLocationRemoval(io, screen, state, REMOVAL_WITHOUT_BACKUP) &&
	       expectRepositoryState(screen, state, strchr(rows, '\n') + 1, -1, FALSE, "remove location");
}

static BOOL dismissScanOutcomeError(struct IOStdReq *io, struct Screen *screen,
	const char *title, const struct WindowState *parent)
{
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		struct WindowState error;
		if (snapshotWindow(screen, &error, title) && error.active &&
		    (!parent || error.width != parent->width || error.height != parent->height))
		{
			if (!click(io, screen, error.left + error.width / 2,
			    error.top + error.height - error.borderBottom - 8))
				return FALSE;
			if (!parent)
				return waitForGameEditClose(screen, title);
			for (int wait = 0; wait < GAME_EDIT_POLL_ATTEMPTS; wait++)
			{
				if (snapshotWindow(screen, &error, title) && windowAcceptsInput(&error) &&
				    error.width == parent->width && error.height == parent->height)
					return TRUE;
				Delay(GAME_EDIT_POLL_TICKS);
			}
			puts("FAIL: the location dialog did not return after dismissing the save error");
			return FALSE;
		}
		Delay(GAME_EDIT_POLL_TICKS);
	}
	printf("FAIL: expected the save error requester titled '%s'\n", title);
	return FALSE;
}

static BOOL createScanOutcomeBlocker(const char *path)
{
	BPTR drawer = CreateDir(path);
	if (!drawer)
	{
		printf("FAIL: could not create the save blocker %s\n", path);
		return FALSE;
	}
	UnLock(drawer);
	return TRUE;
}

static BOOL createScanOutcomeFileBlocker(const char *path)
{
	BPTR file = Open(path, MODE_NEWFILE);
	if (!file)
	{
		printf("FAIL: could not create the save blocker file %s\n", path);
		return FALSE;
	}
	Close(file);
	return TRUE;
}

static BOOL retryFirstScanOutcome(struct IOStdReq *io, struct Screen *screen,
	struct RepositoryState *state)
{
	static const char rows[] = SCAN_OUTCOMES_FIRST "\n";
	static const char lock[] = SMOKE_LIST_DRAWER SNAPSHOT_SAVE_DRAWER;
	if (!typeRepositoryPath(io, screen, state, SCAN_OUTCOMES_FIRST) ||
	    !expectRepositoryState(screen, state, rows, -1, TRUE, "first location draft") ||
	    !expectRepositoryPrimaryState(state, FALSE, "first location draft") ||
	    !createScanOutcomeFileBlocker(lock))
		return FALSE;

	BOOL retained = clickRepositoryControl(io, screen, state, RP_SAVE) &&
		waitForGameEditClose(screen, repositoriesTitle) &&
		dismissScanOutcomeError(io, screen, APP_DISPLAY_NAME " Error", NULL) &&
		waitForScanOutcomeStatus("Could not save the scanned library.\n") &&
		expectScanOutcomeRequesterCount(0, "failed atomic scan save") &&
		expectRepositoriesFile("", "failed atomic scan save") &&
		expectScanOutcomeSnapshot(EMPTY_SNAPSHOT_BYTES, sizeof(EMPTY_SNAPSHOT_BYTES) - 1, "failed atomic scan save");
	if (!DeleteFile(lock))
	{
		puts("FAIL: could not remove the repository save blocker");
		return FALSE;
	}
	return retained && openRepositoriesEditor(io, screen) &&
	       expectRepositoryState(screen, state, "", -1, FALSE, "reopen after failed atomic save") &&
	       typeRepositoryPath(io, screen, state, SCAN_OUTCOMES_FIRST) &&
	       expectRepositoryState(screen, state, rows, -1, TRUE, "retry location") &&
	       clickRepositoryControl(io, screen, state, RP_SAVE) &&
	       waitForGameEditClose(screen, repositoriesTitle) &&
	       expectRepositoriesFile(rows, "first Save & Scan retry") &&
	       acknowledgeScanOutcome(io, screen, "Scan complete. 1 new game added.",
		"Games shown: 1\n", 1) &&
	       waitForSavedList(SCAN_OUTCOMES_FIRST "/GameOne/Run.slave");
}

static BOOL exerciseFailedScanOutcomeSave(struct IOStdReq *io, struct Screen *screen,
	const char *csv, size_t size)
{
	static const char drawer[] = SMOKE_LIST_DRAWER SNAPSHOT_SAVE_DRAWER;
	static const char lock[] = SMOKE_LIST_DRAWER SNAPSHOT_SAVE_DRAWER "/write.lock";
	struct RepositoryState state;
	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, &state, "", -1, FALSE, "reopen after clearing locations") ||
	    !expectRepositoryPrimaryState(&state, TRUE, "reopen after clearing locations") ||
	    !typeRepositoryPath(io, screen, &state, SCAN_OUTCOMES_FAILED) ||
	    !expectRepositoryState(screen, &state, SCAN_OUTCOMES_FAILED "\n", -1, TRUE, "library save test") ||
	    !createScanOutcomeBlocker(drawer))
		return FALSE;

	BOOL blocked = createScanOutcomeBlocker(lock);
	BOOL failed = blocked && clickRepositoryControl(io, screen, &state, RP_SAVE) &&
		waitForGameEditClose(screen, repositoriesTitle) &&
		expectRepositoriesFile("", "failed library save") &&
		dismissScanOutcomeError(io, screen, APP_DISPLAY_NAME " Error", NULL) &&
		waitForScanOutcomeStatus("Could not save the scanned library.\n") &&
		expectScanOutcomeRequesterCount(5, "failed library save") &&
		expectScanOutcomeSnapshot(csv, size, "failed library save");
	BOOL removed = !blocked || DeleteFile(lock);
	if (!DeleteFile(drawer) || !removed)
	{
		puts("FAIL: could not clean up the library save blocker");
		return FALSE;
	}
	return failed;
}

/* A removed row left in memory would match the re-added path and count no new game. */
static BOOL forgetAndReaddScanOutcomeLocation(struct IOStdReq *io, struct Screen *screen,
	struct RepositoryState *state)
{
	static const char all[] = SCAN_OUTCOMES_ALL;
	static const char withoutFirst[] = SCAN_OUTCOMES_OVERLAP "\n" SCAN_OUTCOMES_MORE "\n";
	static const char readded[] = SCAN_OUTCOMES_READDED;
	static const char freshPath[] = SCAN_OUTCOMES_FIRST "/GameOne/Run.slave";
	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, state, all, -1, FALSE, "remove scanned location draft") ||
	    !removeFirstScanOutcomeLocation(io, screen, state, all) ||
	    !clickRepositoryControl(io, screen, state, RP_SAVE) || !waitForGameEditClose(screen, repositoriesTitle) ||
	    !acknowledgeScanOutcome(io, screen, "Scan complete. No new games found.", "Games shown: 2\n", 4) ||
	    !expectRepositoriesFile(withoutFirst, "removing a scanned location") ||
	    !expectScanOutcomeRecords(2, NULL, SCAN_OUTCOMES_FIRST "/", "removing a scanned location") ||
	    !openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, state, withoutFirst, -1, FALSE, "re-add scanned location draft") ||
	    !typeRepositoryPath(io, screen, state, SCAN_OUTCOMES_FIRST) ||
	    !expectRepositoryState(screen, state, readded, -1, TRUE, "re-added scanned location") ||
	    !clickRepositoryControl(io, screen, state, RP_SAVE) || !waitForGameEditClose(screen, repositoriesTitle) ||
	    !acknowledgeScanOutcome(io, screen, "Scan complete. 1 new game added.", "Games shown: 3\n", 5) ||
	    !expectRepositoriesFile(readded, "re-adding a scanned location") ||
	    !expectScanOutcomeRecords(3, freshPath, NULL, "re-adding a scanned location"))
		return FALSE;
	puts("PASS: removing a scanned location forgot its game and re-adding it saved a fresh row as a new game");
	return TRUE;
}

static BOOL exerciseScanOutcomes(struct IOStdReq *io, struct Screen *screen)
{
	static const char first[] = SCAN_OUTCOMES_FIRST "\n";
	static const char plusOverlap[] = SCAN_OUTCOMES_FIRST "\n" SCAN_OUTCOMES_OVERLAP "\n";
	static const char all[] = SCAN_OUTCOMES_ALL;
	static const char readded[] = SCAN_OUTCOMES_READDED;
	static const char emptyStatus[] = "No games yet. Choose Library > Game Locations.\n";
	struct RepositoryState state;
	struct WindowState main;
	ULONG empty, populated, emptied;
	if (!waitForScanOutcomeStatus(emptyStatus) ||
	    !expectRepositoriesFile("", "startup") ||
	    !expectScanOutcomeSnapshot(EMPTY_SNAPSHOT_BYTES, sizeof(EMPTY_SNAPSHOT_BYTES) - 1, "startup") ||
	    !waitForRepositoriesMenu(screen) || !openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, &state, "", -1, FALSE, "initial empty draft") ||
	    !expectRepositoryPrimaryState(&state, TRUE, "initial empty draft") ||
	    !checkRepositoryLayout(screen, &state) || !readScanOutcomeHeading(screen, &state, &empty) ||
	    !typeRepositoryPath(io, screen, &state, SCAN_OUTCOMES_FIRST) ||
	    !expectRepositoryState(screen, &state, first, -1, TRUE, "temporary location") ||
	    !expectRepositoryPrimaryState(&state, FALSE, "temporary location") ||
	    !checkRepositoryLayout(screen, &state) || !readScanOutcomeHeading(screen, &state, &populated) ||
	    !removeFirstScanOutcomeLocation(io, screen, &state, first) ||
	    !expectRepositoryPrimaryState(&state, TRUE, "temporary location removed") ||
	    !readScanOutcomeHeading(screen, &state, &emptied))
		return FALSE;
	if (empty == populated || empty != emptied)
	{
		puts("FAIL: the Game Locations heading did not switch and return");
		return FALSE;
	}
	puts("PASS: empty prompt and disabled action returned after removing the temporary row");
	if (!typeRepositoryPath(io, screen, &state, SCAN_OUTCOMES_FIRST) ||
	    !expectRepositoryState(screen, &state, first, -1, TRUE, "Cancel draft") ||
	    !clickRepositoryControl(io, screen, &state, RP_CANCEL) ||
	    !waitForGameEditClose(screen, repositoriesTitle) ||
	    !expectRepositoriesFile("", "Cancel with an unsaved scan location") ||
	    !expectScanOutcomeSnapshot(EMPTY_SNAPSHOT_BYTES, sizeof(EMPTY_SNAPSHOT_BYTES) - 1, "Cancel with an unsaved scan location") ||
	    !openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, &state, "", -1, FALSE, "reopen after draft Cancel"))
		return FALSE;
	puts("PASS: Cancel discarded the unsaved location without scanning");

	if (!retryFirstScanOutcome(io, screen, &state) ||
	    !waitForNativeList(screen, &main) ||
	    !click(io, screen, nativeSearchX(&main), nativeSearchY(&main)) ||
	    !typeGameEditText(io, "zznomatch") || !gameEditKey(io, KEY_RETURN, 0) ||
	    !waitForScanOutcomeStatus("No games in this view.\n") ||
	    !openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, &state, first, -1, FALSE, "repeat scan draft") ||
	    !expectRepositoryPrimaryState(&state, FALSE, "repeat scan draft") ||
	    !gameEditKey(io, KEY_RETURN, 0) || !waitForGameEditClose(screen, repositoriesTitle) ||
	    !acknowledgeScanOutcome(io, screen, "Scan complete. No new games found.",
		"No games in this view.\n", 2) ||
	    !expectRepositoriesFile(first, "repeat scan"))
		return FALSE;
	puts("PASS: retry saved one game; Left Amiga+B dismissed the zero-added requester over the no-match view");
	if (!snapshot(screen, &main) ||
	    !click(io, screen, nativeSearchX(&main), nativeSearchY(&main)))
		return FALSE;
	for (int i = 0; i < 10; i++)
	{
		if (!gameEditKey(io, 0x41, 0))
			return FALSE;
		Delay(30);
	}
	if (!gameEditKey(io, KEY_RETURN, 0) || !waitForScanOutcomeStatus("Games shown: 1\n"))
		return FALSE;

	char csv[2048];
	size_t csvSize;
	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, &state, first, -1, FALSE, "overlap scan draft") ||
	    !typeRepositoryPath(io, screen, &state, SCAN_OUTCOMES_OVERLAP) ||
	    !expectRepositoryState(screen, &state, plusOverlap, -1, TRUE, "nested location") ||
	    !typeRepositoryPath(io, screen, &state, SCAN_OUTCOMES_MORE) ||
	    !expectRepositoryState(screen, &state, all, -1, TRUE, "overlapping location") ||
	    !clickRepositoryControl(io, screen, &state, RP_SAVE) || !waitForGameEditClose(screen, repositoriesTitle) ||
	    !acknowledgeScanOutcome(io, screen, "Scan complete. 2 new games added.",
		"Games shown: 3\n", 3) ||
	    !expectRepositoriesFile(all, "overlap scan") ||
	    !readScanOutcomeSnapshot(csv, sizeof(csv), &csvSize))
		return FALSE;
	if (!expectOverlapScanRecords())
	{
		puts("FAIL: the saved snapshot did not contain exactly the expected scan fixtures");
		return FALSE;
	}
	puts("PASS: overlapping locations added two distinct games");

	if (!forgetAndReaddScanOutcomeLocation(io, screen, &state))
		return FALSE;

	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, &state, readded, -1, FALSE, "clear locations draft"))
		return FALSE;
	for (const char *rows = readded; *rows; rows = strchr(rows, '\n') + 1)
		if (!removeFirstScanOutcomeLocation(io, screen, &state, rows))
			return FALSE;
	if (!readScanOutcomeHeading(screen, &state, &emptied) || empty != emptied)
	{
		puts("FAIL: the empty prompt did not return after removing the last saved location");
		return FALSE;
	}
	if (!expectRepositoryPrimaryState(&state, FALSE, "last saved location removed") ||
	    !gameEditKey(io, 0x43, 0) || !waitForGameEditClose(screen, repositoriesTitle) ||
	    !expectRepositoriesFile("", "keypad Enter Save Locations") ||
	    !expectScanOutcomeRequesterCount(5, "Save Locations with no scan roots") ||
	    !expectScanOutcomeSnapshot(EMPTY_SNAPSHOT_BYTES, sizeof(EMPTY_SNAPSHOT_BYTES) - 1, "clearing locations") ||
	    !readScanOutcomeSnapshot(csv, sizeof(csv), &csvSize))
		return FALSE;
	puts("PASS: keypad Enter saved the empty location list and forgot the removed games");

	if (!exerciseFailedScanOutcomeSave(io, screen, csv, csvSize))
		return FALSE;
	puts("PASS: failed library save reported failure and preserved the snapshot and empty location list");

	return waitForNativeList(screen, &main) &&
	       click(io, screen, nativeSearchX(&main), nativeSearchY(&main)) &&
	       typeGameEditText(io, "zznomatch") && gameEditKey(io, KEY_RETURN, 0) &&
	       waitForScanOutcomeStatus(emptyStatus) &&
	       expectScanOutcomeRequesterCount(5, "empty no-match filter") &&
	       exitWorkflow(io, screen);
}

#endif
