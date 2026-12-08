/* Observe the Settings gadgets in the app and drive them through Intuition from the probe. */

enum {
	PREF_DETAILS, PREF_SIZE, PREF_WIDTH, PREF_HEIGHT, PREF_FAVOURITES, PREF_FILTER,
	PREF_HISTORY, PREF_SAVE, PREF_CANCEL, PREF_COUNT
};
enum { PREF_X, PREF_Y, PREF_VALUE, PREF_DISABLED, PREF_FIELDS };
enum { PREF_SMALL, PREF_MEDIUM, PREF_LARGE, PREF_CUSTOM };

#ifdef SMOKE_SETTINGS_GEOMETRY

#include <stdio.h>

static Object *settingsButtons[SETTINGS_CANCEL + 1];

static Object *rememberSettingsButton(Object *object, ULONG id)
{
	settingsButtons[id] = object;
	return object;
}

#define newNativeButton(text, id) rememberSettingsButton(newNativeButton(text, id), id)
#define newCatalogButton(message, id) rememberSettingsButton(newCatalogButton(message, id), id)

static struct Window *observedSettingsWindow;
static Object *const *observedSettingsFields;

void writeSettingsControls(void)
{
	FILE *file = fopen("LauncherTest:settings-controls.txt", "w");
	if (!file)
		return;
	for (int i = 0; i < PREF_COUNT; i++)
	{
		Object *object = observedSettingsFields[i];
		const struct Gadget *gadget = (const struct Gadget *)object;
		int width = gadget->Width;
		ULONG value = 0;
		if (i == PREF_SIZE)
			GetAttr(CHOOSER_Selected, object, &value);
		else if (i == PREF_WIDTH || i == PREF_HEIGHT)
			GetAttr(STRINGA_LongVal, object, &value);
		else if (i < PREF_SAVE)
		{
			if (!GetAttr(CHECKBOX_Checked, object, &value))
				value = (gadget->Flags & GFLG_SELECTED) != 0;
			/* Click the checkbox glyph, even when the translated label is wide. */
			if (width > gadget->Height)
				width = gadget->Height;
		}
		fprintf(file, "%d %d %d %d\n",
			observedSettingsWindow->LeftEdge + gadget->LeftEdge + width / 2,
			observedSettingsWindow->TopEdge + gadget->TopEdge + gadget->Height / 2,
			(int)value, (gadget->Flags & GFLG_DISABLED) != 0);
	}
	fclose(file);
}

/* The controls array lives in editNativeSettings until the input loop ends. */
static void recordSettingsGeometry(struct Window *window, Object *const fields[PREF_COUNT])
{
	observedSettingsWindow = window;
	observedSettingsFields = fields;
	writeSettingsControls();
}

#else

static const char *const settingsControlNames[PREF_COUNT] = {
	"Show Details", "Preview Area", "Width", "Height", "Start in Favourites",
	"Press Return to search", "Save play history on quit", "Save", "Cancel",
};
static const char settingsWindowTitle[] = APP_DISPLAY_NAME " Settings";
static const char settingsGeometryFile[] = "LauncherTest:settings-controls.txt";
static const char settingsPreferencesFile[] = "ENVARC:" APP_PREFERENCES_FILE;
static const char settingsPreviewState[] = "LauncherTest:preview-state.txt";
static BOOL openSettingsFromMenuItem;

static BOOL expectPreview(const char *kind);
static BOOL expectPreviewGeometry(const char *kind, struct IBox *box,
	ULONG width, ULONG height, WORD areaHeight);

static BOOL readSettingsControls(int controls[PREF_COUNT][PREF_FIELDS])
{
	int read[PREF_COUNT][PREF_FIELDS];
	FILE *file = fopen(settingsGeometryFile, "r");
	if (!file)
		return FALSE;
	int count = 0;
	while (count < PREF_COUNT &&
	       fscanf(file, "%d %d %d %d", &read[count][PREF_X], &read[count][PREF_Y],
		      &read[count][PREF_VALUE], &read[count][PREF_DISABLED]) == PREF_FIELDS)
		count++;
	fclose(file);
	if (count != PREF_COUNT)
		return FALSE;
	memcpy(controls, read, sizeof(read));
	return TRUE;
}

static BOOL openSettingsProbe(struct IOStdReq *io, struct Screen *screen,
	int controls[PREF_COUNT][PREF_FIELDS])
{
	remove(settingsGeometryFile);
	struct WindowState parent;
	if (!waitForNativeList(screen, &parent))
		return FALSE;
	BOOL opened = FALSE;
	if (openSettingsFromMenuItem)
		opened = pickMenuItemAt(io, screen, APP_DISPLAY_NAME, 1, "Settings...", GL_SHORTCUT_SETTINGS[0]);
	else
		opened = pressWindowMenuKey(io, screen, &parent, 0x14);
	openSettingsFromMenuItem = FALSE;
	if (!opened)
		return FALSE;
	struct WindowState dialog;
	for (int attempt = 0; attempt < 50; attempt++)
	{
		if (snapshotWindow(screen, &dialog, settingsWindowTitle) && readSettingsControls(controls))
		{
			if (dialog.left < 0 || dialog.top < 0 || dialog.left + dialog.width > screen->Width ||
			    dialog.top + dialog.height > screen->Height)
			{
				puts("FAIL: Settings did not fit on screen");
				return FALSE;
			}
			for (int i = 0; i < PREF_COUNT; i++)
				if (controls[i][PREF_X] < dialog.left || controls[i][PREF_X] >= dialog.left + dialog.width ||
				    controls[i][PREF_Y] < dialog.top || controls[i][PREF_Y] >= dialog.top + dialog.height)
				{
					printf("FAIL: Settings control '%s' is outside its window\n", settingsControlNames[i]);
					return FALSE;
				}
			if (controls[PREF_DETAILS][PREF_Y] >= controls[PREF_SIZE][PREF_Y] ||
			    controls[PREF_SIZE][PREF_Y] >= controls[PREF_WIDTH][PREF_Y] ||
			    controls[PREF_WIDTH][PREF_Y] >= controls[PREF_FAVOURITES][PREF_Y] ||
			    controls[PREF_FAVOURITES][PREF_Y] >= controls[PREF_FILTER][PREF_Y] ||
			    controls[PREF_FILTER][PREF_Y] >= controls[PREF_HISTORY][PREF_Y] ||
			    controls[PREF_HISTORY][PREF_Y] >= controls[PREF_SAVE][PREF_Y] ||
			    controls[PREF_SAVE][PREF_X] >= controls[PREF_CANCEL][PREF_X])
			{
				puts("FAIL: Settings controls are out of layout order");
				return FALSE;
			}
			return TRUE;
		}
		Delay(4);
	}
	puts("FAIL: settings menu did not open a window with recorded controls");
	return FALSE;
}

static BOOL clickSettingsControl(struct IOStdReq *io, struct Screen *screen,
	int controls[PREF_COUNT][PREF_FIELDS], int control)
{
	return click(io, screen, controls[control][PREF_X], controls[control][PREF_Y]);
}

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

/* Releases over the requested item of the open list, then waits for the dialog to report it. */
static BOOL chooseSettingsOption(struct IOStdReq *io, struct Screen *screen,
	int controls[PREF_COUNT][PREF_FIELDS], int next)
{
	struct Window *known[32];
	struct WindowState dialog;
	struct IBox popup = { 0 };
	int count = listScreenWindows(screen, known, 32);
	int previous = controls[PREF_SIZE][PREF_VALUE];
	WORD x = controls[PREF_SIZE][PREF_X], y = controls[PREF_SIZE][PREF_Y];
	if (!snapshotWindow(screen, &dialog, settingsWindowTitle) || !movePointer(io, screen, x, y) ||
	    !press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, FALSE))
		return FALSE;
	BOOL found = FALSE;
	for (int attempt = 0; attempt < 25 && !(found = findPopupWindow(screen, known, count, &popup)); attempt++)
		Delay(2);
	WORD itemX = x, itemY = y + (next - previous) * (dialog.fontHeight + 3);
	if (found)
	{
		itemX = popup.Left + popup.Width / 2;
		itemY = popup.Top + popup.Height * (2 * next + 1) / (2 * 4);
	}
	else
		printf("NOTE: no list window opened for '%s'; using the row offset\n", settingsControlNames[PREF_SIZE]);
	if (!positionPointer(io, screen, itemX, itemY, IEQUALIFIER_LEFTBUTTON))
		return FALSE;
	Delay(5);
	if (!press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE))
		return FALSE;
	for (int attempt = 0; attempt < 50; attempt++)
	{
		if (readSettingsControls(controls) && controls[PREF_SIZE][PREF_VALUE] == next)
			return TRUE;
		Delay(4);
	}
	printf("FAIL: '%s' stayed at %d after choosing %d; list %s at %d,%d %d x %d, "
		"released at %d,%d from %d,%d (font %d)\n", settingsControlNames[PREF_SIZE],
		controls[PREF_SIZE][PREF_VALUE], next, found ? "window" : "not found",
		popup.Left, popup.Top, popup.Width, popup.Height, itemX, itemY, x, y, dialog.fontHeight);
	return FALSE;
}

static BOOL waitForSettingsClose(struct Screen *screen)
{
	struct WindowState dialog;
	for (int attempt = 0; attempt < 50; attempt++)
	{
		if (!snapshotWindow(screen, &dialog, settingsWindowTitle))
			return TRUE;
		Delay(4);
	}
	puts("FAIL: settings dialog remained open");
	return FALSE;
}

static BOOL readSettingsPreferences(char *contents, size_t size)
{
	FILE *file = fopen(settingsPreferencesFile, "r");
	if (!file)
	{
		printf("FAIL: could not read the staged %s\n", settingsPreferencesFile);
		return FALSE;
	}
	size_t count = fread(contents, 1, size - 1, file);
	BOOL complete = fgetc(file) == EOF && !ferror(file);
	fclose(file);
	contents[count] = '\0';
	if (!complete)
		printf("FAIL: %s did not fit in the test buffer\n", settingsPreferencesFile);
	return complete;
}

static BOOL expectSavedPreferences(const char *const *lines, size_t count, const char *context)
{
	char contents[512];
	if (!readSettingsPreferences(contents, sizeof(contents)))
		return FALSE;
	for (size_t i = 0; i < count; i++)
		if (!strstr(contents, lines[i]))
		{
			printf("FAIL: %s did not store %s", context, lines[i]);
			return FALSE;
		}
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
		printf("FAIL: expected %s search after closing settings\n", live ? "live" : "Enter-triggered");
		return FALSE;
	}
	const UWORD clear[] = { 0x41, 0x41, 0x41, 0x44 };
	return enterSearch(io, screen, x, y, clear, sizeof(clear) / sizeof(clear[0]));
}

static BOOL expectSettingsValue(int controls[PREF_COUNT][PREF_FIELDS], int control, int value)
{
	if (controls[control][PREF_VALUE] == value)
		return TRUE;
	printf("FAIL: Settings '%s' was %d, expected %d\n", settingsControlNames[control],
		controls[control][PREF_VALUE], value);
	return FALSE;
}

static BOOL expectSettingsSize(int controls[PREF_COUNT][PREF_FIELDS], int size, int width, int height)
{
	BOOL preset = size != PREF_CUSTOM;
	if (controls[PREF_SIZE][PREF_DISABLED] ||
	    controls[PREF_WIDTH][PREF_DISABLED] != preset || controls[PREF_HEIGHT][PREF_DISABLED] != preset)
	{
		printf("FAIL: Settings Preview size or dimensions have the wrong enabled state for option %d\n", size);
		return FALSE;
	}
	return expectSettingsValue(controls, PREF_SIZE, size) &&
		expectSettingsValue(controls, PREF_WIDTH, width) &&
		expectSettingsValue(controls, PREF_HEIGHT, height);
}

static BOOL toggleSettingsCheck(struct IOStdReq *io, struct Screen *screen,
	int controls[PREF_COUNT][PREF_FIELDS], int control)
{
	int wanted = !controls[control][PREF_VALUE];
	if (!clickSettingsControl(io, screen, controls, control))
		return FALSE;
	for (int attempt = 0; attempt < 50; attempt++)
	{
		if (readSettingsControls(controls) && controls[control][PREF_VALUE] == wanted)
			return TRUE;
		Delay(2);
	}
	return expectSettingsValue(controls, control, wanted);
}

static BOOL expectPreferenceBytes(const char *baseline)
{
	char contents[512];
	if (!readSettingsPreferences(contents, sizeof(contents)))
		return FALSE;
	if (!strcmp(baseline, contents))
		return TRUE;
	puts("FAIL: Settings changed the saved preferences unexpectedly");
	return FALSE;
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

enum SettingsDismiss { DISMISS_CANCEL, DISMISS_CLOSE, DISMISS_ESCAPE };

static BOOL exerciseDismissedSettings(struct IOStdReq *io, struct Screen *screen,
	int controls[PREF_COUNT][PREF_FIELDS], const char *baseline, enum SettingsDismiss dismiss)
{
	if (!openSettingsProbe(io, screen, controls) || !expectSettingsValue(controls, PREF_DETAILS, TRUE) ||
	    !toggleSettingsCheck(io, screen, controls, PREF_DETAILS) ||
	    !toggleSettingsCheck(io, screen, controls, PREF_FILTER) || !expectLiveDetails(screen, TRUE))
		return FALSE;
	if (dismiss == DISMISS_CANCEL)
	{
		if (!clickSettingsControl(io, screen, controls, PREF_CANCEL))
			return FALSE;
	}
	else if (dismiss == DISMISS_CLOSE)
	{
		struct WindowState dialog;
		if (!snapshotWindow(screen, &dialog, settingsWindowTitle) ||
		    !click(io, screen, dialog.left + 8, dialog.top + dialog.borderTop / 2))
			return FALSE;
	}
	else if (!press(io, IECLASS_RAWKEY, 0x45, FALSE) || !press(io, IECLASS_RAWKEY, 0x45, TRUE))
		return FALSE;
	return waitForSettingsClose(screen) && expectLiveDetails(screen, TRUE) && expectPreferenceBytes(baseline);
}

static BOOL dismissSettingsSaveError(struct IOStdReq *io, struct Screen *screen, const struct WindowState *dialog)
{
	struct WindowState front;
	for (int attempt = 0; attempt < 50; attempt++)
	{
		if (snapshotWindow(screen, &front, settingsWindowTitle) &&
		    (front.width != dialog->width || front.height != dialog->height))
		{
			if (!click(io, screen, front.left + front.width / 2, front.top + front.height - 12))
				return FALSE;
			for (int wait = 0; wait < 50; wait++)
			{
				if (snapshotWindow(screen, &front, settingsWindowTitle) &&
				    front.width == dialog->width && front.height == dialog->height &&
				    windowAcceptsInput(&front))
					return TRUE;
				Delay(4);
			}
			puts("FAIL: Settings was unavailable after dismissing the Save error");
			return FALSE;
		}
		Delay(4);
	}
	puts("FAIL: Save failure did not open an error requester");
	return FALSE;
}

static BOOL exerciseFailedSettingsSave(struct IOStdReq *io, struct Screen *screen,
	int controls[PREF_COUNT][PREF_FIELDS], BOOL shown, const char *baseline)
{
	const char *lockPath = "ENVARC:" APP_PREFERENCES_FILE ".lock";
	struct WindowState dialog;
	if (!openSettingsProbe(io, screen, controls) ||
	    !expectSettingsValue(controls, PREF_DETAILS, shown) ||
	    !toggleSettingsCheck(io, screen, controls, PREF_DETAILS) ||
	    !toggleSettingsCheck(io, screen, controls, PREF_FILTER) ||
	    !snapshotWindow(screen, &dialog, settingsWindowTitle))
		return FALSE;
	BPTR drawer = CreateDir(lockPath);
	if (!drawer)
	{
		puts("FAIL: could not block the preferences lock path");
		return FALSE;
	}
	UnLock(drawer);
	BOOL failed = clickSettingsControl(io, screen, controls, PREF_SAVE) &&
		dismissSettingsSaveError(io, screen, &dialog) && readSettingsControls(controls) &&
		expectSettingsValue(controls, PREF_DETAILS, !shown) &&
		expectSettingsValue(controls, PREF_FILTER, FALSE) &&
		expectLiveDetails(screen, shown) && expectPreferenceBytes(baseline);
	if (!DeleteFile(lockPath))
	{
		puts("FAIL: could not remove the disposable preferences lock drawer");
		return FALSE;
	}
	if (!failed || !clickSettingsControl(io, screen, controls, PREF_CANCEL) ||
	    !waitForSettingsClose(screen) || !expectLiveDetails(screen, shown) ||
	    !expectSettingsQuery(io, screen, FALSE))
		return FALSE;
	printf("PASS: failed Save preserved the open draft, preferences and live Details %s\n", shown ? "shown" : "hidden");
	return TRUE;
}

static BOOL writeSettingsDimension(struct IOStdReq *io, struct Screen *screen,
	int controls[PREF_COUNT][PREF_FIELDS], int control, const char *digits)
{
	/* Delete the contents from either side of the cursor before entering the new value. */
	if (!clickSettingsControl(io, screen, controls, control))
		return FALSE;
	for (int i = 0; i < 10; i++)
		if (!press(io, IECLASS_RAWKEY, 0x41, FALSE) || !press(io, IECLASS_RAWKEY, 0x41, TRUE) ||
		    !press(io, IECLASS_RAWKEY, 0x46, FALSE) || !press(io, IECLASS_RAWKEY, 0x46, TRUE))
			return FALSE;
	for (; *digits; digits++)
	{
		UWORD key = *digits == '0' ? 0x0a : *digits - '0';
		if (!press(io, IECLASS_RAWKEY, key, FALSE) || !press(io, IECLASS_RAWKEY, key, TRUE))
			return FALSE;
	}
	return press(io, IECLASS_RAWKEY, KEY_RETURN, FALSE) && press(io, IECLASS_RAWKEY, KEY_RETURN, TRUE);
}

static const char *const customSettings[] = {
	"hide_side_panel=1\n", "screenshot_width=24\n", "screenshot_height=30\n",
	"filter_use_enter=0\n", "start_with_favorites=1\n", "save_stats_on_exit=0\n",
};

static BOOL openCustomPreview(struct IOStdReq *io, struct Screen *screen, const char *title)
{
	struct WindowState main;
	remove(settingsPreviewState);
	if (!pickFirstMenuItem(io, screen, "View", "Show Details", 0) || !expectLiveDetails(screen, TRUE) ||
	    !snapshot(screen, &main) || !click(io, screen, nativeGameX(&main), nativeFirstRowY(&main)))
		return FALSE;
	/* The 4:5 image is larger than the requested 24 x 30 canvas on both axes. */
	return expectTitle(screen, title) && expectPreviewGeometry("image", NULL, 24, 30, 30);
}

static BOOL exerciseSettingsDrafts(struct IOStdReq *io, struct Screen *screen,
	int controls[PREF_COUNT][PREF_FIELDS])
{
	char baseline[512];
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !readSettingsPreferences(baseline, sizeof(baseline)) ||
	    !expectLiveDetails(screen, TRUE) || !openSettingsProbe(io, screen, controls) ||
	    !expectSettingsSize(controls, PREF_SMALL, 120, 96) ||
	    !expectSettingsValue(controls, PREF_FAVOURITES, FALSE) ||
	    !expectSettingsValue(controls, PREF_FILTER, TRUE) ||
	    !expectSettingsValue(controls, PREF_HISTORY, TRUE) ||
	    !clickSettingsControl(io, screen, controls, PREF_CANCEL) || !waitForSettingsClose(screen))
		return FALSE;
	if (!exerciseDismissedSettings(io, screen, controls, baseline, DISMISS_CANCEL) ||
	    !exerciseDismissedSettings(io, screen, controls, baseline, DISMISS_CLOSE) ||
	    !exerciseDismissedSettings(io, screen, controls, baseline, DISMISS_ESCAPE) ||
	    !expectSettingsQuery(io, screen, FALSE))
		return FALSE;
	puts("PASS: Cancel, Close and Escape discarded Settings edits");
	if (!exerciseFailedSettingsSave(io, screen, controls, TRUE, baseline) ||
	    !pickFirstMenuItem(io, screen, "View", "Show Details", 0) ||
	    !expectLiveDetails(screen, FALSE) || !expectPreview("hidden") ||
	    !expectPreferenceBytes(baseline) ||
	    !exerciseFailedSettingsSave(io, screen, controls, FALSE, baseline))
		return FALSE;
	return TRUE;
}

static BOOL exerciseSettingsPresets(struct IOStdReq *io, struct Screen *screen,
	int controls[PREF_COUNT][PREF_FIELDS])
{
	/* The saved default was shown, but reopening after the View toggle must seed hidden. */
	static const char *const large[] = {
		"hide_side_panel=0\n", "screenshot_width=200\n", "screenshot_height=160\n",
	};
	if (!openSettingsProbe(io, screen, controls) ||
	    !expectSettingsValue(controls, PREF_DETAILS, FALSE) ||
	    !chooseSettingsOption(io, screen, controls, PREF_LARGE) ||
	    !expectSettingsSize(controls, PREF_LARGE, 200, 160) ||
	    !chooseSettingsOption(io, screen, controls, PREF_MEDIUM) ||
	    !expectSettingsSize(controls, PREF_MEDIUM, 160, 128) ||
	    !chooseSettingsOption(io, screen, controls, PREF_SMALL) ||
	    !expectSettingsSize(controls, PREF_SMALL, 120, 96) ||
	    !chooseSettingsOption(io, screen, controls, PREF_LARGE) ||
	    !toggleSettingsCheck(io, screen, controls, PREF_DETAILS) ||
	    !expectLiveDetails(screen, FALSE) ||
	    !clickSettingsControl(io, screen, controls, PREF_SAVE) || !waitForSettingsClose(screen) ||
	    !expectLiveDetails(screen, TRUE) || !expectSavedPreferences(large, 3, "Saving shown Details and Large"))
		return FALSE;
	puts("PASS: View seeded Settings from live visibility and Save showed Details and checked its menu item");
	static const char *const hidden[] = { "hide_side_panel=1\n" };
	if (!openSettingsProbe(io, screen, controls) ||
	    !expectSettingsValue(controls, PREF_DETAILS, TRUE) ||
	    !expectSettingsSize(controls, PREF_LARGE, 200, 160) ||
	    !toggleSettingsCheck(io, screen, controls, PREF_DETAILS) ||
	    !expectLiveDetails(screen, TRUE) ||
	    !clickSettingsControl(io, screen, controls, PREF_SAVE) || !waitForSettingsClose(screen) ||
	    !expectLiveDetails(screen, FALSE) || !expectPreview("hidden") ||
	    !expectSavedPreferences(hidden, 1, "Saving hidden Details"))
		return FALSE;
	puts("PASS: Save hid Details immediately and cleared the View checkmark");
	return TRUE;
}

static BOOL exerciseSettingsCustom(struct IOStdReq *io, struct Screen *screen,
	int controls[PREF_COUNT][PREF_FIELDS])
{
	if (!openSettingsProbe(io, screen, controls) ||
	    !expectSettingsValue(controls, PREF_DETAILS, FALSE) ||
	    !expectSettingsSize(controls, PREF_LARGE, 200, 160) ||
	    !chooseSettingsOption(io, screen, controls, PREF_CUSTOM) ||
	    !expectSettingsSize(controls, PREF_CUSTOM, 200, 160) ||
	    !writeSettingsDimension(io, screen, controls, PREF_WIDTH, "24") ||
	    !writeSettingsDimension(io, screen, controls, PREF_HEIGHT, "30") ||
	    !toggleSettingsCheck(io, screen, controls, PREF_FAVOURITES) ||
	    !toggleSettingsCheck(io, screen, controls, PREF_FILTER) ||
	    !toggleSettingsCheck(io, screen, controls, PREF_HISTORY) ||
	    !expectLiveDetails(screen, FALSE) ||
	    !clickSettingsControl(io, screen, controls, PREF_SAVE) || !waitForSettingsClose(screen) ||
	    !expectLiveDetails(screen, FALSE) || !expectPreview("hidden") ||
	    !expectSavedPreferences(customSettings, sizeof(customSettings) / sizeof(customSettings[0]), "Saving Custom and hidden Details") ||
	    !expectSettingsQuery(io, screen, TRUE) ||
	    !openCustomPreview(io, screen, APP_DISPLAY_NAME " - Alpha Mission") ||
	    !openSettingsProbe(io, screen, controls) || !expectSettingsValue(controls, PREF_DETAILS, TRUE) ||
	    !expectSettingsSize(controls, PREF_CUSTOM, 24, 30) ||
	    !clickSettingsControl(io, screen, controls, PREF_CANCEL) || !waitForSettingsClose(screen) ||
	    !expectSavedPreferences(customSettings, sizeof(customSettings) / sizeof(customSettings[0]), "After session-only View toggle"))
		return FALSE;
	puts("PASS: Save persisted Custom while Details was hidden; View reopened the pane with the 24 x 30 image");
	return TRUE;
}

static BOOL exerciseSettings(struct IOStdReq *io, struct Screen *screen)
{
	int controls[PREF_COUNT][PREF_FIELDS];
	openSettingsFromMenuItem = TRUE;
	return exerciseSettingsDrafts(io, screen, controls) &&
		exerciseSettingsPresets(io, screen, controls) &&
		exerciseSettingsCustom(io, screen, controls) && exitWorkflow(io, screen);
}

static BOOL exerciseSettingsRestart(struct IOStdReq *io, struct Screen *screen)
{
	int controls[PREF_COUNT][PREF_FIELDS];
	openSettingsFromMenuItem = TRUE;
	if (!expectTitle(screen, APP_DISPLAY_NAME) ||
	    !expectLiveDetails(screen, FALSE) || !expectPreview("hidden") ||
	    !openSettingsProbe(io, screen, controls) ||
	    !expectSettingsValue(controls, PREF_DETAILS, FALSE) ||
	    !expectSettingsSize(controls, PREF_CUSTOM, 24, 30) ||
	    !expectSettingsValue(controls, PREF_FAVOURITES, TRUE) ||
	    !expectSettingsValue(controls, PREF_FILTER, FALSE) ||
	    !expectSettingsValue(controls, PREF_HISTORY, FALSE) ||
	    !clickSettingsControl(io, screen, controls, PREF_CANCEL) || !waitForSettingsClose(screen) ||
	    !openCustomPreview(io, screen, APP_DISPLAY_NAME " - Dune II"))
		return FALSE;
	puts("PASS: restart restored hidden Details, all Library choices and the Custom preview");
	return exitWorkflow(io, screen);
}

#endif
