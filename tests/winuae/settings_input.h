/* Drive the Settings menu choices and the remembered view through Intuition, and check the saved preferences. */

enum { SETTING_LIVE_SEARCH, SETTING_REMEMBER_VIEW, SETTING_SAVE_BEFORE_LAUNCH, SETTING_COUNT };

static const char *const settingLabels[SETTING_COUNT] = {
	"Search as you type", "Remember my view", "Save play history before each launch",
};
static const char settingsPreferencesFile[] = "ENVARC:" APP_PREFERENCES_FILE;
static const char settingsPreviewState[] = "LauncherTest:preview-state.txt";

static BOOL expectPreview(const char *kind);

static int listScreenWindows(struct Screen *screen, struct Window **windows, int size)
{
	int count = 0;
	ULONG lock = LockIBase(0);
	for (struct Window *window = screen->FirstWindow; window && count < size; window = window->NextWindow)
		windows[count++] = window;
	UnlockIBase(lock);
	return count;
}

/* The chooser list opens as its own window while the button is held. */
static BOOL findPopupWindow(struct Screen *screen, struct Window *const *known, int count, struct IBox *box)
{
	BOOL found = FALSE;
	ULONG lock = LockIBase(0);
	for (struct Window *window = screen->FirstWindow; window && !found; window = window->NextWindow)
	{
		int i = 0;
		while (i < count && known[i] != window)
			i++;
		if (i == count)
		{
			*box = (struct IBox){ window->LeftEdge, window->TopEdge, window->Width, window->Height };
			found = TRUE;
		}
	}
	UnlockIBase(lock);
	return found;
}

/* The checked choices as a bit mask, or -1 when the Settings menu does not have its three checkable items. */
static int settingsMenuChecks(struct Screen *screen)
{
	int checks = -1;
	ULONG lock = LockIBase(0);
	for (const struct Window *window = screen->FirstWindow; window; window = window->NextWindow)
	{
		if (!window->Title ||
		    (strcmp(window->Title, APP_DISPLAY_NAME) &&
		     strncmp(window->Title, APP_DISPLAY_NAME " - ", sizeof(APP_DISPLAY_NAME " - ") - 1)))
			continue;
		const struct Menu *menu = window->MenuStrip;
		while (menu && strcmp(menu->MenuName, "Settings"))
			menu = menu->NextMenu;
		const struct MenuItem *item = menu ? menu->FirstItem : NULL;
		checks = 0;
		for (int i = 0; i < SETTING_COUNT; i++, item = item->NextItem)
		{
			const UWORD flags = ITEMTEXT | ITEMENABLED | CHECKIT | MENUTOGGLE;
			if (!item || !item->ItemFill || (item->Flags & (flags | COMMSEQ)) != flags ||
			    strcmp(((const struct IntuiText *)item->ItemFill)->IText, settingLabels[i]))
			{
				checks = -1;
				break;
			}
			if (item->Flags & CHECKED)
				checks |= 1 << i;
		}
		if (item)
			checks = -1;
		break;
	}
	UnlockIBase(lock);
	return checks;
}

static BOOL expectSettingsChecks(struct Screen *screen, int expected)
{
	int checks = -1;
	for (int attempt = 0; attempt < 50; attempt++)
	{
		checks = settingsMenuChecks(screen);
		if (checks == expected)
			return TRUE;
		Delay(4);
	}
	printf("FAIL: Settings menu checkmarks were %d, expected %d\n", checks, expected);
	return FALSE;
}

static BOOL readSettingsPreferences(char *contents, size_t size)
{
	FILE *file = fopen(settingsPreferencesFile, "r");
	if (!file)
		return FALSE;
	size_t count = fread(contents, 1, size - 1, file);
	BOOL complete = fgetc(file) == EOF && !ferror(file);
	fclose(file);
	contents[count] = '\0';
	if (!complete)
		printf("FAIL: %s did not fit in the test buffer\n", settingsPreferencesFile);
	return complete;
}

static BOOL expectPreferenceBytes(const char *expected)
{
	char contents[512];
	if (!readSettingsPreferences(contents, sizeof(contents)))
		return FALSE;
	if (!strcmp(expected, contents))
		return TRUE;
	printf("FAIL: saved preferences were\n%s\nexpected\n%s\n", contents, expected);
	return FALSE;
}

/* Intuition toggles CHECKED before the menu handler writes the preferences.
 * Wait for the promoted file, including the brief rename gap. */
static BOOL waitForPreferenceBytes(const char *expected)
{
	char contents[512];
	for (int attempt = 0; attempt < 50; attempt++)
	{
		if (readSettingsPreferences(contents, sizeof(contents)) && !strcmp(expected, contents))
			return TRUE;
		Delay(4);
	}
	return expectPreferenceBytes(expected);
}

static void formatSettingsPreferences(char *text, size_t size, BOOL live, BOOL beforeLaunch, BOOL remember,
	BOOL hideDetails, BOOL favourites, const int window[4])
{
	snprintf(text, size, "filter_use_enter=%d\nhide_side_panel=%d\nstart_with_favorites=%d\n"
		"save_stats_on_exit=%d\nremember_view=%d\nwindow_left=%d\nwindow_top=%d\nwindow_width=%d\n"
		"window_height=%d\n", !live, hideDetails, favourites, !beforeLaunch, remember,
		window[0], window[1], window[2], window[3]);
}

/* The position and inner size Remember my view saves. */
static BOOL readSavedWindow(struct Screen *screen, int window[4])
{
	struct WindowState main;
	if (!snapshot(screen, &main))
		return FALSE;
	window[0] = main.left;
	window[1] = main.top;
	window[2] = main.width - main.borderLeft - main.borderRight;
	window[3] = main.height - main.borderTop - main.borderBottom;
	return TRUE;
}

static BOOL expectSettingsQuery(struct IOStdReq *io, struct Screen *screen, BOOL live)
{
	struct WindowState main;
	if (!snapshot(screen, &main))
		return FALSE;
	WORD x = nativeSearchX(&main);
	WORD y = nativeSearchY(&main);
	/* Type "dun" without Return to distinguish the two filter modes. */
	UWORD keys[] = { 0x22, 0x16, 0x36 };
	if (!click(io, screen, x, y))
		return FALSE;
	Delay(4);
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
		if (!press(io, IECLASS_RAWKEY, keys[i], FALSE) || !press(io, IECLASS_RAWKEY, keys[i], TRUE))
			return FALSE;
	Delay(20);
	if (!snapshot(screen, &main) || !click(io, screen, nativeGameX(&main), nativeFirstRowY(&main)) ||
	    !expectTitle(screen, live ? APP_DISPLAY_NAME " - Dune II" : APP_DISPLAY_NAME " - Alpha Mission"))
	{
		printf("FAIL: expected %s search\n", live ? "live" : "Enter-triggered");
		return FALSE;
	}
	const UWORD clear[] = { 0x41, 0x41, 0x41, 0x44 };
	return enterSearch(io, screen, x, y, clear, sizeof(clear) / sizeof(clear[0]));
}

static BOOL viewDetailsChecked(struct Screen *screen, BOOL shown)
{
	ULONG lock = LockIBase(0);
	BOOL matches = FALSE;
	for (const struct Window *window = screen->FirstWindow; window; window = window->NextWindow)
	{
		if (!window->Title ||
		    (strcmp(window->Title, APP_DISPLAY_NAME) &&
		     strncmp(window->Title, APP_DISPLAY_NAME " - ", sizeof(APP_DISPLAY_NAME " - ") - 1)))
			continue;
		for (const struct Menu *menu = window->MenuStrip; menu; menu = menu->NextMenu)
		{
			if (strcmp(menu->MenuName, "View"))
				continue;
			const struct MenuItem *item = menu->FirstItem;
			const UWORD flags = ITEMTEXT | CHECKIT | MENUTOGGLE | (shown ? CHECKED : 0);
			matches = item && item->ItemFill && (item->Flags & (ITEMTEXT | CHECKIT | MENUTOGGLE | CHECKED)) == flags &&
				!strcmp(((const struct IntuiText *)item->ItemFill)->IText, "Show Details");
			break;
		}
		break;
	}
	UnlockIBase(lock);
	return matches;
}

static BOOL expectLiveDetails(struct Screen *screen, BOOL shown)
{
	struct WindowState main;
	struct NativeGeometry geometry = {0};
	for (int attempt = 0; attempt < 50; attempt++)
	{
		if (snapshot(screen, &main) && readNativeGeometry(&main, &geometry) &&
		    geometry.detailsShown == shown && viewDetailsChecked(screen, shown))
			return TRUE;
		Delay(4);
	}
	printf("FAIL: live Details or View checkmark did not match %d (pane %d)\n", shown, geometry.detailsShown);
	return FALSE;
}

static BOOL pickSetting(struct IOStdReq *io, struct Screen *screen, int setting)
{
	return pickMenuItemAt(io, screen, "Settings", setting, settingLabels[setting], 0);
}

/* The Settings menu heading of the active main window, or NULL. */
static const struct Menu *activeSettingsMenu(struct Screen *screen)
{
	const struct Window *window = IntuitionBase->ActiveWindow;
	const struct Menu *menu = window && window->WScreen == screen ? window->MenuStrip : NULL;
	while (menu && strcmp(menu->MenuName, "Settings"))
		menu = menu->NextMenu;
	return menu;
}

/* Opening the Settings menu and letting go over its heading picks nothing, like closing a dialog unsaved. */
static BOOL dismissSettingsMenu(struct IOStdReq *io, struct Screen *screen, const char *baseline)
{
	ULONG lock = LockIBase(0);
	const struct Menu *menu = activeSettingsMenu(screen);
	WORD x = menu ? menu->LeftEdge + menu->Width / 2 : -1;
	UnlockIBase(lock);
	if (x < 0 || !movePointer(io, screen, x, screen->BarHeight / 2) ||
	    !press(io, IECLASS_RAWMOUSE, IECODE_RBUTTON, FALSE))
		return FALSE;
	BOOL opened = FALSE;
	for (int attempt = 0; !opened && attempt < 50; attempt++)
	{
		Delay(2);
		lock = LockIBase(0);
		menu = activeSettingsMenu(screen);
		opened = menu && (menu->Flags & MIDRAWN);
		UnlockIBase(lock);
	}
	if (!press(io, IECLASS_RAWMOUSE, IECODE_RBUTTON, TRUE) || !opened)
	{
		puts("FAIL: the Settings menu did not open");
		return FALSE;
	}
	Delay(10);
	return expectSettingsChecks(screen, 0) && expectPreferenceBytes(baseline);
}

static BOOL dismissSettingsError(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState error;
	for (int attempt = 0; attempt < 50; attempt++)
	{
		if (snapshotWindow(screen, &error, APP_DISPLAY_NAME " Error"))
		{
			if (!click(io, screen, error.left + error.width / 2, error.top + error.height - error.borderBottom - 8))
				return FALSE;
			for (int wait = 0; wait < 50; wait++)
			{
				struct WindowState main;
				if (!snapshotWindow(screen, &error, APP_DISPLAY_NAME " Error") && snapshot(screen, &main) &&
				    windowAcceptsInput(&main))
					return TRUE;
				Delay(4);
			}
			puts("FAIL: the main window was unavailable after dismissing the Settings error");
			return FALSE;
		}
		Delay(4);
	}
	puts("FAIL: a failed Settings save did not report an error");
	return FALSE;
}

/* Each choice reports a failed save and keeps its checkmark, setting and preference bytes. */
static BOOL exerciseFailedSettingsSaves(struct IOStdReq *io, struct Screen *screen, const char *baseline)
{
	const char *lockPath = "ENVARC:" APP_PREFERENCES_FILE ".lock";
	BPTR drawer = CreateDir(lockPath);
	if (!drawer)
	{
		puts("FAIL: could not block the preferences lock path");
		return FALSE;
	}
	UnLock(drawer);
	BOOL failed = TRUE;
	for (int setting = 0; failed && setting < SETTING_COUNT; setting++)
		failed = pickSetting(io, screen, setting) && dismissSettingsError(io, screen) &&
			expectSettingsChecks(screen, 0) && expectPreferenceBytes(baseline);
	if (!DeleteFile(lockPath))
	{
		puts("FAIL: could not remove the disposable preferences lock drawer");
		return FALSE;
	}
	if (!failed || !expectSettingsQuery(io, screen, FALSE))
		return FALSE;
	puts("PASS: failed saves restored every Settings checkmark, the search mode and the preferences");
	return TRUE;
}

static BOOL toggleSetting(struct IOStdReq *io, struct Screen *screen, int setting, int checks, const char *expected)
{
	return pickSetting(io, screen, setting) && waitForPreferenceBytes(expected) &&
		expectSettingsChecks(screen, checks);
}

static BOOL dragWindow(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y, WORD dx, WORD dy)
{
	BOOL dragged = movePointer(io, screen, x, y) && press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, FALSE) &&
		positionPointer(io, screen, x + dx, y + dy, IEQUALIFIER_LEFTBUTTON) &&
		press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE);
	Delay(10);
	return dragged;
}

/* Hide Details, show Favourites, then shrink and move the window. None of it is saved before Quit. */
static BOOL changeLiveView(struct IOStdReq *io, struct Screen *screen, const char *saved)
{
	struct WindowState before, after;
	if (!pickFirstMenuItem(io, screen, "View", "Show Details", 0) || !expectLiveDetails(screen, FALSE) ||
	    !snapshot(screen, &before) || !chooseGroup(io, screen, &before, GROUP_ALL, GROUP_FAVOURITES) ||
	    !snapshot(screen, &before) || !click(io, screen, nativeGameX(&before), nativeFirstRowY(&before)) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - Dune II"))
		return FALSE;
	/* The size gadget sits in the bottom right corner. */
	if (!dragWindow(io, screen, before.left + before.width - 3, before.top + before.height - 3, -40, -24) ||
	    !snapshot(screen, &after) || after.width > before.width || after.height > before.height ||
	    (after.width == before.width && after.height == before.height) ||
	    !dragWindow(io, screen, after.left + after.width / 2, after.top + after.borderTop / 2, 24, 16) ||
	    !snapshot(screen, &before) || before.left <= after.left || before.top <= after.top)
	{
		puts("FAIL: could not resize and move the main window");
		return FALSE;
	}
	return expectPreferenceBytes(saved);
}

static BOOL exerciseSettings(struct IOStdReq *io, struct Screen *screen)
{
	const int none[4] = { 0 };
	char baseline[512], expected[512];
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !readSettingsPreferences(baseline, sizeof(baseline)) ||
	    !expectLiveDetails(screen, TRUE) || !expectSettingsChecks(screen, 0) ||
	    !dismissSettingsMenu(io, screen, baseline) || !expectSettingsQuery(io, screen, FALSE) ||
	    !exerciseFailedSettingsSaves(io, screen, baseline))
		return FALSE;
	formatSettingsPreferences(expected, sizeof(expected), TRUE, FALSE, FALSE, FALSE, FALSE, none);
	if (!toggleSetting(io, screen, SETTING_LIVE_SEARCH, 1 << SETTING_LIVE_SEARCH, expected) ||
	    !expectSettingsQuery(io, screen, TRUE))
		return FALSE;
	formatSettingsPreferences(expected, sizeof(expected), TRUE, TRUE, FALSE, FALSE, FALSE, none);
	if (!toggleSetting(io, screen, SETTING_SAVE_BEFORE_LAUNCH,
	    1 << SETTING_LIVE_SEARCH | 1 << SETTING_SAVE_BEFORE_LAUNCH, expected))
		return FALSE;
	formatSettingsPreferences(expected, sizeof(expected), TRUE, TRUE, TRUE, FALSE, FALSE, none);
	if (!toggleSetting(io, screen, SETTING_REMEMBER_VIEW, 7, expected))
		return FALSE;
	puts("PASS: each Settings choice saved at once with its checkmark and live search applied");
	int window[4];
	if (!changeLiveView(io, screen, expected) || !readSavedWindow(screen, window) || !exitWorkflow(io, screen))
		return FALSE;
	formatSettingsPreferences(expected, sizeof(expected), TRUE, TRUE, TRUE, TRUE, TRUE, window);
	if (!expectPreferenceBytes(expected))
		return FALSE;
	puts("PASS: Quit saved the window, hidden Details and Favourites");
	return TRUE;
}

static BOOL exerciseSettingsRestart(struct IOStdReq *io, struct Screen *screen)
{
	char saved[512], expected[512];
	struct WindowState main;
	int window[4], opened[4];
	const char *geometry = NULL;
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !readSettingsPreferences(saved, sizeof(saved)) ||
	    !(geometry = strstr(saved, "window_left=")) ||
	    sscanf(geometry, "window_left=%d\nwindow_top=%d\nwindow_width=%d\nwindow_height=%d",
	           &window[0], &window[1], &window[2], &window[3]) != 4 ||
	    !expectSettingsChecks(screen, 7) || !expectLiveDetails(screen, FALSE) || !expectPreview("hidden") ||
	    !readSavedWindow(screen, opened) || memcmp(window, opened, sizeof(window)))
	{
		puts("FAIL: restart did not restore the Settings choices, hidden Details and the saved window");
		return FALSE;
	}
	remove(settingsPreviewState);
	if (!pickFirstMenuItem(io, screen, "View", "Show Details", 0) || !expectLiveDetails(screen, TRUE) ||
	    !snapshot(screen, &main) || !click(io, screen, nativeGameX(&main), nativeFirstRowY(&main)) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - Dune II") || !expectPreview("image"))
		return FALSE;
	puts("PASS: restart restored the Settings choices, the window, hidden Details and Favourites");
	if (!readSavedWindow(screen, window) || !exitWorkflow(io, screen))
		return FALSE;
	formatSettingsPreferences(expected, sizeof(expected), TRUE, TRUE, TRUE, FALSE, TRUE, window);
	if (!expectPreferenceBytes(expected))
		return FALSE;
	puts("PASS: Quit saved the Details shown after restart");
	return TRUE;
}
