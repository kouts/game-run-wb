/* Test-only geometry observer and guest input for the native preferences dialog. */

#ifdef SMOKE_SETTINGS_GEOMETRY

#include <stdio.h>

/* Included after enum SETTINGS_SAVE/USE/CANCEL in the disposable build. */
static struct Gadget *settingsButtons[SETTINGS_CANCEL + 1];

static Object *rememberSettingsButton(Object *object, ULONG id)
{
	settingsButtons[id] = (struct Gadget *)object;
	return object;
}

#undef Button
#define Button(text,id) rememberSettingsButton( \
	ButtonObject, GA_Text, text, GA_ID, id, GA_RelVerify, TRUE, End, id)
#define newNativeButton(text, id) rememberSettingsButton(newNativeButton(text, id), id)

/* Chooser index, checkbox state, or the selected flag of any other gadget. */
static int settingsControlState(Object *object)
{
	ULONG value = 0;
	if (GetAttr(CHOOSER_Selected, object, &value))
		return (int)value;
	if (GetAttr(CHECKBOX_Checked, object, &value))
		return value != 0;
	return (((struct Gadget *)object)->Flags & GFLG_SELECTED) != 0;
}

#ifdef SMOKE_PREVIEW_PRESET_CONTROL
static void recordPreviewPresetControl(const struct Window *window, Object *checkbox, Object *chooser)
{
	const struct Gadget *check = (const struct Gadget *)checkbox;
	const struct Gadget *preset = (const struct Gadget *)chooser;
	FILE *file = fopen("LauncherTest:preview-preset-control.txt", "w");
	if (file)
	{
		/* The default right-hand label can leave the centre outside the checkbox glyph. */
		fprintf(file, "%d %d %d %d\n",
			window->LeftEdge + check->LeftEdge + (check->Width < check->Height ? check->Width : check->Height) / 2,
			window->TopEdge + check->TopEdge + check->Height / 2,
			settingsControlState(checkbox), (preset->Flags & GFLG_DISABLED) != 0);
		fclose(file);
	}
}
#endif

static struct Window *observedSettingsWindow;
static Object *const *observedSettingsFields;
static size_t observedSettingsCount;

static void writeSettingsControls(void)
{
	FILE *file = fopen("LauncherTest:settings-controls.txt", "w");
	if (!file)
		return;
	for (size_t i = 0; i < observedSettingsCount; i++)
	{
		struct Gadget *gadget = (struct Gadget *)observedSettingsFields[i];
		if (!gadget)
		{
			fputs("0 0 -1\n", file); /* A retired control keeps its fixture slot. */
			continue;
		}
		fprintf(file, "%d %d %d\n", observedSettingsWindow->LeftEdge + gadget->LeftEdge + gadget->Width / 2,
			observedSettingsWindow->TopEdge + gadget->TopEdge + gadget->Height / 2,
			settingsControlState(observedSettingsFields[i]));
	}
	fclose(file);
}

/* The controls array lives in editNativeSettings until the dialog's input loop ends. */
static void recordSettingsGeometry(struct Window *window, Object *const *fields, size_t count)
{
	observedSettingsWindow = window;
	observedSettingsFields = fields;
	observedSettingsCount = count;
	writeSettingsControls();
}

/* Rewrite the states after each gadget event so the driver can confirm a choice before Use. */
static ULONG observeSettingsInput(Object *object, WORD *code)
{
	ULONG event = DoMethod(object, WM_HANDLEINPUT, code);
	if ((event & WMHI_CLASSMASK) == WMHI_GADGETUP && observedSettingsFields)
		writeSettingsControls();
	return event;
}

#undef RA_HandleInput
#define RA_HandleInput(win,code) observeSettingsInput(win, code)

#else

/* Matches the controls[] order that smoke.py attaches to the dialog. */
enum {
	PREF_FILTER, PREF_SAVE, PREF_USE, PREF_CANCEL, PREF_TITLE_SOURCE, PREF_SMART,
	PREF_METADATA, PREF_SCREENSHOTS, PREF_SCREENSHOT_SIZE, PREF_DETAILS, PREF_COUNT
};
enum { PREF_X, PREF_Y, PREF_STATE, PREF_FIELDS };
static const char *const settingsControlNames[PREF_COUNT] = {
	"Wait for Enter to search", "Save", "Use", "Cancel", "Get game titles from",
	"Add spaces to titles from drawer names", "Prefer titles from game metadata",
	"Show game screenshots", "Preview size", "Show game details at startup",
};
static const char settingsWindowTitle[] = APP_DISPLAY_NAME " Settings";
static const char settingsGeometryFile[] = "LauncherTest:settings-controls.txt";
static const char settingsPreferencesFile[] = "ENVARC:" APP_PREFERENCES_FILE;
static const char settingsGameTitle[] = APP_DISPLAY_NAME " - Slave Header Title";

struct SettingsState
{
	int control, value;
};

static BOOL readSettingsControls(int controls[PREF_COUNT][PREF_FIELDS])
{
	int read[PREF_COUNT][PREF_FIELDS];
	FILE *file = fopen(settingsGeometryFile, "r");
	if (!file)
		return FALSE;
	int count = 0;
	while (count < PREF_COUNT &&
	       fscanf(file, "%d %d %d", &read[count][PREF_X], &read[count][PREF_Y], &read[count][PREF_STATE]) == 3)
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
	if (!waitForNativeList(screen, &parent) ||
	    !pressWindowMenuKey(io, screen, &parent, 0x14))
		return FALSE;
	struct WindowState dialog;
	for (int attempt = 0; attempt < 50; attempt++)
	{
		if (snapshotWindow(screen, &dialog, settingsWindowTitle) && readSettingsControls(controls))
		{
			for (int i = 0; i < PREF_COUNT; i++)
				if (!((i == PREF_METADATA || i == PREF_SCREENSHOTS) && controls[i][PREF_STATE] == -1) &&
				    (controls[i][PREF_X] < dialog.left || controls[i][PREF_X] >= dialog.left + dialog.width ||
				     controls[i][PREF_Y] < dialog.top || controls[i][PREF_Y] >= dialog.top + dialog.height))
				{
					printf("FAIL: settings control '%s' is outside its window\n", settingsControlNames[i]);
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
	int controls[PREF_COUNT][PREF_FIELDS], int control, int next, int options)
{
	struct Window *known[32];
	struct WindowState dialog;
	struct IBox popup = { 0 };
	int count = listScreenWindows(screen, known, 32);
	int previous = controls[control][PREF_STATE];
	WORD x = controls[control][PREF_X], y = controls[control][PREF_Y];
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
		itemY = popup.Top + popup.Height * (2 * next + 1) / (2 * options);
	}
	else
		printf("NOTE: no list window opened for '%s'; using the row offset\n", settingsControlNames[control]);
	if (!positionPointer(io, screen, itemX, itemY, IEQUALIFIER_LEFTBUTTON))
		return FALSE;
	Delay(5);
	if (!press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE))
		return FALSE;
	for (int attempt = 0; attempt < 50; attempt++)
	{
		if (readSettingsControls(controls) && controls[control][PREF_STATE] == next)
			return TRUE;
		Delay(4);
	}
	printf("FAIL: '%s' stayed at %d after choosing %d of %d; list %s at %d,%d %d x %d, "
		"released at %d,%d from %d,%d (font %d)\n", settingsControlNames[control],
		controls[control][PREF_STATE], next, options, found ? "window" : "not found",
		popup.Left, popup.Top, popup.Width, popup.Height, itemX, itemY, x, y, dialog.fontHeight);
	return FALSE;
}

/* Checked means the content is shown or the option is on, as the label says. */
static BOOL expectSettingsStates(int controls[PREF_COUNT][PREF_FIELDS],
	const struct SettingsState *expected, size_t count, const char *context)
{
	for (size_t i = 0; i < count; i++)
		if (controls[expected[i].control][PREF_STATE] != -1 &&
		    controls[expected[i].control][PREF_STATE] != expected[i].value)
		{
			printf("FAIL: %s showed '%s' as %d, expected %d\n", context,
				settingsControlNames[expected[i].control],
				controls[expected[i].control][PREF_STATE], expected[i].value);
			return FALSE;
		}
	return TRUE;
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

static BOOL clickCloseBehindSettings(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState main, settings;
	if (!snapshot(screen, &main) || !snapshotWindow(screen, &settings, settingsWindowTitle))
		return FALSE;
	WORD x = main.left + 8;
	WORD y = main.top + main.borderTop / 2;
	if (x >= settings.left && x < settings.left + settings.width &&
	    y >= settings.top && y < settings.top + settings.height)
	{
		puts("FAIL: settings dialog covers the main Close gadget");
		return FALSE;
	}
	if (!click(io, screen, x, y))
		return FALSE;
	Delay(10);
	if (!snapshotWindow(screen, &settings, settingsWindowTitle))
	{
		puts("FAIL: main Close dismissed the settings dialog");
		return FALSE;
	}
	return TRUE;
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

static BOOL exerciseFailedSettingsSave(struct IOStdReq *io, struct Screen *screen,
	const char *baseline)
{
	const char *pending = "ENVARC:" APP_PREFERENCES_FILE ".pending";
	BPTR drawer = CreateDir(pending);
	if (!drawer)
	{
		puts("FAIL: could not block the preferences staging path");
		return FALSE;
	}
	UnLock(drawer);

	int controls[PREF_COUNT][PREF_FIELDS];
	struct WindowState dialog, front;
	if (!openSettingsProbe(io, screen, controls) ||
	    !snapshotWindow(screen, &dialog, settingsWindowTitle) ||
	    !clickSettingsControl(io, screen, controls, PREF_FILTER) ||
	    !clickSettingsControl(io, screen, controls, PREF_SAVE))
		return FALSE;
	for (int attempt = 0; ; attempt++)
	{
		if (snapshotWindow(screen, &front, settingsWindowTitle) &&
		    (front.width != dialog.width || front.height != dialog.height))
			break;
		if (attempt == 49)
		{
			puts("FAIL: Save failure did not open an error requester");
			return FALSE;
		}
		Delay(4);
	}
	if (!click(io, screen, front.left + front.width / 2, front.top + front.height - 12))
		return FALSE;
	for (int attempt = 0; ; attempt++)
	{
		if (snapshotWindow(screen, &front, settingsWindowTitle) &&
		    front.width == dialog.width && front.height == dialog.height)
			break;
		if (attempt == 49)
		{
			puts("FAIL: Settings was unavailable after dismissing the Save error");
			return FALSE;
		}
		Delay(4);
	}
	if (!clickSettingsControl(io, screen, controls, PREF_CANCEL) ||
	    !waitForSettingsClose(screen) || !expectSettingsQuery(io, screen, FALSE))
		return FALSE;
	char contents[512];
	if (!readSettingsPreferences(contents, sizeof(contents)) || strcmp(baseline, contents))
	{
		puts("FAIL: failed Save changed the preferences file");
		return FALSE;
	}
	if (!DeleteFile(pending))
	{
		puts("FAIL: could not remove the disposable preferences staging drawer");
		return FALSE;
	}
	puts("PASS: failed Save kept the dialog open and preserved the session and preferences");
	return TRUE;
}

static BOOL exerciseSettings(struct IOStdReq *io, struct Screen *screen)
{
	char baseline[512], contents[512];
	int controls[PREF_COUNT][PREF_FIELDS];
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !readSettingsPreferences(baseline, sizeof(baseline)) ||
	    !strstr(baseline, "filter_use_enter=1\n"))
	{
		puts("FAIL: settings test requires filter_use_enter=1 in the preferences file");
		return FALSE;
	}
	/* Only filter_use_enter is staged, so the remaining controls show the defaults. */
	static const struct SettingsState defaults[] = {
		{ PREF_FILTER, 1 }, { PREF_TITLE_SOURCE, 1 }, { PREF_SMART, 1 }, { PREF_METADATA, 1 },
		{ PREF_SCREENSHOTS, 0 }, { PREF_SCREENSHOT_SIZE, 0 }, { PREF_DETAILS, 1 },
	};
	if (!openSettingsProbe(io, screen, controls) ||
	    !expectSettingsStates(controls, defaults, sizeof(defaults) / sizeof(defaults[0]),
		"Settings with default preferences"))
		return FALSE;
	puts("PASS: positive settings controls showed the stored and default values");
	if (!clickSettingsControl(io, screen, controls, PREF_FILTER) ||
	    !clickCloseBehindSettings(io, screen) ||
	    !clickSettingsControl(io, screen, controls, PREF_CANCEL) ||
	    !waitForSettingsClose(screen))
		return FALSE;
	Delay(20);
	if (!expectTitle(screen, APP_DISPLAY_NAME))
	{
		puts("FAIL: main Close was queued while settings was open");
		return FALSE;
	}
	puts("PASS: settings blocked the main Close gadget");
	if (!expectSettingsQuery(io, screen, FALSE) ||
	    !readSettingsPreferences(contents, sizeof(contents)) || strcmp(baseline, contents))
	{
		puts("FAIL: Cancel did not preserve the original search behavior and prefs");
		return FALSE;
	}
	puts("PASS: Cancel preserved search behavior and preferences");
	if (!exerciseFailedSettingsSave(io, screen, baseline))
		return FALSE;
	if (!openSettingsProbe(io, screen, controls) ||
	    !clickSettingsControl(io, screen, controls, PREF_FILTER) ||
	    !clickSettingsControl(io, screen, controls, PREF_USE) ||
	    !waitForSettingsClose(screen) || !expectSettingsQuery(io, screen, TRUE) ||
	    !readSettingsPreferences(contents, sizeof(contents)) || strcmp(baseline, contents))
	{
		puts("FAIL: Use did not apply live search only in memory");
		return FALSE;
	}
	puts("PASS: Use applied live search for this session");
	static const struct SettingsState used[] = { { PREF_FILTER, 0 } };
	if (!openSettingsProbe(io, screen, controls) ||
	    !expectSettingsStates(controls, used, 1, "Settings after Use"))
		return FALSE;
	BOOL previewsInDetails = controls[PREF_SCREENSHOTS][PREF_STATE] == -1;
	if ((previewsInDetails &&
	     !chooseSettingsOption(io, screen, controls, PREF_SCREENSHOT_SIZE, 1, 3)) ||
	    !clickSettingsControl(io, screen, controls, PREF_SAVE) ||
	    !waitForSettingsClose(screen) || !readSettingsPreferences(contents, sizeof(contents)) ||
	    !strstr(contents, "filter_use_enter=0\n"))
	{
		puts("FAIL: Save did not persist live search in the preferences file");
		return FALSE;
	}
	puts("PASS: Save persisted live search in the preferences file");
	if (previewsInDetails)
	{
		static const char *const large[] = { "screenshot_width=320\n", "screenshot_height=256\n" };
		if (!expectSavedPreferences(large, 2, "Saving the Large preset"))
			return FALSE;
		puts("PASS: Settings saved the Large preview dimensions");
	}
	if (!pressMenuKey(io, 0x10))
		return FALSE;
	struct WindowState main;
	for (int attempt = 0; attempt < 25; attempt++)
	{
		if (!snapshot(screen, &main))
			return TRUE;
		Delay(4);
	}
	puts("FAIL: launcher did not close after saving preferences");
	return FALSE;
}

static BOOL expectScanTitle(struct IOStdReq *io, struct Screen *screen, const char *expected)
{
	char record[100], title[100];
	snprintf(record, sizeof(record), "\"%s\";", expected);
	snprintf(title, sizeof(title), APP_DISPLAY_NAME " - %s", expected);
	struct WindowState parent;
	if (!waitForNativeList(screen, &parent) || !scanRepositories(io, screen, &parent) ||
	    !waitForSavedList(record))
	{
		printf("FAIL: scan did not save the expected title '%s'\n", expected);
		return FALSE;
	}
	Delay(20);
	struct WindowState state;
	if (!snapshot(screen, &state))
		return FALSE;
	return click(io, screen, nativeGameX(&state), nativeFirstRowY(&state)) &&
		expectTitle(screen, title);
}

static BOOL exerciseTitleSettings(struct IOStdReq *io, struct Screen *screen)
{
	int controls[PREF_COUNT][PREF_FIELDS];
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !expectScanTitle(io, screen, "Metadata Title") ||
	    !openSettingsProbe(io, screen, controls))
		return FALSE;
	BOOL automaticMetadata = controls[PREF_METADATA][PREF_STATE] == -1;
	if (automaticMetadata && !DeleteFile("LauncherTest:TitleFixture/FastLane/" APP_METADATA_FILE))
		return FALSE;
	const int changed[] = { PREF_METADATA, PREF_SMART, PREF_TITLE_SOURCE };
	const char *titles[] = { "Fast Lane", "FastLane", "Slave Header Title" };
	int first = automaticMetadata ? 1 : 0;
	for (int i = first; i < 3; i++)
	{
		if (i != first && !openSettingsProbe(io, screen, controls))
			return FALSE;
		if (changed[i] == PREF_TITLE_SOURCE)
		{
			if (!chooseSettingsOption(io, screen, controls, PREF_TITLE_SOURCE, 0, 2))
				return FALSE;
		}
		else if (!clickSettingsControl(io, screen, controls, changed[i]))
			return FALSE;
		if (!clickSettingsControl(io, screen, controls, PREF_USE) || !waitForSettingsClose(screen) ||
		    !expectScanTitle(io, screen, titles[i]))
			return FALSE;
	}
	puts("PASS: metadata and configured fallback titles updated the same scanned game");
	return TRUE;
}

static BOOL expectPreview(const char *kind);
static BOOL recordPreviewPixels(struct Screen *screen, const char *label, const char *kind, ULONG *hash);

/* The 160 x 320 fixture keeps its 1:2 aspect, fits the preview area, and stays within maxHeight. */
static BOOL expectFittedPreview(struct Screen *screen, const char *kind, ULONG maxHeight, ULONG *height)
{
	char source[16] = "";
	int drawn = 0, left = 0, top = 0, boxWidth = 0, boxHeight = 0;
	ULONG pictureWidth = 0, pictureHeight = 0;
	struct WindowState main = { 0 };
	for (int attempt = 0; attempt < 50; attempt++)
	{
		FILE *file = fopen("LauncherTest:preview-state.txt", "r");
		if (file)
		{
			int fields = fscanf(file, "%15s %d\nbox %d %d %d %d, picture %lu x %lu",
				source, &drawn, &left, &top, &boxWidth, &boxHeight, &pictureWidth, &pictureHeight);
			fclose(file);
			LONG aspect = (LONG)(2 * pictureWidth) - (LONG)pictureHeight;
			if (fields == 8 && drawn && !strcmp(source, kind) && snapshot(screen, &main) &&
			    pictureHeight > 0 && pictureHeight <= maxHeight && aspect >= -2 && aspect <= 2 &&
			    (int)pictureWidth <= boxWidth && (int)pictureHeight <= boxHeight &&
			    left >= main.left && left + boxWidth <= main.left + main.width &&
			    top >= main.top + main.borderTop && top + boxHeight <= main.top + main.height - main.borderBottom)
			{
				*height = pictureHeight;
				return TRUE;
			}
		}
		Delay(4);
	}
	printf("FAIL: expected a fitted %s preview up to %lu pixels high\n", kind, maxHeight);
	printf("Observed %s, image %lu x %lu, area %d,%d %d x %d, window %d,%d %d x %d\n",
		source, pictureWidth, pictureHeight, left, top, boxWidth, boxHeight,
		main.left, main.top, main.width, main.height);
	return FALSE;
}

/* The preview must leave room for the game list and the window must stay on screen. */
static BOOL expectUsableLayout(struct Screen *screen, const char *context)
{
	struct WindowState main;
	struct NativeGeometry geometry;
	if (!snapshot(screen, &main) || !readNativeGeometry(&main, &geometry))
	{
		printf("FAIL: %s: native layout geometry was unavailable\n", context);
		return FALSE;
	}
	if (main.left + main.width > screen->Width || main.minWidth > screen->Width ||
	    geometry.listHeight < 4 * nativeRowHeight(&main))
	{
		printf("FAIL: %s: window %d x %d (minimum %d) on a %d-pixel screen left a %d-pixel game list\n",
			context, main.width, main.height, main.minWidth, screen->Width, geometry.listHeight);
		return FALSE;
	}
	return TRUE;
}

static const char previewPresetControlFile[] = "LauncherTest:preview-preset-control.txt";

static BOOL readPreviewPresetControl(int *x, int *y, int *shown, int *disabled)
{
	FILE *file = fopen(previewPresetControlFile, "r");
	if (!file)
		return FALSE;
	BOOL complete = fscanf(file, "%d %d %d %d", x, y, shown, disabled) == 4;
	fclose(file);
	return complete;
}

static BOOL openPreviewSettingsProbe(struct IOStdReq *io, struct Screen *screen,
	int controls[PREF_COUNT][PREF_FIELDS])
{
	remove(previewPresetControlFile);
	return openSettingsProbe(io, screen, controls);
}

static BOOL setPreviewVisibility(struct IOStdReq *io, struct Screen *screen, BOOL show)
{
	int x = 0, y = 0, shown = -1, disabled = -1;
	if (!readPreviewPresetControl(&x, &y, &shown, &disabled) || shown != !show || disabled != show ||
	    x < 0 || x >= screen->Width || y < 0 || y >= screen->Height)
	{
		printf("FAIL: unexpected preview controls before click at %d,%d (shown %d, preset disabled %d)\n",
			x, y, shown, disabled);
		return FALSE;
	}
	if (!click(io, screen, x, y))
		return FALSE;
	for (int attempt = 0; attempt < 50; attempt++)
	{
		Delay(4);
		if (readPreviewPresetControl(&x, &y, &shown, &disabled) && shown == show && disabled == !show)
		{
			printf("PASS: screenshots %s and the Preview size chooser was %s\n",
				show ? "shown" : "hidden", show ? "enabled" : "disabled");
			return TRUE;
		}
	}
	printf("FAIL: the screenshot checkbox did not set visibility to %d (shown %d, preset disabled %d)\n",
		show, shown, disabled);
	return FALSE;
}

static BOOL exerciseDisplaySettings(struct IOStdReq *io, struct Screen *screen)
{
	int controls[PREF_COUNT][PREF_FIELDS];
	ULONG largeHeight, smallHeight;
	/* Previews load only for a selected game. The title tests leave the scanned game selected. */
	if (!expectTitle(screen, settingsGameTitle) || !openPreviewSettingsProbe(io, screen, controls))
		return FALSE;
	BOOL previewsInDetails = controls[PREF_SCREENSHOTS][PREF_STATE] == -1;
	if (!expectPreview(previewsInDetails ? "image" : "hidden"))
		return FALSE;
	static const struct SettingsState session[] = {
		{ PREF_FILTER, 1 }, { PREF_TITLE_SOURCE, 0 }, { PREF_SMART, 0 }, { PREF_METADATA, 0 },
		{ PREF_SCREENSHOTS, 0 }, { PREF_SCREENSHOT_SIZE, 0 }, { PREF_DETAILS, 1 },
	};
	if (!expectSettingsStates(controls, session, sizeof(session) / sizeof(session[0]),
		"Settings after the title changes"))
		return FALSE;
	puts("PASS: positive settings controls reflected the session title and display values");
	if (!previewsInDetails && !setPreviewVisibility(io, screen, TRUE))
		return FALSE;
	if (!chooseSettingsOption(io, screen, controls, PREF_SCREENSHOT_SIZE, 1, 3) ||
	    remove("LauncherTest:preview-state.txt") != 0 ||
	    !clickSettingsControl(io, screen, controls, PREF_SAVE) ||
	    !waitForSettingsClose(screen) || !expectTitle(screen, settingsGameTitle) ||
	    !expectFittedPreview(screen, "image", 256, &largeHeight) ||
	    !recordPreviewPixels(screen, "settings-large", "image", NULL) ||
	    !expectUsableLayout(screen, "large preview"))
		return FALSE;
	static const char *const large[] = {
		"screenshot_width=320\n", "screenshot_height=256\n", "hide_side_panel=0\n",
	};
	if (!expectSavedPreferences(large, sizeof(large) / sizeof(large[0]), "Saving the large preview"))
		return FALSE;
	puts("PASS: Settings showed the selected game's preview at the large preset, fitted, and saved it");

	static const struct SettingsState saved[] = { { PREF_SCREENSHOTS, 1 }, { PREF_SCREENSHOT_SIZE, 1 } };
	if (!openPreviewSettingsProbe(io, screen, controls) ||
	    !expectSettingsStates(controls, saved, sizeof(saved) / sizeof(saved[0]), "Settings after Save") ||
	    !chooseSettingsOption(io, screen, controls, PREF_SCREENSHOT_SIZE, 0, 3) ||
	    remove("LauncherTest:preview-state.txt") != 0 ||
	    !clickSettingsControl(io, screen, controls, PREF_USE) || !waitForSettingsClose(screen) ||
	    !expectFittedPreview(screen, "image", 96, &smallHeight) ||
	    !recordPreviewPixels(screen, "settings-small", "image", NULL) ||
	    !expectUsableLayout(screen, "small preview"))
		return FALSE;
	/* The Small preset fits the details strip at 96 pixels whenever Large had room for more. */
	if (smallHeight != (largeHeight < 96 ? largeHeight : 96))
	{
		printf("FAIL: small preview was %lu pixels high after a %lu-pixel large preview\n",
			smallHeight, largeHeight);
		return FALSE;
	}
	puts("PASS: switching to the small preset resized the preview immediately");

	if (previewsInDetails)
	{
		static const char *const startup[] = { "hide_side_panel=1\n", "screenshot_width=160\n" };
		return openPreviewSettingsProbe(io, screen, controls) &&
			clickSettingsControl(io, screen, controls, PREF_DETAILS) &&
			clickSettingsControl(io, screen, controls, PREF_SAVE) &&
			waitForSettingsClose(screen) &&
			expectSavedPreferences(startup, sizeof(startup) / sizeof(startup[0]), "Saving startup Details");
	}

	if (!openPreviewSettingsProbe(io, screen, controls) ||
	    !setPreviewVisibility(io, screen, FALSE))
		return FALSE;
	if (remove("LauncherTest:preview-state.txt") != 0 ||
	    !clickSettingsControl(io, screen, controls, PREF_USE) || !waitForSettingsClose(screen) ||
	    !expectPreview("hidden"))
		return FALSE;
	puts("PASS: hiding screenshots removed the preview immediately");
	puts("PREVIEW_PIXELS settings-hidden hidden");

	static const struct SettingsState hidden[] = { { PREF_SCREENSHOTS, 0 }, { PREF_DETAILS, 1 } };
	if (!openPreviewSettingsProbe(io, screen, controls) ||
	    !expectSettingsStates(controls, hidden, sizeof(hidden) / sizeof(hidden[0]), "Settings after Use") ||
	    !setPreviewVisibility(io, screen, TRUE) ||
	    !clickSettingsControl(io, screen, controls, PREF_DETAILS) ||
	    !clickSettingsControl(io, screen, controls, PREF_SAVE) ||
	    !waitForSettingsClose(screen) || !expectPreview("image"))
		return FALSE;
	/* Unchecked Show options are stored as hide values; the session keeps the details strip. */
	static const char *const startup[] = {
		"hide_screenshots=0\n", "hide_side_panel=1\n", "no_smart_spaces=1\n",
		"titles_from_dirs=0\n", "use_metadata_title=0\n", "screenshot_width=160\n",
	};
	if (!expectSavedPreferences(startup, sizeof(startup) / sizeof(startup[0]), "Saving the startup choices"))
		return FALSE;
	puts("PASS: positive controls saved the stored preference values");
	return TRUE;
}

#endif
