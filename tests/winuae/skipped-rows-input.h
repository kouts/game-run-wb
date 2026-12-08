/* Drive the protected list through the same Intuition controls as an ordinary list. */

static BOOL protectedBytesMatch(const char *path)
{
	const char *before = !strcmp(path, SMOKE_LIST_DRAWER CSV_LIST_NAME) ? "before.csv" : "before.raw";
	char originalPath[64];
	snprintf(originalPath, sizeof(originalPath), SMOKE_LIST_SNAPSHOTS "%s", before);
	FILE *original = fopen(originalPath, "rb");
	FILE *current = fopen(path, "rb");
	BOOL equal = FALSE;
	if (original && current)
	{
		unsigned char expected[512], observed[512];
		size_t size, count;
		do
		{
			size = fread(expected, 1, sizeof(expected), original);
			count = fread(observed, 1, sizeof(observed), current);
			if (count != size || memcmp(expected, observed, size))
				break;
			/* VBCC may return a short read before setting the EOF indicator. */
			if (!size)
				equal = feof(original) && feof(current) && !ferror(original) && !ferror(current);
		} while (size);
	}
	if (original && fclose(original))
		equal = FALSE;
	if (current && fclose(current))
		equal = FALSE;
	return equal;
}

static BOOL expectDamagedLibraryStatus(const char *path, const char *status)
{
	for (int retry = 0; retry < 75; retry++)
	{
		FILE *file = fopen(path, "r");
		if (file)
		{
			char line[16];
			BOOL read = fgets(line, sizeof(line), file) != NULL;
			fclose(file);
			if (read && strchr(line, '\n'))
				return !strcmp(line, status);
		}
		Delay(4);
	}
	printf("FAIL: no status marker at %s\n", path);
	return FALSE;
}

static BOOL checkProtectedSave(const char *action, const char *path, int attempts)
{
	for (int retry = 0; retry < 75; retry++)
	{
		int count = 0;
		FILE *log = fopen("LauncherTest:saved-list-attempts.log", "r");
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
			if (smokeStagingAbsent() && protectedBytesMatch(path))
			{
				printf("PASS: %s kept the original bytes with %d protected save attempts\n", action, count);
				return TRUE;
			}
			break;
		}
		Delay(4);
	}
	printf("FAIL: %s changed the saved list, touched staging, or had an unexpected save attempt\n", action);
	return FALSE;
}

struct SavedListWarning
{
	const char *title;
	WORD left, top, width, height, borderBottom;
	WORD buttonLeft, buttonTop, buttonWidth, buttonHeight;
};

static BOOL snapshotSavedListWarning(struct Screen *screen, struct SavedListWarning *warning)
{
	static const char legacyTitle[] = APP_DISPLAY_NAME " error", freshTitle[] = APP_DISPLAY_NAME " Error";
	const char *title = NULL;
	ULONG lock = LockIBase(0);
	const struct Window *window = IntuitionBase->ActiveWindow;
	if (window && window->WScreen == screen && window->Title &&
	    (window->Flags & WFLG_WINDOWACTIVE) && window->UserPort && !window->FirstRequest)
	{
		title = !strcmp(window->Title, legacyTitle) ? legacyTitle :
			!strcmp(window->Title, freshTitle) ? freshTitle : NULL;
	}
	if (title)
	{
		*warning = (struct SavedListWarning){ title, window->LeftEdge, window->TopEdge,
			window->Width, window->Height, window->BorderBottom, 0, 0, 0, 0 };
		/* EasyRequest assigns ID zero to its sole button. Skip window decorations. */
		for (const struct Gadget *button = window->FirstGadget; button; button = button->NextGadget)
		{
			UWORD type = button->GadgetType & GTYP_GTYPEMASK;
			BOOL decoration = (button->GadgetType & GTYP_SYSGADGET) && (button->GadgetType & GTYP_SYSTYPEMASK);
			if (button->GadgetID != 0 || decoration || (button->GadgetType & GTYP_REQGADGET) ||
			    (type != GTYP_BOOLGADGET && type != GTYP_CUSTOMGADGET) || (button->Flags & GFLG_DISABLED))
				continue;
			WORD left = button->LeftEdge + (button->Flags & GFLG_RELRIGHT ? window->Width - 1 : 0);
			WORD top = button->TopEdge + (button->Flags & GFLG_RELBOTTOM ? window->Height - 1 : 0);
			WORD width = button->Width + (button->Flags & GFLG_RELWIDTH ? window->Width : 0);
			WORD height = button->Height + (button->Flags & GFLG_RELHEIGHT ? window->Height : 0);
			WORD x = window->LeftEdge + left + width / 2;
			WORD y = window->TopEdge + top + height / 2;
			if (width <= 0 || height <= 0 || left < 0 || top < 0 ||
			    left + width > window->Width || top + height > window->Height ||
			    x < 0 || y < 0 || x >= screen->Width || y >= screen->Height)
				continue;
			if (window->IDCMPFlags & (IDCMP_GADGETUP | IDCMP_GADGETDOWN))
			{
				warning->buttonLeft = left;
				warning->buttonTop = top;
				warning->buttonWidth = width;
				warning->buttonHeight = height;
			}
			break;
		}
	}
	UnlockIBase(lock);
	return title != NULL;
}

static BOOL dismissSavedListWarning(struct IOStdReq *io, struct Screen *screen)
{
	struct SavedListWarning warning;
	for (int retry = 0; retry < 250; retry++)
	{
		if (!snapshotSavedListWarning(screen, &warning))
		{
			Delay(4);
			continue;
		}

		const char *title = warning.title;
		char command[192];
		snprintf(command, sizeof(command), "LauncherTest:snapshot-frame "
			SMOKE_LIST_SNAPSHOTS "warning.ppm ACTIVE \"%s\" >" SMOKE_LIST_SNAPSHOTS "warning-frame.log", title);
		if (SystemTagList(command, NULL) != 0)
		{
			puts("FAIL: could not capture the active saved-list requester");
			return FALSE;
		}
		if (!snapshotSavedListWarning(screen, &warning) || strcmp(warning.title, title))
		{
			puts("FAIL: the saved-list requester lost input readiness after capture");
			return FALSE;
		}
		if (!warning.buttonWidth)
		{
			printf("FAIL: '%s' at %d,%d %dx%d had no input-ready button; see warning.ppm\n",
				title, warning.left, warning.top, warning.width, warning.height);
			return FALSE;
		}

		WORD buttonX = warning.left + warning.buttonLeft, buttonY = warning.top + warning.buttonTop;
		WORD x = buttonX + warning.buttonWidth / 2, y = buttonY + warning.buttonHeight / 2;
		printf("Saved-list requester '%s' at %d,%d %dx%d, button at %d,%d %dx%d, click at %d,%d (old point %d,%d)\n",
			title, warning.left, warning.top, warning.width, warning.height,
			buttonX, buttonY, warning.buttonWidth, warning.buttonHeight, x, y,
			warning.left + warning.width / 2, warning.top + warning.height - warning.borderBottom - 8);
		return click(io, screen, x, y) && waitForGameEditClose(screen, title);
	}
	puts("FAIL: the saved-list error requester did not become active");
	return FALSE;
}

static BOOL exerciseRejectedSnapshot(struct IOStdReq *io, struct Screen *screen, const char *path)
{
	struct WindowState state;
	if (!dismissSavedListWarning(io, screen) ||
	    !expectDamagedLibraryStatus(SMOKE_LIST_DRAWER "app-result.txt", "FAIL\n"))
		return FALSE;
	if (snapshot(screen, &state) || !smokeStagingAbsent())
	{
		puts("FAIL: rejecting the snapshot left a window or staging");
		return FALSE;
	}
	if (!protectedBytesMatch(path))
	{
		puts("FAIL: the rejected snapshot could not be read back byte-for-byte");
		return FALSE;
	}
	puts("PASS: startup showed the error requester, then exited and preserved the rejected snapshot");
	return TRUE;
}

static BOOL exerciseSkippedRows(struct IOStdReq *io, struct Screen *screen, const char *path, BOOL saveOnExit)
{
	struct WindowState main;
	if (!waitForNativeList(screen, &main) || !expectTitle(screen, APP_DISPLAY_NAME))
		return FALSE;
	if (!protectedBytesMatch(path))
	{
		puts("FAIL: the protected list could not be read back byte-for-byte before the scan");
		return FALSE;
	}
	if (!scanRepositories(io, screen, &main) || !dismissSavedListWarning(io, screen) ||
	    !checkProtectedSave("scan", path, 1))
		return FALSE;
	Delay(10);
	BOOL legacyStorage = strcmp(path, SMOKE_LIST_DRAWER CSV_LIST_NAME) != 0;
	const char *lastTitle = legacyStorage ? APP_DISPLAY_NAME " - scanned fixture" : APP_DISPLAY_NAME " - beta";
	if (!gameEditKey(io, 0x4d, 0) || !expectTitle(screen, APP_DISPLAY_NAME " - alpha") ||
	    !gameEditKey(io, 0x4d, 0) || !expectTitle(screen, APP_DISPLAY_NAME " - beta") ||
	    !gameEditKey(io, 0x4d, 0) || !expectTitle(screen, lastTitle))
	{
		puts("FAIL: Down did not visit the expected rows after the protected scan");
		return FALSE;
	}
	puts(legacyStorage ? "PASS: the protected scan added a selectable row in memory" :
		"PASS: the protected scan kept just the two loaded rows selectable");
	if ((legacyStorage && (!gameEditKey(io, 0x4c, 0) || !expectTitle(screen, APP_DISPLAY_NAME " - beta"))) ||
	    !gameEditKey(io, 0x4c, 0) || !expectTitle(screen, APP_DISPLAY_NAME " - alpha"))
	{
		puts("FAIL: Up did not return to alpha for Item Information");
		return FALSE;
	}
	if (!editInfoFixture(io, screen, TRUE, TRUE) || !expectTitle(screen, APP_DISPLAY_NAME " - alpha") ||
	    !gameEditKey(io, 0x4d, 0) || !expectTitle(screen, APP_DISPLAY_NAME " - beta") ||
	    !checkProtectedSave("Item Information", path, 2))
	{
		puts("FAIL: protected Item Information save changed alpha or failed to leave beta selectable");
		return FALSE;
	}
	if (!editPropertiesFixture(io, screen, TRUE) || !checkProtectedSave("Properties", path, 3))
	{
		puts("FAIL: Properties did not apply the change to beta");
		return FALSE;
	}
	if (!addGameEditFixture(io, screen, TRUE) || !expectTitle(screen, APP_DISPLAY_NAME " - added") ||
	    !checkProtectedSave("Add a Game", path, 4))
	{
		puts("FAIL: Add a Game did not select the new executable");
		return FALSE;
	}

	if (!waitForGameEditMain(screen, &main, APP_DISPLAY_NAME " - added") ||
	    !pickMenuItemAt(io, screen, "Game", 0, "Play", 0) ||
	    !expectDamagedLibraryStatus("LauncherTest:joystick-launch.txt", "PASS\n") ||
	    !checkProtectedSave("launch", path, saveOnExit ? 4 : 5) ||
	    !snapshot(screen, &main) || !pressWindowMenuKey(io, screen, &main, KEY_QUIT) ||
	    !expectDamagedLibraryStatus("LauncherTest:app-result.txt", "PASS\n"))
		return FALSE;
	return checkProtectedSave("Quit", path, 5);
}
