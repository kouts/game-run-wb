/* Test-only geometry observer and guest input for the native preferences dialog. */

#ifdef IGAME_SETTINGS_GEOMETRY

#include <stdio.h>

/* Included after enum SETTINGS_SAVE/USE/CANCEL in the disposable build. */
static struct Gadget *settingsButtons[SETTINGS_CANCEL + 1];

static Object *rememberSettingsButton(Object *object, ULONG id)
{
	settingsButtons[id] = (struct Gadget *)object;
	return object;
}

#undef Button
#define Button(text,id) rememberSettingsButton( +	ButtonObject, GA_Text, text, GA_ID, id, GA_RelVerify, TRUE, End, id)

static void recordSettingsGeometry(struct Window *window, Object *const *fields, size_t count)
{
	FILE *file = fopen("IGAMETEST:settings-controls.txt", "w");
	if (!file)
		return;
	for (size_t i = 0; i < count; i++)
	{
		struct Gadget *gadget = (struct Gadget *)fields[i];
		if (!gadget)
			break;
		fprintf(file, "%d %d\n", window->LeftEdge + gadget->LeftEdge + gadget->Width / 2,
			window->TopEdge + gadget->TopEdge + gadget->Height / 2);
	}
	fclose(file);
}

#else

enum {
	PREF_FILTER, PREF_SAVE, PREF_USE, PREF_CANCEL, PREF_TITLE_SOURCE, PREF_SMART,
	PREF_METADATA, PREF_SCREENSHOTS, PREF_SCREENSHOT_SIZE, PREF_HIDE_PANEL, PREF_COUNT
};
static const char settingsWindowTitle[] = "iGame Settings";
static const char settingsGeometryFile[] = "IGAMETEST:settings-controls.txt";

static BOOL openSettingsProbe(struct IOStdReq *io, struct Screen *screen,
	int positions[PREF_COUNT][2])
{
	remove(settingsGeometryFile);
	if (!pressMenuKey(io, 0x14))
		return FALSE;
	struct WindowState dialog;
	for (int attempt = 0; attempt < 50; attempt++)
	{
		if (snapshotWindow(screen, &dialog, settingsWindowTitle))
		{
			FILE *file = fopen(settingsGeometryFile, "r");
			if (file)
			{
				int count = 0;
				while (count < PREF_COUNT &&
				       fscanf(file, "%d %d", &positions[count][0], &positions[count][1]) == 2)
					count++;
				fclose(file);
				if (count == PREF_COUNT)
				{
					for (int i = 0; i < PREF_COUNT; i++)
						if (positions[i][0] < dialog.left || positions[i][0] >= dialog.left + dialog.width ||
						    positions[i][1] < dialog.top || positions[i][1] >= dialog.top + dialog.height)
						{
							puts("FAIL: settings control geometry is outside its window");
							return FALSE;
						}
					return TRUE;
				}
			}
		}
		Delay(4);
	}
	puts("FAIL: settings menu did not open a window with recorded controls");
	return FALSE;
}

static BOOL clickSettingsControl(struct IOStdReq *io, struct Screen *screen,
	int positions[PREF_COUNT][2], int control)
{
	return click(io, screen, positions[control][0], positions[control][1]);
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
	FILE *file = fopen("ENVARC:igame.prefs", "r");
	if (!file)
	{
		puts("FAIL: could not read the staged ENVARC preferences");
		return FALSE;
	}
	size_t count = fread(contents, 1, size - 1, file);
	BOOL complete = fgetc(file) == EOF && !ferror(file);
	fclose(file);
	contents[count] = '\0';
	if (!complete)
		puts("FAIL: preference fixture did not fit in the test buffer");
	return complete;
}

static BOOL expectSettingsQuery(struct IOStdReq *io, struct Screen *screen, BOOL live)
{
	struct WindowState main;
	if (!snapshot(screen, &main))
		return FALSE;
	WORD x = main.left + main.width / 3;
	WORD y = main.top + main.borderTop + 8;
	/* Type "dun" without Return to distinguish the two filter modes. */
	UWORD keys[] = { 0x22, 0x16, 0x36 };
	if (!click(io, screen, x, y))
		return FALSE;
	Delay(4);
	for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
		if (!press(io, IECLASS_RAWKEY, keys[i], FALSE) || !press(io, IECLASS_RAWKEY, keys[i], TRUE))
			return FALSE;
	Delay(20);
	if (!click(io, screen, x, main.top + main.borderTop + NATIVE_FIRST_ROW) ||
	    !expectTitle(screen, live ? "iGame - Dune II" : "iGame - Alpha Mission"))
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
	const char *pending = "ENVARC:igame.prefs.pending";
	BPTR drawer = CreateDir(pending);
	if (!drawer)
	{
		puts("FAIL: could not block the preferences staging path");
		return FALSE;
	}
	UnLock(drawer);

	int positions[PREF_COUNT][2];
	struct WindowState dialog, front;
	if (!openSettingsProbe(io, screen, positions) ||
	    !snapshotWindow(screen, &dialog, settingsWindowTitle) ||
	    !clickSettingsControl(io, screen, positions, PREF_FILTER) ||
	    !clickSettingsControl(io, screen, positions, PREF_SAVE))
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
	if (!clickSettingsControl(io, screen, positions, PREF_CANCEL) ||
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
	int positions[PREF_COUNT][2];
	if (!expectTitle(screen, "iGame") || !readSettingsPreferences(baseline, sizeof(baseline)) ||
	    !strstr(baseline, "filter_use_enter=1\n"))
	{
		puts("FAIL: settings test requires filter_use_enter=1 in ENVARC");
		return FALSE;
	}
	if (!openSettingsProbe(io, screen, positions) ||
	    !clickSettingsControl(io, screen, positions, PREF_FILTER) ||
	    !clickCloseBehindSettings(io, screen) ||
	    !clickSettingsControl(io, screen, positions, PREF_CANCEL) ||
	    !waitForSettingsClose(screen))
		return FALSE;
	Delay(20);
	if (!expectTitle(screen, "iGame"))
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
	if (!openSettingsProbe(io, screen, positions) ||
	    !clickSettingsControl(io, screen, positions, PREF_FILTER) ||
	    !clickSettingsControl(io, screen, positions, PREF_USE) ||
	    !waitForSettingsClose(screen) || !expectSettingsQuery(io, screen, TRUE) ||
	    !readSettingsPreferences(contents, sizeof(contents)) || strcmp(baseline, contents))
	{
		puts("FAIL: Use did not apply live search only in memory");
		return FALSE;
	}
	puts("PASS: Use applied live search for this session");
	if (!openSettingsProbe(io, screen, positions) ||
	    !clickSettingsControl(io, screen, positions, PREF_SAVE) ||
	    !waitForSettingsClose(screen) || !readSettingsPreferences(contents, sizeof(contents)) ||
	    !strstr(contents, "filter_use_enter=0\n"))
	{
		puts("FAIL: Save did not persist live search in ENVARC");
		return FALSE;
	}
	puts("PASS: Save persisted live search in ENVARC");
	if (!pressMenuKey(io, 0x10))
		return FALSE;
	struct WindowState main;
	for (int attempt = 0; attempt < 25; attempt++)
	{
		if (!snapshot(screen, &main))
			return TRUE;
		Delay(4);
	}
	puts("FAIL: iGame did not close after saving preferences");
	return FALSE;
}

static BOOL expectScanTitle(struct IOStdReq *io, struct Screen *screen, const char *expected)
{
	char record[100], title[100];
	snprintf(record, sizeof(record), "\"%s\";", expected);
	snprintf(title, sizeof(title), "iGame - %s", expected);
	if (!pressMenuKey(io, 0x13) || !waitForSavedList(record))
	{
		printf("FAIL: scan did not save the expected title '%s'\n", expected);
		return FALSE;
	}
	Delay(20);
	struct WindowState state;
	if (!snapshot(screen, &state))
		return FALSE;
	return click(io, screen, state.left + state.width / 3, state.top + state.borderTop + NATIVE_FIRST_ROW) &&
		expectTitle(screen, title);
}

static BOOL exerciseTitleSettings(struct IOStdReq *io, struct Screen *screen)
{
	int positions[PREF_COUNT][2];
	if (!expectTitle(screen, "iGame"))
		return FALSE;
	Delay(30);
	if (!expectScanTitle(io, screen, "Metadata Title"))
		return FALSE;
	const int controls[] = { PREF_METADATA, PREF_SMART, PREF_TITLE_SOURCE };
	const char *titles[] = { "Fast Lane", "FastLane", "Slave Header Title" };
	for (int i = 0; i < 3; i++)
	{
		if (!openSettingsProbe(io, screen, positions))
			return FALSE;
		if (controls[i] == PREF_TITLE_SOURCE)
		{
			struct WindowState dialog;
			if (!snapshotWindow(screen, &dialog, settingsWindowTitle) ||
			    !choosePopup(io, screen, positions[PREF_TITLE_SOURCE][0], positions[PREF_TITLE_SOURCE][1],
				dialog.fontHeight + 3, 1, 0))
				return FALSE;
		}
		else if (!clickSettingsControl(io, screen, positions, controls[i]))
			return FALSE;
		if (!clickSettingsControl(io, screen, positions, PREF_USE) || !waitForSettingsClose(screen) ||
		    !expectScanTitle(io, screen, titles[i]))
			return FALSE;
	}
	puts("PASS: metadata, smart spaces and slave title settings changed the same scanned game");
	return TRUE;
}

static BOOL expectPreview(const char *kind);
static BOOL expectPreviewGeometry(const char *kind, struct IBox *box,
	ULONG width, ULONG height, WORD areaHeight);
static BOOL recordPreviewPixels(struct Screen *screen, const char *label, const char *kind, ULONG *hash);

static BOOL exerciseDisplaySettings(struct IOStdReq *io, struct Screen *screen)
{
	int positions[PREF_COUNT][2];
	struct WindowState dialog, initial, layout;
	/* The 160 x 320 fixture must be scaled to the preset's height. */
	WORD largeHeight = screen->Height / 2 < 256 ? screen->Height / 2 : 256;
	if (!expectPreview("hidden") || !snapshot(screen, &initial) ||
	    !openSettingsProbe(io, screen, positions) ||
	    !clickSettingsControl(io, screen, positions, PREF_SCREENSHOTS) ||
	    !snapshotWindow(screen, &dialog, settingsWindowTitle) ||
	    !choosePopup(io, screen, positions[PREF_SCREENSHOT_SIZE][0], positions[PREF_SCREENSHOT_SIZE][1],
		dialog.fontHeight + 3, 0, 1) ||
	    !clickSettingsControl(io, screen, positions, PREF_SAVE) ||
	    !waitForSettingsClose(screen) ||
	    !expectPreviewGeometry("default", NULL, largeHeight / 2, largeHeight, largeHeight) ||
	    !recordPreviewPixels(screen, "settings-large", "default", NULL))
		return FALSE;
	if (!snapshot(screen, &layout) || layout.minWidth <= initial.minWidth)
	{
		puts("FAIL: enabling the large preview did not increase the minimum window width");
		return FALSE;
	}
	char contents[512];
	if (!readSettingsPreferences(contents, sizeof(contents)) ||
	    !strstr(contents, "screenshot_width=320\n") || !strstr(contents, "screenshot_height=256\n") ||
	    !strstr(contents, "hide_screenshots=0\n"))
	{
		puts("FAIL: screenshot settings did not persist the large preset and visible preview");
		return FALSE;
	}
	puts("PASS: Settings enabled the preview, scaled to the large preset, and saved it");
	if (!openSettingsProbe(io, screen, positions) ||
	    !snapshotWindow(screen, &dialog, settingsWindowTitle) ||
	    !choosePopup(io, screen, positions[PREF_SCREENSHOT_SIZE][0], positions[PREF_SCREENSHOT_SIZE][1],
		dialog.fontHeight + 3, 1, 0) ||
	    !clickSettingsControl(io, screen, positions, PREF_USE) || !waitForSettingsClose(screen) ||
	    !expectPreviewGeometry("default", NULL, 64, 128, 128) ||
	    !recordPreviewPixels(screen, "settings-small", "default", NULL))
		return FALSE;
	/* The Small preview fits inside the existing 180-pixel genres minimum. */
	if (!snapshot(screen, &layout) || layout.minWidth != initial.minWidth)
	{
		puts("FAIL: switching to small did not restore the minimum window width");
		return FALSE;
	}
	puts("PASS: switching to the small preset resized the preview immediately");
	if (!openSettingsProbe(io, screen, positions) ||
	    !clickSettingsControl(io, screen, positions, PREF_SCREENSHOTS))
		return FALSE;
	Delay(10);
	if (!clickSettingsControl(io, screen, positions, PREF_USE) || !waitForSettingsClose(screen) ||
	    !expectPreview("hidden"))
		return FALSE;
	puts("PASS: hiding screenshots removed the preview immediately");
	puts("PREVIEW_PIXELS settings-hidden hidden");
	return openSettingsProbe(io, screen, positions) &&
		clickSettingsControl(io, screen, positions, PREF_SCREENSHOTS) &&
		clickSettingsControl(io, screen, positions, PREF_HIDE_PANEL) &&
		clickSettingsControl(io, screen, positions, PREF_SAVE) &&
		waitForSettingsClose(screen) && expectPreview("default");
}

#endif
