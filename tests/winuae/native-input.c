/* Drive the normal launcher executable through Intuition on the test guest. */
#include <ctype.h>
#include <devices/input.h>
#include <devices/inputevent.h>
#include <dos/dosextens.h>
#include <graphics/gfxbase.h>
#include <graphics/text.h>
#include <intuition/intuitionbase.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "product-identity.h"
#include "shortcuts.h"
#include "launch-clock.h"

struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;

/* VBCC startup reserves this stack for the probe's nested UI and file checks. */
unsigned long __stack = 65536;

enum { KEY_QUIT = 0x10, LEGACY_KEY_SCAN_DRAWERS = 0x12, KEY_SCAN = 0x13, KEY_RETURN = 0x44 };

struct WindowState
{
	WORD left, top, width, height;
	WORD borderTop, borderBottom, fontHeight, minWidth;
	BOOL hasUserPort, requesting, active;
	ULONG inputEvents;
	UBYTE ownerType;
	BPTR ownerCli;
	struct Task *owner;
	char ownerName[144];
	char title[144];
};

struct NativeGeometry
{
	int width;
	int listLeft, listTop, listWidth, listHeight;
	int searchLeft, searchTop, searchWidth, searchHeight;
	int compact, groupX, groupTop, groupHeight, genreX, genreTop, genreHeight, chipsetX, chipsetY;
	int launchX, launchY;
	int yearWidth, playersWidth;
	int detailsX, detailsY, detailsShown;
	int paneLeft, paneTop, paneWidth, paneHeight;
	BOOL paneObserved;
};

static BOOL readNativeGeometry(const struct WindowState *state, struct NativeGeometry *geometry)
{
	FILE *file = fopen("LauncherTest:native-geometry.txt", "r");
	if (!file)
		return FALSE;
	int fields = fscanf(file, "%d %d %d %d %d %d %d %d %d",
		&geometry->width, &geometry->listLeft, &geometry->listTop,
		&geometry->listWidth, &geometry->listHeight, &geometry->searchLeft,
		&geometry->searchTop, &geometry->searchWidth, &geometry->searchHeight);
	fields += fscanf(file, "%d %d %d %d %d %d %d %d %d",
		&geometry->compact, &geometry->groupX, &geometry->groupTop, &geometry->groupHeight,
		&geometry->genreX, &geometry->genreTop, &geometry->genreHeight,
		&geometry->chipsetX, &geometry->chipsetY);
	geometry->launchX = geometry->launchY = 0;
	fscanf(file, "%d %d", &geometry->launchX, &geometry->launchY);
	geometry->yearWidth = geometry->playersWidth = 0;
	fscanf(file, "%d %d", &geometry->yearWidth, &geometry->playersWidth);
	geometry->detailsX = geometry->detailsY = 0;
	geometry->detailsShown = -1;
	fscanf(file, "%d %d %d", &geometry->detailsX, &geometry->detailsY, &geometry->detailsShown);
	geometry->paneObserved = fscanf(file, "%d %d %d %d", &geometry->paneLeft,
		&geometry->paneTop, &geometry->paneWidth, &geometry->paneHeight) == 4;
	fclose(file);
	return fields == 18 && geometry->width == state->width &&
		geometry->listWidth > 0 && geometry->listHeight > 0 &&
		geometry->searchWidth > 0 && geometry->searchHeight > 0;
}

/* Exact-archive runs have no observer. Retain the calibrated coordinates for them. */
static BOOL nativeLayoutCalibrated(const struct WindowState *state)
{
	struct NativeGeometry geometry;
	return readNativeGeometry(state, &geometry) ||
		(state->width == 567 && ((state->fontHeight == 8 && state->height == 358) ||
			(state->fontHeight == 11 && state->height == 367)));
}

static WORD nativeGameX(const struct WindowState *state)
{
	struct NativeGeometry geometry;
	if (readNativeGeometry(state, &geometry))
		return state->left + geometry.listLeft + geometry.listWidth / 4;
	return state->left + state->width / 4;
}

static WORD nativeSearchX(const struct WindowState *state)
{
	struct NativeGeometry geometry;
	if (readNativeGeometry(state, &geometry))
		return state->left + geometry.searchLeft + geometry.searchWidth / 2;
	return state->left + state->width / 4;
}

static WORD nativeSearchY(const struct WindowState *state)
{
	struct NativeGeometry geometry;
	if (readNativeGeometry(state, &geometry))
		return state->top + geometry.searchTop + geometry.searchHeight / 2;
	return state->top + state->borderTop + 8;
}

static WORD nativeFirstRowY(const struct WindowState *state)
{
	struct NativeGeometry geometry;
	if (readNativeGeometry(state, &geometry))
		return state->top + geometry.listTop + 2 * state->fontHeight + 5;
	return state->top + state->borderTop + (state->fontHeight == 8 ? 50 : 64);
}

static WORD nativeRowHeight(const struct WindowState *state)
{
	return state->fontHeight == 8 ? 8 : state->fontHeight + 3;
}

static WORD nativeHeaderY(const struct WindowState *state)
{
	struct NativeGeometry geometry;
	if (readNativeGeometry(state, &geometry))
		return state->top + geometry.listTop + state->fontHeight;
	return state->top + state->borderTop + (state->fontHeight == 8 ? 37 : 43);
}

static WORD nativeChooserY(const struct WindowState *state)
{
	return state->top + state->borderTop + (state->fontHeight == 8 ? 23 : 26);
}

static BOOL snapshotWindow(struct Screen *screen, struct WindowState *state, const char *requester)
{
	BOOL found = FALSE;
	ULONG lock = LockIBase(0);
	for (struct Window *window = screen->FirstWindow; window; window = window->NextWindow)
	{
		if (!window->Title)
			continue;
		if (requester ? strcmp(window->Title, requester) :
			(strcmp(window->Title, APP_DISPLAY_NAME) && strncmp(window->Title, APP_DISPLAY_NAME " - ", sizeof(APP_DISPLAY_NAME " - ") - 1)))
			continue;

		state->left = window->LeftEdge;
		state->top = window->TopEdge;
		state->width = window->Width;
		state->height = window->Height;
		state->minWidth = window->MinWidth;
		state->borderTop = window->BorderTop;
		state->borderBottom = window->BorderBottom;
		state->fontHeight = window->RPort->TxHeight;
		struct Task *owner = window->UserPort ? window->UserPort->mp_SigTask : NULL;
		state->hasUserPort = window->UserPort != NULL;
		state->requesting = window->FirstRequest != NULL;
		state->active = (window->Flags & WFLG_WINDOWACTIVE) != 0;
		state->inputEvents = window->IDCMPFlags;
		state->owner = owner;
		state->ownerType = owner ? owner->tc_Node.ln_Type : 0;
		state->ownerCli = state->ownerType == NT_PROCESS ? ((struct Process *)owner)->pr_CLI : 0;
		snprintf(state->ownerName, sizeof(state->ownerName), "%s",
		         owner && owner->tc_Node.ln_Name ? owner->tc_Node.ln_Name : "");
		snprintf(state->title, sizeof(state->title), "%s", window->Title);
		found = TRUE;
		break;
	}
	UnlockIBase(lock);
	return found;
}

static BOOL snapshot(struct Screen *screen, struct WindowState *state)
{
	return snapshotWindow(screen, state, NULL);
}

static BOOL windowAcceptsInput(const struct WindowState *state)
{
	return state->active && state->hasUserPort && !state->requesting;
}

static BOOL waitForNativeList(struct Screen *screen, struct WindowState *state)
{
	struct NativeGeometry geometry;
	for (int attempt = 0; attempt < 125; attempt++)
	{
		if (snapshot(screen, state) && windowAcceptsInput(state) && readNativeGeometry(state, &geometry))
			return TRUE;
		Delay(4);
	}
	puts("FAIL: the native list did not become ready");
	return FALSE;
}

static BOOL checkLaunchMode(struct Screen *screen, struct WindowState *state, BOOL workbenchStart)
{
	/* The window can become visible before its IDCMP port identifies the app process. */
	BOOL waited = state->ownerType != NT_PROCESS;
	for (int retry = 0; state->ownerType != NT_PROCESS && retry < 20; retry++)
	{
		Delay(5);
		snapshot(screen, state);
	}
	if (state->ownerType == NT_PROCESS && (state->ownerCli == 0) == workbenchStart)
	{
		if (waited)
			puts("Resolved the launcher window's DOS process after it became visible");
		return TRUE;
	}
	printf("FAIL: expected a %s process for '%s', IDCMP port %s, owner '%s', type %u, CLI 0x%lx\n",
	       workbenchStart ? "Workbench" : "Shell", state->title,
	       state->hasUserPort ? "present" : "missing", state->ownerName,
	       (unsigned int)state->ownerType, (unsigned long)state->ownerCli);
	return FALSE;
}

static BOOL sendEvent(struct IOStdReq *io, struct InputEvent *event)
{
	CurrentTime(&event->ie_TimeStamp.tv_secs, &event->ie_TimeStamp.tv_micro);
	io->io_Command = IND_WRITEEVENT;
	io->io_Data = event;
	io->io_Length = sizeof(*event);
	return DoIO((struct IORequest *)io) == 0;
}

static BOOL positionPointer(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y, UWORD qualifier)
{
	struct IEPointerPixel position = { screen, { x, y } };
	struct InputEvent event = { 0 };
	event.ie_Class = IECLASS_NEWPOINTERPOS;
	event.ie_SubClass = IESUBCLASS_PIXEL;
	event.ie_EventAddress = &position;
	event.ie_Qualifier = qualifier;
	return sendEvent(io, &event);
}

static BOOL movePointer(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y)
{
	return positionPointer(io, screen, x, y, 0);
}

static BOOL press(struct IOStdReq *io, UBYTE class, UWORD code, BOOL release)
{
	struct InputEvent event = { 0 };
	event.ie_Class = class;
	event.ie_Code = release ? code | IECODE_UP_PREFIX : code;
	return sendEvent(io, &event);
}

static BOOL click(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y)
{
	return movePointer(io, screen, x, y) &&
	       press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, FALSE) &&
	       press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE);
}

static BOOL doubleClick(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y)
{
	if (!click(io, screen, x, y))
		return FALSE;
	Delay(3);
	return click(io, screen, x, y);
}

static BOOL dragVertically(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y, WORD delta)
{
	return movePointer(io, screen, x, y) &&
	       press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, FALSE) &&
	       positionPointer(io, screen, x, y + delta, IEQUALIFIER_LEFTBUTTON) &&
	       press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE);
}

static BOOL expectTitle(struct Screen *screen, const char *expected)
{
	struct WindowState state = { 0 };
	for (int retry = 0; retry < 25; retry++)
	{
		if (snapshot(screen, &state) && !strcmp(state.title, expected))
			return TRUE;
		Delay(4);
	}
	printf("FAIL: expected window title '%s', got '%s'\n", expected, state.title);
	return FALSE;
}

/* The layout observer writes on the app's next wakeup, so wait for a file that matches the settled width. */
static BOOL settledNativeGeometry(struct Screen *screen, const struct WindowState *resized,
	struct NativeGeometry *geometry)
{
	for (int retry = 0; retry < 50; retry++)
	{
		struct WindowState current = { 0 };
		if (snapshot(screen, &current) && current.width == resized->width &&
		    readNativeGeometry(&current, geometry))
			return TRUE;
		Delay(2);
	}
	return FALSE;
}

static BOOL expectStableTitle(struct Screen *screen, const char *expected)
{
	for (int retry = 0; retry < 25; retry++)
	{
		struct WindowState state = { 0 };
		if (!snapshot(screen, &state) || strcmp(state.title, expected))
		{
			printf("FAIL: window title changed to '%s' after clicking an empty row\n", state.title);
			return FALSE;
		}
		Delay(2);
	}
	return TRUE;
}

static BOOL typeSearchKeys(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y,
	const UWORD *keys, size_t count)
{
	if (!click(io, screen, x, y))
		return FALSE;
	Delay(4);
	for (size_t i = 0; i < count; i++)
	{
		if (!press(io, IECLASS_RAWKEY, keys[i], FALSE) ||
		    !press(io, IECLASS_RAWKEY, keys[i], TRUE))
			return FALSE;
	}
	return TRUE;
}

static BOOL enterSearch(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y,
	const UWORD *keys, size_t count)
{
	return typeSearchKeys(io, screen, x, y, keys, count) && expectTitle(screen, APP_DISPLAY_NAME);
}

static BOOL searchForDune(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y)
{
	const UWORD keys[] = { 0x22, 0x16, 0x36, 0x12, 0x44 };
	return enterSearch(io, screen, x, y, keys, sizeof(keys) / sizeof(keys[0]));
}

static WORD nativeHeaderX(const struct WindowState *state, WORD percent)
{
	struct NativeGeometry geometry;
	if (readNativeGeometry(state, &geometry))
	{
		if (geometry.yearWidth && geometry.playersWidth)
		{
			WORD edge = state->left + geometry.listLeft + geometry.listWidth - 15;
			if (percent >= 85)
				return edge - geometry.playersWidth / 2;
			edge -= geometry.playersWidth;
			if (percent >= 70)
				return edge - geometry.yearWidth / 2;
			return state->left + geometry.listLeft + 20;
		}
		return state->left + geometry.listLeft + 4 + (geometry.listWidth - 18) * percent / 100;
	}
	return state->left + 6 + (state->width / 2 - 14) * percent / 100;
}

static BOOL scanRepositories(struct IOStdReq *io, struct Screen *screen, const struct WindowState *state);
static BOOL exitWorkflow(struct IOStdReq *io, struct Screen *screen);
enum ScanStep { SCAN_CANCEL, SCAN_ADD, SCAN_REPEAT };
static BOOL scanFixtureRepository(struct IOStdReq *io, struct Screen *screen, enum ScanStep step);
static const char scanDialogMenuLabel[] = "Scan for Games...";
static const char scanDialogTitle[] = "Scan for Games";
static const char legacyScanMenuLabel[] = "Scan for WHDLoad Games";

/* Retained releases start scanning from the menu. The current menu opens a draft. */
static BOOL hasScanDialog(struct Screen *screen)
{
	ULONG lock = LockIBase(0);
	const struct Window *window = IntuitionBase->ActiveWindow;
	const struct Menu *menu = window && window->WScreen == screen ? window->MenuStrip : NULL;
	BOOL found = FALSE;
	for (; menu && !found; menu = menu->NextMenu)
	{
		for (const struct MenuItem *item = menu->FirstItem; item; item = item->NextItem)
		{
			if (item->ItemFill && (item->Flags & (ITEMTEXT | COMMSEQ)) == (ITEMTEXT | COMMSEQ) &&
			    toupper((unsigned char)item->Command) == GL_SHORTCUT_SCAN[0] &&
			    !strcmp(((const struct IntuiText *)item->ItemFill)->IText, scanDialogMenuLabel))
			{
				found = TRUE;
				break;
			}
		}
	}
	UnlockIBase(lock);
	return found;
}

static BOOL waitForScanDialog(struct Screen *screen)
{
	struct WindowState dialog;
	for (int retry = 0; retry < 100; retry++)
	{
		if (snapshotWindow(screen, &dialog, scanDialogTitle) && windowAcceptsInput(&dialog))
			return TRUE;
		Delay(3);
	}
	printf("FAIL: %s did not become ready\n", scanDialogTitle);
	return FALSE;
}

static BOOL pressScanDefault(struct IOStdReq *io)
{
	return press(io, IECLASS_RAWKEY, KEY_RETURN, FALSE) &&
	       press(io, IECLASS_RAWKEY, KEY_RETURN, TRUE);
}

static BOOL pressRequesterDefault(struct IOStdReq *io)
{
	struct InputEvent event = { 0 };
	event.ie_Class = IECLASS_RAWKEY;
	event.ie_Code = 0x35; /* Left Amiga+B activates EasyRequest's OK gadget. */
	event.ie_Qualifier = IEQUALIFIER_LCOMMAND;
	if (!sendEvent(io, &event))
		return FALSE;
	event.ie_Code |= IECODE_UP_PREFIX;
	return sendEvent(io, &event);
}

/* The scan draft and its result requester share a title. ReAction's draft
 * has IDCMP_CLOSEWINDOW for its close gadget; the EasyRequest does not. */
static BOOL dismissScanSuccess(struct IOStdReq *io, struct Screen *screen, BOOL required, int attempts)
{
	struct WindowState window;
	for (int retry = 0; retry < attempts; retry++)
	{
		if (snapshotWindow(screen, &window, scanDialogTitle) && window.active &&
		    !(window.inputEvents & IDCMP_CLOSEWINDOW))
			return pressRequesterDefault(io);
		Delay(5);
	}
	if (!required)
		return TRUE;
	puts("FAIL: successful scan requester did not become active");
	return FALSE;
}

static BOOL selectRepository(struct IOStdReq *io, struct Screen *screen, const struct WindowState *main,
	enum ScanStep step)
{
	if (hasScanDialog(screen))
		return scanFixtureRepository(io, screen, step);
	BOOL cancel = step == SCAN_CANCEL;
	static const char requesterTitle[] = "Choose a Drawer to Scan";
	if (!scanRepositories(io, screen, main))
		return FALSE;

	struct WindowState requester;
	for (int retry = 0; !snapshotWindow(screen, &requester, requesterTitle); retry++)
	{
		if (retry == 50)
		{
			puts("FAIL: ASL repository requester didn't open");
			return FALSE;
		}
		Delay(5);
	}

	Delay(8);
	if (requester.top > 40)
	{
		/* Keep the ASL buttons on screen when the larger launcher window was moved down. */
		if (!dragVertically(io, screen, requester.left + requester.width / 2,
		    requester.top + requester.borderTop / 2, 16 - requester.top))
			return FALSE;
		Delay(8);
		if (!snapshotWindow(screen, &requester, requesterTitle) || requester.top > 40)
		{
			puts("FAIL: could not position the ASL requester within the guest screen");
			return FALSE;
		}
	}
	if (!cancel)
	{
		/* This fixture has one drawer in the ASL list. Open it before accepting. */
		WORD drawerX = requester.left + requester.width / 3;
		WORD drawerY = requester.top + requester.borderTop + 9;
		if (!click(io, screen, drawerX, drawerY))
			return FALSE;
		Delay(3);
		if (!click(io, screen, drawerX, drawerY))
			return FALSE;
		Delay(8);
	}
	WORD buttonX = requester.width / 9;
	if (cancel)
		buttonX = requester.width - buttonX;
	if (!click(io, screen, requester.left + buttonX,
	           requester.top + requester.height - requester.borderBottom - 8))
		return FALSE;

	for (int retry = 0; retry < 50; retry++)
	{
		if (!snapshotWindow(screen, &requester, requesterTitle))
			return TRUE;
		Delay(5);
	}
	printf("FAIL: %s left ASL requester open at %d,%d (%dx%d, bottom border %d)\n",
	       cancel ? "Cancel" : "OK", requester.left, requester.top, requester.width,
	       requester.height, requester.borderBottom);
	return FALSE;
}

static BOOL pressMenuKey(struct IOStdReq *io, UWORD key)
{
	struct InputEvent event = { 0 };
	event.ie_Class = IECLASS_RAWKEY;
	event.ie_Code = key;
	event.ie_Qualifier = IEQUALIFIER_RCOMMAND;
	if (!sendEvent(io, &event))
		return FALSE;
	event.ie_Code |= IECODE_UP_PREFIX;
	return sendEvent(io, &event);
}

static BOOL pressWindowMenuKey(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *state, UWORD key)
{
	if (!click(io, screen, state->left + state->width / 2, state->top + state->borderTop / 2))
		return FALSE;
	Delay(5);
	return pressMenuKey(io, key);
}

static BOOL scanRepositories(struct IOStdReq *io, struct Screen *screen, const struct WindowState *state)
{
	BOOL dialog = hasScanDialog(screen);
	return pressWindowMenuKey(io, screen, state, KEY_SCAN) &&
	       (!dialog || (waitForScanDialog(screen) && pressScanDefault(io)));
}

static BOOL scanRepositoriesExpectSuccess(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *state)
{
	BOOL dialog = hasScanDialog(screen);
	return scanRepositories(io, screen, state) && (!dialog || dismissScanSuccess(io, screen, TRUE, 600));
}

static BOOL waitForSavedList(const char *text)
{
	BOOL found = FALSE;
	for (int retry = 0; retry < 100 && !found; retry++)
	{
		FILE *file = fopen("LauncherTest:gameslist.csv", "r");
		if (file)
		{
			char line[700];
			while (fgets(line, sizeof(line), file))
			{
				if (strstr(line, text))
				{
					found = TRUE;
					break;
				}
			}
			fclose(file);
		}
		Delay(5);
	}
	return found;
}

static BOOL expectLaunchError(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState error;
	for (int retry = 0; retry < 50; retry++)
	{
		if (snapshotWindow(screen, &error, APP_DISPLAY_NAME " Error"))
		{
			if (!click(io, screen, error.left + error.width / 2,
			           error.top + error.height - error.borderBottom - 8))
				return FALSE;
			Delay(10);
			puts("PASS: launcher reported the launch error");
			return TRUE;
		}
		Delay(5);
	}
	puts("FAIL: launcher did not show a launch error");
	return FALSE;
}

static BOOL exercisePackagedGuide(struct IOStdReq *io, struct Screen *screen, const struct WindowState *parent);

static BOOL timeLaunchReturn(struct IOStdReq *input)
{
	struct MsgPort *reply = input->io_Message.mn_ReplyPort;
	struct timerequest *timer = (struct timerequest *)CreateIORequest(reply, sizeof(*timer));
	if (!timer)
		return FALSE;
	if (OpenDevice(TIMERNAME, UNIT_ECLOCK, (struct IORequest *)timer, 0))
	{
		DeleteIORequest((struct IORequest *)timer);
		puts("FAIL: cannot open timer.device for launch timing");
		return FALSE;
	}

	struct LaunchClock clock = { 0 };
	clock.port.mp_Node.ln_Name = LAUNCH_CLOCK_PORT;
	clock.port.mp_Node.ln_Pri = 1;
	clock.port.mp_Flags = PA_IGNORE;
	clock.timer = TimerBase = timer->tr_node.io_Device;
	AddPort(&clock.port);
	struct EClockVal start;
	ULONG frequency = ReadEClock(&start);
	BOOL sent = frequency && press(input, IECLASS_RAWKEY, KEY_RETURN, FALSE) &&
		press(input, IECLASS_RAWKEY, KEY_RETURN, TRUE);
	for (int attempt = 0; sent && !clock.frequency && attempt < 600; attempt++)
		Delay(5);
	RemPort(&clock.port);
	CloseDevice((struct IORequest *)timer);
	DeleteIORequest((struct IORequest *)timer);
	if (!sent || clock.frequency != frequency)
	{
		puts("FAIL: Return did not reach the launch fixture with a matching E-clock");
		return FALSE;
	}
	printf("LAUNCH_CLOCK %lu %lu %lu %lu %lu\n", frequency, start.ev_hi, start.ev_lo,
		clock.entry.ev_hi, clock.entry.ev_lo);
	return TRUE;
}

static BOOL exerciseRealWHDLoad(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState window;
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !snapshot(screen, &window))
		return FALSE;
	Delay(25);
	WORD x = nativeGameX(&window);
	WORD y = nativeFirstRowY(&window);
	if (!doubleClick(io, screen, x, y))
		return FALSE;

	/* WHDLoad stops Workbench tasks while the slave has control. */
	for (int retry = 0; retry < 200; retry++)
	{
		struct WindowState error;
		if (snapshotWindow(screen, &error, APP_DISPLAY_NAME " Error"))
		{
			puts("FAIL: launcher reported a real WHDLoad launch error");
			return FALSE;
		}
		FILE *marker = fopen("LauncherTest:whdload-return.txt", "r");
		if (marker)
		{
			BOOL completed = fgetc(marker) != EOF;
			fclose(marker);
			if (completed)
			{
				Delay(25);
				if (!expectTitle(screen, APP_DISPLAY_NAME " - Sqrxz") ||
				    snapshotWindow(screen, &error, APP_DISPLAY_NAME " Error") ||
				    !pressWindowMenuKey(io, screen, &window, KEY_QUIT))
					return FALSE;
				for (int attempt = 0; attempt < 50; attempt++)
				{
					if (!snapshot(screen, &window))
					{
						puts("PASS: WHDLoad returned to launcher and Quit closed its window");
						return TRUE;
					}
					Delay(5);
				}
				puts("FAIL: launcher did not close after WHDLoad returned");
				return FALSE;
			}
		}
		Delay(5);
	}
	puts("FAIL: WHDLoad did not run its cleanup script");
	return FALSE;
}

static const char realLaunchWindowTitle[] = APP_DISPLAY_NAME " - ! Stage 2 Launch Fixture";

static BOOL pressPackagedLaunchDown(struct IOStdReq *io, struct Screen *screen, struct WindowState *main)
{
	enum { KEY_DOWN = 0x4d };
	/* Exact archives have no layout observer. Down selects the first visible row. */
	for (int attempt = 0; attempt < 75; attempt++)
	{
		if (snapshot(screen, main) && windowAcceptsInput(main) &&
		    (main->inputEvents & IDCMP_RAWKEY) && !strcmp(main->title, APP_DISPLAY_NAME))
			return press(io, IECLASS_RAWKEY, KEY_DOWN, FALSE) && press(io, IECLASS_RAWKEY, KEY_DOWN, TRUE);
		Delay(4);
	}
	puts("FAIL: launcher did not regain keyboard input after Help");
	return FALSE;
}

static BOOL exerciseLaunch(struct IOStdReq *io, struct Screen *screen, const char *mode,
	const char *scenario, BOOL workbenchStart, BOOL timed)
{
	struct WindowState main;
	for (int retry = 0; !snapshot(screen, &main); retry++)
	{
		if (retry == 150)
		{
			puts("FAIL: launcher window did not open for launch test");
			return FALSE;
		}
		Delay(5);
	}
	if (workbenchStart && !checkLaunchMode(screen, &main, TRUE))
		return FALSE;
	if (workbenchStart)
		puts("PASS: launcher started as a Workbench process");
	Delay(50);
	BOOL packaged = !strcmp(mode, "packaged-launch");
	BOOL packagedWHDLoad = packaged && !strcmp(scenario, "whdload");
	if (packaged && !exercisePackagedGuide(io, screen, &main))
		return FALSE;
	if (timed)
	{
		enum { KEY_LAUNCH_UP = 0x4c, KEY_LAUNCH_DOWN = 0x4d };
		BOOL real = !strcmp(mode, "native-launch-real");
		const char *target = real ? realLaunchWindowTitle : APP_DISPLAY_NAME " - Launch Fixture";
		static const char padding[] = APP_DISPLAY_NAME " - Padding Game ";
		static const char selection[] = APP_DISPLAY_NAME " - ";
		BOOL selected = FALSE;
		for (int attempt = 0; attempt < 60; attempt++)
		{
			if (snapshot(screen, &main) && main.active && !main.requesting &&
			    (main.inputEvents & IDCMP_RAWKEY))
			{
				if (!strcmp(main.title, target))
				{
					selected = TRUE;
					break;
				}
				if (!strncmp(main.title, padding, sizeof(padding) - 1) ||
				    (real && !strncmp(main.title, selection, sizeof(selection) - 1)))
				{
					if (!press(io, IECLASS_RAWKEY, KEY_LAUNCH_UP, FALSE) ||
					    !press(io, IECLASS_RAWKEY, KEY_LAUNCH_UP, TRUE))
						return FALSE;
				}
				else if (!strcmp(main.title, APP_DISPLAY_NAME))
				{
					/* Timed binaries can lack a layout observer. Start from the first row by keyboard. */
					if (!press(io, IECLASS_RAWKEY, KEY_LAUNCH_DOWN, FALSE) ||
					    !press(io, IECLASS_RAWKEY, KEY_LAUNCH_DOWN, TRUE))
						return FALSE;
				}
				else
				{
					printf("FAIL: unexpected launch selection '%s'\n", main.title);
					return FALSE;
				}
			}
			Delay(75);
		}
		if (!selected)
		{
			printf("FAIL: the first visible launch row could not be selected "
			       "(title '%s', active %d, requester %d, raw key input %d)\n", main.title,
			       main.active, main.requesting, (main.inputEvents & IDCMP_RAWKEY) != 0);
			return FALSE;
		}
		Delay(5);
		if (!timeLaunchReturn(io))
			return FALSE;
	}
	else if (!strcmp(scenario, "workbench"))
	{
		WORD x = nativeGameX(&main);
		WORD y = nativeFirstRowY(&main);
		struct NativeGeometry geometry;
		if (readNativeGeometry(&main, &geometry) && geometry.launchX > 0)
		{
			if (!click(io, screen, x, y) || !expectTitle(screen, APP_DISPLAY_NAME " - Launch Fixture") ||
			    !click(io, screen, main.left + geometry.launchX, main.top + geometry.launchY))
				return FALSE;
		}
		else if (!doubleClick(io, screen, x, y))
			return FALSE;
	}
	else if (!(packagedWHDLoad ? pressPackagedLaunchDown(io, screen, &main) :
	             click(io, screen, nativeGameX(&main), nativeFirstRowY(&main))) ||
	         !expectTitle(screen, APP_DISPLAY_NAME " - Launch Fixture") ||
	         !press(io, IECLASS_RAWKEY, KEY_RETURN, FALSE) ||
	         !press(io, IECLASS_RAWKEY, KEY_RETURN, TRUE))
		return FALSE;

	BOOL launched = FALSE;
	for (int retry = 0; retry < 50 && !launched; retry++)
	{
		FILE *log = fopen("LauncherTest:launch.log", "r");
		if (log)
		{
			launched = fgetc(log) != EOF;
			fclose(log);
		}
		if (!launched)
			Delay(5);
	}
	if (!launched)
	{
		printf("FAIL: no launch from the window at %d,%d (%dx%d)\n",
		       main.left, main.top, main.width, main.height);
		return FALSE;
	}
	puts("PASS: launcher started the fixture launcher");

	/* Exercise the requester in the same functional boot after a successful launch. */
	if (!timed && !strcmp(scenario, "whdload"))
	{
		if (!DeleteFile("LauncherTest:Launch Drawer/Space Game.slave"))
		{
			puts("FAIL: could not remove the launch fixture slave");
			return FALSE;
		}
		if (!press(io, IECLASS_RAWKEY, KEY_RETURN, FALSE) ||
		    !press(io, IECLASS_RAWKEY, KEY_RETURN, TRUE) || !expectLaunchError(io, screen))
			return FALSE;
	}

	if (!click(io, screen, main.left + 8, main.top + main.borderTop / 2))
		return FALSE;
	for (int retry = 0; retry < 50; retry++)
	{
		if (!snapshot(screen, &main))
			return TRUE;
		Delay(5);
	}
	puts("FAIL: launcher did not close after launch");
	return FALSE;
}

static BOOL exerciseSort(struct IOStdReq *io, struct Screen *screen, struct WindowState *state,
	WORD firstRow, WORD rowHeight)
{
	static const char *titles[] = {
		APP_DISPLAY_NAME " - Alpha Mission", APP_DISPLAY_NAME " - Beta Arcade", APP_DISPLAY_NAME " - Dune II",
		APP_DISPLAY_NAME " - Dune [1]", APP_DISPLAY_NAME " - alpha Rally"
	};
	/* Expected row order after each header click in this sequence. */
	static const struct { WORD headingX; UBYTE order[5]; const char *label; } steps[] = {
		{  0, { 0, 1, 2, 3, 4 }, "initial" },
		{ 35, { 0, 1, 2, 3, 4 }, "title ascending" },
		{ 35, { 4, 3, 2, 1, 0 }, "title descending" },
		{ 77, { 1, 0, 3, 2, 4 }, "year ascending" },
		{ 77, { 4, 3, 2, 0, 1 }, "year descending" },
		{ 92, { 1, 0, 4, 3, 2 }, "players ascending" },
		{ 92, { 2, 4, 3, 0, 1 }, "players descending" },
		{ 77, { 1, 0, 2, 3, 4 }, "year reselected" },
		{ 35, { 0, 1, 2, 3, 4 }, "title reselected" }
	};
	WORD headingY = nativeHeaderY(state);
	WORD rowX = nativeGameX(state);
	for (int i = 0; i < sizeof(steps) / sizeof(steps[0]); i++)
	{
		if (steps[i].headingX &&
		    !click(io, screen, nativeHeaderX(state, steps[i].headingX), headingY))
			return FALSE;
		Delay(5);
		for (int row = 0; row < sizeof(titles) / sizeof(titles[0]); row++)
		{
			if (!click(io, screen, rowX, firstRow + row * rowHeight))
				return FALSE;
			Delay(5);
			if (!expectTitle(screen, titles[steps[i].order[row]]))
			{
				printf("FAIL: %s, row %d\n", steps[i].label, row + 1);
				return FALSE;
			}
		}
		printf("PASS: %s order\n", steps[i].label);
	}
	if (!click(io, screen, nativeHeaderX(state, 92), headingY) ||
	    !searchForDune(io, screen, nativeSearchX(state), nativeSearchY(state)) ||
	    !click(io, screen, rowX, firstRow) || !expectTitle(screen, titles[3]) ||
	    !click(io, screen, rowX, firstRow + rowHeight) || !expectTitle(screen, titles[2]))
	{
		puts("FAIL: search did not retain ascending Players order");
		return FALSE;
	}
	puts("PASS: search retained ascending Players order");
	if (!click(io, screen, state->left + 8, state->top + state->borderTop / 2))
		return FALSE;
	Delay(10);
	if (!snapshot(screen, state))
		return TRUE;
	puts("FAIL: launcher did not close after sorting");
	return FALSE;
}

enum GroupIndex { GROUP_ALL, GROUP_FAVOURITES, GROUP_LAST_PLAYED, GROUP_MOST_PLAYED, GROUP_NEVER_PLAYED };

static BOOL choosePopup(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y,
	WORD rowHeight, WORD previous, WORD next)
{
	/* Popup rows align the active choice with the control. */
	WORD itemY = y + (next - previous) * rowHeight;
	if (!movePointer(io, screen, x, y) || !press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, FALSE))
		return FALSE;
	Delay(10);
	if (!positionPointer(io, screen, x, itemY, IEQUALIFIER_LEFTBUTTON))
		return FALSE;
	Delay(5);
	return press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE);
}

static BOOL chooseGroup(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *state, enum GroupIndex previous, enum GroupIndex next)
{
	struct NativeGeometry geometry;
	if (readNativeGeometry(state, &geometry))
	{
		WORD x = state->left + geometry.groupX;
		WORD y = state->top + geometry.groupTop;
		if (geometry.compact)
			return choosePopup(io, screen, x, y + geometry.groupHeight / 2,
				state->fontHeight + 3, previous, next);
		return click(io, screen, x, y + 2 * state->fontHeight + 5 + next * nativeRowHeight(state));
	}
	return choosePopup(io, screen, state->left + state->width / 4,
		nativeChooserY(state), state->fontHeight + 3, previous, next);
}

static BOOL moveWindowDown(struct IOStdReq *io, struct Screen *screen, struct WindowState *state)
{
	/* Leave room above the chooser when the last option is active. */
	WORD x = state->left + state->width / 2;
	WORD y = state->top + state->borderTop / 2;
	WORD initialTop = state->top;
	if (!dragVertically(io, screen, x, y, 80))
		return FALSE;
	Delay(10);
	if (!snapshot(screen, state) || state->top < initialTop + 60)
	{
		puts("FAIL: could not move window to calibrate the popup");
		return FALSE;
	}
	return TRUE;
}

static BOOL exerciseFavourites(struct IOStdReq *io, struct Screen *screen, struct WindowState *state,
	WORD firstRow, WORD rowHeight)
{
	WORD x = nativeGameX(state);
	WORD headingY = nativeHeaderY(state);
	const char *dune = APP_DISPLAY_NAME " - Dune [1]";
	const char *duneII = APP_DISPLAY_NAME " - Dune II";
	const char *all[] = { APP_DISPLAY_NAME " - Alpha Mission", dune, APP_DISPLAY_NAME " - Beta Arcade", APP_DISPLAY_NAME " - Dune Arcade", duneII };
	Delay(25);
	if (!click(io, screen, nativeHeaderX(state, 92), headingY))
		return FALSE;
	Delay(5);
	for (int i = 0; i < sizeof(all) / sizeof(all[0]); i++)
	{
		if (!click(io, screen, x, firstRow + i * rowHeight) || !expectTitle(screen, all[i]))
		{
			printf("FAIL: initial All list did not sort by Players at row %d\n", i + 1);
			return FALSE;
		}
	}
	puts("PASS: All showed five visible entries in Players order");
	if (!chooseGroup(io, screen, state, GROUP_ALL, GROUP_FAVOURITES) || !expectTitle(screen, APP_DISPLAY_NAME) ||
	    !click(io, screen, x, firstRow) || !expectTitle(screen, APP_DISPLAY_NAME " - Alpha Mission") ||
	    !click(io, screen, x, firstRow + rowHeight) || !expectTitle(screen, dune) ||
	    !click(io, screen, x, firstRow + 2 * rowHeight) || !expectTitle(screen, duneII) ||
	    !click(io, screen, x, firstRow + 3 * rowHeight) || !expectStableTitle(screen, duneII))
	{
		puts("FAIL: Favourites did not show exactly the three visible favourites in Players order");
		return FALSE;
	}
	puts("PASS: Favourites filter excluded hidden, deleted, and non-favourite entries");

	if (!searchForDune(io, screen, x, state->top + state->borderTop + 8) ||
	    !click(io, screen, x, firstRow) || !expectTitle(screen, dune) ||
	    !click(io, screen, x, firstRow + rowHeight) || !expectTitle(screen, duneII) ||
	    !click(io, screen, x, firstRow + 2 * rowHeight) || !expectStableTitle(screen, duneII))
	{
		puts("FAIL: search did not intersect Favourites");
		return FALSE;
	}
	puts("PASS: search intersected Favourites and retained Players order");

	if (!chooseGroup(io, screen, state, GROUP_FAVOURITES, GROUP_ALL) || !expectTitle(screen, APP_DISPLAY_NAME) ||
	    !click(io, screen, x, firstRow) || !expectTitle(screen, dune) ||
	    !click(io, screen, x, firstRow + rowHeight) || !expectTitle(screen, APP_DISPLAY_NAME " - Dune Arcade") ||
	    !click(io, screen, x, firstRow + 2 * rowHeight) || !expectTitle(screen, duneII) ||
	    !click(io, screen, x, firstRow + 3 * rowHeight) || !expectStableTitle(screen, duneII))
	{
		puts("FAIL: restoring All did not retain the query and Players order");
		return FALSE;
	}
	puts("PASS: switching to All retained the query and Players order");
	if (!click(io, screen, state->left + 8, state->top + state->borderTop / 2))
		return FALSE;
	Delay(10);
	if (!snapshot(screen, state))
		return TRUE;
	puts("FAIL: launcher did not close after filtering");
	return FALSE;
}

static BOOL expectHistoryRows(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *state, WORD rowHeight, const char *const *titles)
{
	WORD rowX = nativeGameX(state);
	WORD rowY = nativeFirstRowY(state);
	char expected[144] = APP_DISPLAY_NAME;
	for (; *titles; titles++, rowY += rowHeight)
	{
		snprintf(expected, sizeof(expected), APP_DISPLAY_NAME " - %s", *titles);
		if (!click(io, screen, rowX, rowY) || !expectTitle(screen, expected))
			return FALSE;
	}
	return click(io, screen, rowX, rowY) && expectStableTitle(screen, expected);
}

static BOOL exercisePlayHistory(struct IOStdReq *io, struct Screen *screen, struct WindowState *state,
	WORD rowHeight)
{
	static const char *const last[] = { "Banshee", "Dune B", NULL };
	static const char *const mostByTitle[] = { "Banshee", "Dune A", "Dune B", "Dune C", "Dune Tie", NULL };
	static const char *const never[] = { "Arctic", "Dune Zero", NULL };
	static const char *const mostByYear[] = { "Dune Tie", "Dune C", "Dune A", "Dune B", "Banshee", NULL };
	static const char *const mostWithQuery[] = { "Dune Tie", "Dune C", "Dune A", "Dune B", NULL };
	static const char *const neverWithQuery[] = { "Dune Zero", NULL };
	static const char *const lastWithQuery[] = { "Dune B", NULL };
	if (!moveWindowDown(io, screen, state))
		return FALSE;

	static const struct {
		enum GroupIndex group;
		const char *const *titles;
		const char *label;
	} states[] = {
		{ GROUP_LAST_PLAYED, last, "Last Played" },
		{ GROUP_MOST_PLAYED, mostByTitle, "Most Played in default title order" },
		{ GROUP_NEVER_PLAYED, never, "Never Played includes zero and negative counts" },
		{ GROUP_MOST_PLAYED, mostByYear, "Most Played in tied Year order" },
		{ GROUP_MOST_PLAYED, mostWithQuery, "Most Played with the Dune query" },
		{ GROUP_NEVER_PLAYED, neverWithQuery, "Never Played with the Dune query" },
		{ GROUP_LAST_PLAYED, lastWithQuery, "Last Played with the Dune query" }
	};
	enum GroupIndex group = GROUP_ALL;
	for (int i = 0; i < sizeof(states) / sizeof(states[0]); i++)
	{
		if (i == 3 && !click(io, screen, nativeHeaderX(state, 77),
		                    nativeHeaderY(state)))
			return FALSE;
		if (group != states[i].group && !chooseGroup(io, screen, state, group, states[i].group))
			return FALSE;
		group = states[i].group;
		if (i == 4 && !searchForDune(io, screen, nativeSearchX(state), nativeSearchY(state)))
			return FALSE;
		if (!expectTitle(screen, APP_DISPLAY_NAME) || !expectHistoryRows(io, screen, state, rowHeight, states[i].titles))
		{
			printf("FAIL: %s did not show the expected rows\n", states[i].label);
			return FALSE;
		}
		printf("PASS: %s showed the expected rows\n", states[i].label);
	}
	if (!click(io, screen, state->left + 8, state->top + state->borderTop / 2))
		return FALSE;
	Delay(10);
	if (!snapshot(screen, state))
		return TRUE;
	puts("FAIL: launcher did not close after play-history filtering");
	return FALSE;
}

static BOOL recordRows(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *window, const char *stage, WORD genre, WORD chipset)
{
	char titles[5][128];
	char previous[144] = APP_DISPLAY_NAME;
	WORD x = window->left + window->width / 3;
	WORD y = nativeFirstRowY(window);
	int count;
	if (!expectTitle(screen, previous))
		return FALSE;
	for (count = 0; count < sizeof(titles) / sizeof(titles[0]); count++, y += nativeRowHeight(window))
	{
		if (!click(io, screen, x, y))
			return FALSE;
		struct WindowState row;
		BOOL changed = FALSE;
		for (int retry = 0; retry < 25; retry++)
		{
			Delay(2);
			if (!snapshot(screen, &row))
				return FALSE;
			if (strcmp(previous, row.title))
			{
				changed = TRUE;
				break;
			}
		}
		if (!changed)
			break;
		if (strncmp(row.title, APP_DISPLAY_NAME " - ", sizeof(APP_DISPLAY_NAME " - ") - 1))
			return FALSE;
		strncpy(titles[count], row.title + sizeof(APP_DISPLAY_NAME " - ") - 1, sizeof(titles[count]) - 1);
		titles[count][sizeof(titles[count]) - 1] = '\0';
		strcpy(previous, row.title);
	}
	/* The row fixtures fit in the visible list and always have an empty row. */
	if (count == sizeof(titles) / sizeof(titles[0]))
	{
		printf("FAIL: %s exceeded the visible row limit\n", stage);
		return FALSE;
	}
	FILE *trace = fopen("LauncherTest:rows.tsv", "a");
	if (!trace)
		return FALSE;
	fprintf(trace, "%s\t%d\t%d\t%d", stage, genre, chipset, count);
	for (int i = 0; i < count; i++)
		fprintf(trace, "\t%s", titles[i]);
	fputc('\n', trace);
	return fclose(trace) == 0;
}

static BOOL moveGuideInDepth(struct Screen *screen, const char *title, BOOL front)
{
	ULONG lock = LockIBase(0);
	struct Window *guide = screen->FirstWindow;
	while (guide && (!guide->Title || strcmp(guide->Title, title)))
		guide = guide->NextWindow;
	UnlockIBase(lock);
	if (!guide)
		return FALSE;
	if (front)
		WindowToFront(guide);
	else
		WindowToBack(guide);
	Delay(10);
	return TRUE;
}

static BOOL exercisePackagedGuide(struct IOStdReq *io, struct Screen *screen, const struct WindowState *parent)
{
	if (!press(io, IECLASS_RAWKEY, 0x5f, FALSE) || !press(io, IECLASS_RAWKEY, 0x5f, TRUE))
		return FALSE;
	struct WindowState guide;
	for (int attempt = 0; attempt < 75; attempt++)
	{
		if (snapshotWindow(screen, &guide, APP_DISPLAY_NAME " documentation") ||
		    snapshotWindow(screen, &guide, APP_FILE_STEM ".guide"))
		{
			puts("PASS: Help opened the packaged guide");
			if (parent &&
			    (!moveGuideInDepth(screen, guide.title, FALSE) ||
			     !doubleClick(io, screen, parent->left + parent->width / 3,
			      nativeFirstRowY(parent)) ||
			     !press(io, IECLASS_RAWKEY, 0x4d, FALSE) ||
			     !press(io, IECLASS_RAWKEY, 0x4d, TRUE) ||
			     !moveGuideInDepth(screen, guide.title, TRUE)))
				return FALSE;
			if (!click(io, screen, guide.left + 6, guide.top + guide.borderTop / 2))
				return FALSE;
			Delay(35);
			struct WindowState state;
			if (snapshotWindow(screen, &state, guide.title))
			{
				puts("FAIL: the guide did not close");
				return FALSE;
			}
			if (parent)
			{
				FILE *launch = fopen("LauncherTest:launch.log", "r");
				if (launch)
				{
					fclose(launch);
					puts("FAIL: guide close replayed a queued parent launch");
					return FALSE;
				}
				if (!expectStableTitle(screen, APP_DISPLAY_NAME))
				{
					puts("FAIL: guide close replayed a queued parent selection");
					return FALSE;
				}
				puts("PASS: the guide blocked parent clicks and keyboard navigation");
			}
			return TRUE;
		}
		Delay(4);
	}
	ULONG lock = LockIBase(0);
	puts("FAIL: Help did not open the packaged guide. Guest windows:");
	for (const struct Window *window = screen->FirstWindow; window; window = window->NextWindow)
		if (window->Title)
			puts(window->Title);
	UnlockIBase(lock);
	return FALSE;
}

static BOOL appTaskRunning(const struct WindowState *state)
{
	Forbid();
	BOOL running = FindTask(state->ownerName) == state->owner;
	Permit();
	return running;
}

static BOOL exerciseAbout(struct IOStdReq *io, struct Screen *screen);

enum { HIGHLIGHT_BAND_WIDTH = 8, HIGHLIGHT_BAND_HEIGHT = 3 };

struct HighlightPens { LONG row, control; };

static LONG readHighlightBand(struct RastPort *raster, WORD x, WORD y)
{
	LONG pen = ReadPixel(raster, x, y);
	if (pen < 0)
		return -1;
	for (WORD dy = 0; dy < HIGHLIGHT_BAND_HEIGHT; dy++)
		for (WORD dx = 0; dx < HIGHLIGHT_BAND_WIDTH; dx++)
			if (ReadPixel(raster, x + dx, y + dy) != pen)
				return -1;
	return pen;
}

static struct HighlightPens readHighlightPens(struct Screen *screen, WORD x, WORD rowY, WORD controlY)
{
	WaitBlit();
	struct HighlightPens pens = {
		readHighlightBand(&screen->RastPort, x, rowY),
		readHighlightBand(&screen->RastPort, x, controlY)
	};
	return pens;
}

static BOOL checkGameHighlight(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *state, WORD gameX, WORD firstRow)
{
	struct NativeGeometry geometry;
	if (!readNativeGeometry(state, &geometry) || geometry.yearWidth <= 0 || geometry.playersWidth <= 0)
	{
		puts("FAIL: could not locate the Title column for the highlight check");
		return FALSE;
	}
	/* Leave room for the ListBrowser scrollbar, dividers and cell padding. */
	int listLeft = state->left + geometry.listLeft;
	int bandX = listLeft + geometry.listWidth - geometry.yearWidth - geometry.playersWidth - 40;
	int rowY = firstRow - 1;
	int controlY = rowY + 2 * nativeRowHeight(state);
	struct IntuiText longestTitle = { .ITextFont = screen->Font, .IText = (UBYTE *)"Alpha Mission" };
	/* Both sampled rows must have blank space past the longest fixture title. */
	if (bandX < listLeft + 16 + IntuiTextLength(&longestTitle) || bandX < 0 ||
	    bandX + HIGHLIGHT_BAND_WIDTH > screen->Width ||
	    rowY < state->top + geometry.listTop || rowY < 0 ||
	    controlY + HIGHLIGHT_BAND_HEIGHT > state->top + geometry.listTop + geometry.listHeight ||
	    controlY + HIGHLIGHT_BAND_HEIGHT > screen->Height)
	{
		puts("FAIL: fixture rows have no text-free highlight band inside the Title column");
		return FALSE;
	}
	WORD titleX = state->left + state->width / 2;
	WORD titleY = state->top + state->borderTop / 2;
	if (!movePointer(io, screen, titleX, titleY))
		return FALSE;
	Delay(10);
	struct HighlightPens background = readHighlightPens(screen, bandX, rowY, controlY);
	if (!click(io, screen, gameX, firstRow) || !expectTitle(screen, APP_DISPLAY_NAME " - Alpha Mission") ||
	    !movePointer(io, screen, titleX, titleY))
		return FALSE;
	Delay(10);
	struct HighlightPens selected = readHighlightPens(screen, bandX, rowY, controlY);
	if (!click(io, screen, nativeSearchX(state), nativeSearchY(state)) ||
	    !movePointer(io, screen, titleX, titleY))
		return FALSE;
	Delay(10);
	struct HighlightPens unfocused = readHighlightPens(screen, bandX, rowY, controlY);
	if (background.control < 0 || background.control != selected.control || background.control != unfocused.control)
	{
		puts("FAIL: the unselected control row changed during the highlight check");
		return FALSE;
	}
	if (background.row < 0 || selected.row < 0 || unfocused.row < 0 ||
	    background.row == selected.row || background.row == unfocused.row)
	{
		puts("FAIL: the selected game row did not stay highlighted after focus moved");
		return FALSE;
	}
	puts("PASS: the selected game row stayed highlighted after focus moved");
	return TRUE;
}

static BOOL captureLayout(const char *path)
{
	BPTR helper = Lock("LauncherTest:snapshot-frame", ACCESS_READ);
	if (!helper)
		return TRUE;
	UnLock(helper);
	char command[96];
	snprintf(command, sizeof(command), "LauncherTest:snapshot-frame %s", path);
	return SystemTags(command, TAG_DONE) == 0;
}

#include "saved-list-input.h"
#include "smoke-list-input.h"

static BOOL pickFirstMenuItem(struct IOStdReq *io, struct Screen *screen,
	const char *menuTitle, const char *itemLabel, char shortcut);
static BOOL pickMenuItemAt(struct IOStdReq *io, struct Screen *screen, const char *menuTitle,
	ULONG itemIndex, const char *itemLabel, char shortcut);

static BOOL expectMainMenus(struct Screen *screen, const struct NativeGeometry *geometry, BOOL hidden)
{
	static const struct {
		const char *label;
		const char *key;
	} entries[][9] = {
		{ { APP_DISPLAY_NAME }, { "About " APP_DISPLAY_NAME "...", GL_SHORTCUT_ABOUT }, { "Open Guide" },
		  { "Settings...", GL_SHORTCUT_SETTINGS }, { "Quit", GL_SHORTCUT_QUIT } },
		{ { "Game" }, { "Play" }, { "Edit Game Information...", GL_SHORTCUT_EDIT_INFO },
		  { "Launch Options...", GL_SHORTCUT_LAUNCH_OPTIONS }, { "Open Game Drawer", GL_SHORTCUT_OPEN_DRAWER } },
		{ { "Library" }, { legacyScanMenuLabel, GL_SHORTCUT_SCAN },
		  { "Scan Drawers...", "E" }, { "Add Game...", GL_SHORTCUT_ADD_GAME } },
		{ { "View" }, { "Show Details" }, { "Hidden Games Only", GL_SHORTCUT_HIDDEN_ONLY } },
	};
	BOOL viewMenu = geometry->detailsX == 0;
	BOOL scanDialog = hasScanDialog(screen);
	ULONG lock = LockIBase(0);
	const struct Window *window = IntuitionBase->ActiveWindow;
	const struct Menu *menu = window && window->WScreen == screen ? window->MenuStrip : NULL;
	BOOL matches = TRUE;
	for (size_t group = 0; matches && group < (viewMenu ? 4 : 3); group++)
	{
		if (!menu || strcmp(menu->MenuName, entries[group][0].label))
		{
			printf("FAIL: menu heading %lu expected '%s', got '%s'\n",
				(unsigned long)group, entries[group][0].label, menu ? menu->MenuName : "<none>");
			matches = FALSE;
			break;
		}
		const struct MenuItem *item = menu->FirstItem;
		for (size_t i = 1; matches && i < sizeof(entries[0]) / sizeof(entries[0][0]); i++)
		{
			const char *label = entries[group][i].label;
			const char *key = entries[group][i].key;
			if (scanDialog && group == 0 && i == 2)
			{
				label = "Settings...";
				key = GL_SHORTCUT_SETTINGS;
			}
			else if (scanDialog && group == 0 && i == 3)
			{
				label = "Open Guide";
				key = NULL;
			}
			if (scanDialog && group == 0 && i == 1)
				label = "About...";
			else if (scanDialog && group == 1 && i == 2)
				label = "Edit Information...";
			else if (scanDialog && group == 1 && i == 4)
				label = "Open Drawer";
			else if (scanDialog && group == 2)
			{
				if (i == 1)
					label = scanDialogMenuLabel;
				else if (i == 2)
				{
					label = "Add Standalone Game...";
					key = GL_SHORTCUT_ADD_GAME;
				}
				else if (i == 3)
				{
					label = "Remove Standalone Game...";
					key = NULL;
				}
				else if (i == 4 || i == 6)
				{
					matches = item && item->ItemFill && !(item->Flags & (ITEMTEXT | COMMSEQ | ITEMENABLED));
					if (!matches)
					{
						printf("FAIL: expected a separator at Library item %lu\n", (unsigned long)i);
						break;
					}
					item = item->NextItem;
					continue;
				}
				else if (i == 5)
				{
					label = "Import WHDLoad Database...";
					key = NULL;
				}
				else if (i == 7)
				{
					label = "Back Up My Game Data...";
					key = NULL;
				}
				else if (i == 8)
				{
					label = "Restore My Game Data...";
					key = NULL;
				}
				else
					break;
			}
			else if (scanDialog && group == 3 && i == 2)
				label = "Show Only Games Marked Hidden";
			else if (!viewMenu && group == 2 && i == 4)
			{
				label = "Show Hidden Games Only";
				key = GL_SHORTCUT_HIDDEN_ONLY;
			}
			if (!label)
				break;
			UWORD mask = ITEMTEXT | COMMSEQ;
			UWORD flags = ITEMTEXT | (key ? COMMSEQ : 0);
			if (scanDialog && group == 2 && i == 3)
			{
				mask |= ITEMENABLED;
				/* The core fixture selects a scanned game, so removal must be disabled. */
			}
			if (scanDialog && group == 2 && i >= 4)
			{
				mask |= ITEMENABLED;
				flags |= ITEMENABLED;
			}
			if (viewMenu)
			{
				mask |= CHECKIT | MENUTOGGLE | CHECKED;
				if (group == 3)
					flags |= CHECKIT | MENUTOGGLE | ((i == 1 ? geometry->detailsShown : hidden) ? CHECKED : 0);
			}
			matches = item && (item->Flags & mask) == flags && item->ItemFill &&
				(!key || toupper((unsigned char)item->Command) == key[0]) &&
				!strcmp(((const struct IntuiText *)item->ItemFill)->IText, label);
			if (!matches)
				printf("FAIL: menu %s item %lu expected '%s' key '%s', got '%s' key '%c' flags %04lx expected %04lx\n",
					menu->MenuName, (unsigned long)i, label, key ? key : "",
					item && (item->Flags & ITEMTEXT) && item->ItemFill ?
						((const struct IntuiText *)item->ItemFill)->IText : "<no text>",
					item ? item->Command : 0, (unsigned long)(item ? item->Flags : 0), (unsigned long)flags);
			if (matches)
				item = item->NextItem;
		}
		matches = matches && !item;
		menu = menu->NextMenu;
	}
	UnlockIBase(lock);
	matches = matches && !menu;
	puts(matches ? "PASS: main menus have the expected commands, shortcuts and checkmarks" :
		"FAIL: main menu headings, commands, shortcuts or checkmarks differ");
	return matches;
}

static BOOL waitForDetailsState(struct Screen *screen, const struct WindowState *window,
	int shown, struct NativeGeometry *geometry)
{
	for (int retry = 0; retry < 50; retry++)
	{
		struct WindowState current;
		/* Showing Details can widen a window at its minimum size. */
		if (snapshot(screen, &current) && readNativeGeometry(&current, geometry) &&
		    geometry->detailsShown == shown)
			return TRUE;
		Delay(2);
	}
	printf("FAIL: details toggle at %d,%d did not set pane state to %d (observed %d)\n",
		window->left + geometry->detailsX, window->top + geometry->detailsY, shown, geometry->detailsShown);
	return FALSE;
}

static BOOL expectStandaloneRemovalEnabled(struct Screen *screen)
{
	ULONG lock = LockIBase(0);
	const struct Window *window = IntuitionBase->ActiveWindow;
	const struct MenuItem *item = window && window->WScreen == screen ?
		ItemAddress(window->MenuStrip, FULLMENUNUM(2, 2, NOSUB)) : NULL;
	BOOL enabled = item && (item->Flags & ITEMENABLED);
	UnlockIBase(lock);
	puts(enabled ? "PASS: Remove Standalone Game is enabled for the selected standalone record" :
		"FAIL: Remove Standalone Game stayed disabled for the selected standalone record");
	return enabled;
}

static BOOL expectGameCommands(struct Screen *screen, BOOL enabled)
{
	ULONG lock = LockIBase(0);
	const struct Window *window = IntuitionBase->ActiveWindow;
	BOOL matches = window && window->WScreen == screen;
	for (UWORD index = 0; matches && index < 4; index++)
	{
		const struct MenuItem *item = ItemAddress(window->MenuStrip, FULLMENUNUM(1, index, NOSUB));
		matches = item && ((item->Flags & ITEMENABLED) != 0) == enabled;
	}
	UnlockIBase(lock);
	if (!matches)
		printf("FAIL: expected all four Game commands %s\n", enabled ? "enabled" : "disabled");
	return matches;
}

/* Intuition toggles a picked MENUTOGGLE item's checkmark before the app reads the pick. */
static int detailsMenuChecked(struct Screen *screen)
{
	ULONG lock = LockIBase(0);
	const struct Window *window = IntuitionBase->ActiveWindow;
	const struct Menu *menu = window && window->WScreen == screen ? window->MenuStrip : NULL;
	while (menu && strcmp(menu->MenuName, "View"))
		menu = menu->NextMenu;
	int checked = menu && menu->FirstItem ? (menu->FirstItem->Flags & CHECKED) != 0 : -1;
	UnlockIBase(lock);
	return checked;
}

static BOOL exerciseFooterDetails(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *window, const struct NativeGeometry *opened)
{
	if (opened->detailsX == 0)
	{
		struct NativeGeometry current = *opened;
		for (int i = 0; i < 2; i++)
		{
			WORD listHeight = current.listHeight;
			/* Like a real menu drag, the pointer moves to the item with the right button held. */
			if (!pickMenuItemAt(io, screen, "View", 0, "Show Details", 0))
				return FALSE;
			if (!waitForDetailsState(screen, window, !current.detailsShown, &current))
			{
				printf("Details diagnostic: toggle %d, menu checkmark %d\n", i, detailsMenuChecked(screen));
				return FALSE;
			}
			if (!expectMainMenus(screen, &current, FALSE))
				return FALSE;
			if (current.detailsShown ? current.listHeight >= listHeight : current.listHeight <= listHeight)
			{
				puts("FAIL: toggling Details did not reflow the game list");
				return FALSE;
			}
		}
		puts("PASS: View > Show Details reflowed the game list");
		return TRUE;
	}
	if (opened->detailsShown < 0 || opened->detailsX <= 0 || opened->detailsX >= opened->launchX ||
	    abs(opened->detailsY - opened->launchY) > 1)
	{
		puts("FAIL: the details toggle was not immediately left of Play in the footer");
		return FALSE;
	}
	WORD x = window->left + opened->detailsX;
	WORD y = window->top + opened->detailsY;
	struct NativeGeometry current = *opened;
	for (int i = 0; i < 2; i++)
	{
		const struct NativeGeometry before = current;
		if (!movePointer(io, screen, x, y))
			return FALSE;
		Delay(2);
		if (!press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, FALSE))
			return FALSE;
		Delay(2);
		if (!press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE) ||
		    !waitForDetailsState(screen, window, !before.detailsShown, &current))
			return FALSE;
		if (current.detailsX != opened->detailsX || current.detailsY != opened->detailsY ||
		    (current.detailsShown ? current.listHeight >= before.listHeight :
		     current.listHeight <= before.listHeight))
		{
			puts("FAIL: toggling details moved the footer or did not give space to the game list");
			return FALSE;
		}
	}
	puts("PASS: footer toggle hid and reopened details without moving or losing game list space");
	return TRUE;
}

static BOOL exerciseWindow(struct IOStdReq *io, struct Screen *screen, const char *mode, const char *recoveryPath)
{
	struct WindowState state;
	BOOL visible = FALSE;
	for (int retry = 0; ; retry++)
	{
		/* A loading requester may follow the first visible frame. */
		BOOL found = snapshot(screen, &state);
		if (visible && found && !state.requesting)
			break;
		visible = found;
		if (retry == 150)
		{
			puts("FAIL: launcher window did not become ready");
			return FALSE;
		}
		Delay(5);
	}

	BOOL workbenchStart = !strcmp(mode, "package-empty-workbench");
	if (workbenchStart || !strcmp(mode, "package-empty"))
	{
		if (!checkLaunchMode(screen, &state, workbenchStart))
			return FALSE;
		if (workbenchStart && (!state.ownerName[0] || !appTaskRunning(&state)))
		{
			puts("FAIL: could not identify the packaged Workbench task");
			return FALSE;
		}
		Delay(25);
		struct WindowState error;
		if (!click(io, screen, state.left + state.width / 2, state.top + state.height / 2) ||
		    !press(io, IECLASS_RAWKEY, 0x44, FALSE) || !press(io, IECLASS_RAWKEY, 0x44, TRUE) ||
		    !expectStableTitle(screen, APP_DISPLAY_NAME) || snapshotWindow(screen, &error, APP_DISPLAY_NAME " Error") ||
		    !exerciseAbout(io, screen) || !exercisePackagedGuide(io, screen, NULL) ||
		    !pressWindowMenuKey(io, screen, &state, KEY_QUIT))
			return FALSE;
		Delay(20);
		for (int retry = 0; workbenchStart && appTaskRunning(&state); retry++)
		{
			if (retry == 100)
			{
				puts("FAIL: launcher's Workbench task did not exit after Quit");
				return FALSE;
			}
			Delay(5);
		}
		struct WindowState current;
		if (snapshot(screen, &current))
		{
			puts("FAIL: packaged launcher still has an open window after Quit");
			return FALSE;
		}
		printf("PASS: the package opened from %s with an empty game list\n",
		       workbenchStart ? "Workbench" : "Shell");
		if (workbenchStart)
			puts("PASS: launcher's Workbench task exited after Quit");
		return TRUE;
	}

	/* The new window can become visible before the observer reaches the playable list. */
	if (!waitForNativeList(screen, &state))
		return FALSE;
	if (recoveryPath && (!smokeStagingAbsent() || !captureSmokeList(recoveryPath, "startup", 0)))
	{
		puts("FAIL: startup did not recover the library and remove staging before input");
		return FALSE;
	}
	if (!nativeLayoutCalibrated(&state))
	{
		printf("FAIL: guest calibration mismatch: %dx%d, font height %d\n",
		       state.width, state.height, state.fontHeight);
		return FALSE;
	}

	WORD x = nativeGameX(&state);
	WORD searchY = nativeSearchY(&state);
	WORD firstRow = nativeFirstRowY(&state);
	WORD rowHeight = nativeRowHeight(&state);
	if (!click(io, screen, x, state.top + state.borderTop / 2))
		return FALSE;
	Delay(5);
	BOOL checkGameCommands = !mode[0] && hasScanDialog(screen);
	if (checkGameCommands && !expectGameCommands(screen, FALSE))
		return FALSE;

	if (!strcmp(mode, "sort"))
		return exerciseSort(io, screen, &state, firstRow, rowHeight);
	if (!strcmp(mode, "favourites"))
		return exerciseFavourites(io, screen, &state, firstRow, rowHeight);
	if (!strcmp(mode, "play-history"))
		return exercisePlayHistory(io, screen, &state, rowHeight);
	if (!strcmp(mode, "hidden"))
	{
		if (!click(io, screen, x, state.top + state.borderTop / 2))
			return FALSE;
		Delay(10);
		if (!pressMenuKey(io, 0x25))
			return FALSE;
		Delay(10);
		if (!click(io, screen, x, firstRow) || !expectTitle(screen, APP_DISPLAY_NAME " - Dune Hidden") ||
		    !click(io, screen, x, firstRow + rowHeight) || !expectStableTitle(screen, APP_DISPLAY_NAME " - Dune Hidden") ||
		    !pressMenuKey(io, 0x25) || !expectTitle(screen, APP_DISPLAY_NAME) ||
		    !click(io, screen, x, firstRow) || !expectTitle(screen, APP_DISPLAY_NAME " - Alpha Mission"))
			return FALSE;
		puts("PASS: hidden-only view excluded deleted games and restored the normal list");
		if (!pressMenuKey(io, 0x10))
			return FALSE;
		Delay(20);
		return !snapshot(screen, &state);
	}
	if (!strcmp(mode, "keyboard"))
	{
		static const UWORD keys[] = { 0x4d, 0x4e, 0x4f, 0x4d, 0x4d, 0x4c };
		static const char *titles[] = { "Alpha Mission", "Dune II", "Alpha Mission",
			"Dune II", "Dune [1]", "Dune II" };
		for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++)
		{
			char expected[64];
			snprintf(expected, sizeof(expected), APP_DISPLAY_NAME " - %s", titles[i]);
			if (!press(io, IECLASS_RAWKEY, keys[i], FALSE) || !press(io, IECLASS_RAWKEY, keys[i], TRUE) ||
			    !expectTitle(screen, expected))
				return FALSE;
		}
		puts("PASS: cursor keys navigated the list and jumped between initial letters");
		if (!pressMenuKey(io, 0x10))
			return FALSE;
		Delay(20);
		return !snapshot(screen, &state);
	}
	if (!(mode[0] ? click(io, screen, x, firstRow) && expectTitle(screen, APP_DISPLAY_NAME " - Alpha Mission") :
	      checkGameHighlight(io, screen, &state, x, firstRow)))
		return FALSE;
	if (!click(io, screen, x, firstRow + rowHeight) || !expectTitle(screen, APP_DISPLAY_NAME " - Dune II") ||
	    !click(io, screen, x, firstRow + 2 * rowHeight) || !expectTitle(screen, APP_DISPLAY_NAME " - Dune [1]"))
	{
		printf("Selection probe coordinates %d,%d, row height %d\n", x, firstRow, rowHeight);
		captureLayout("LauncherTest:failed-selection.ppm");
		return FALSE;
	}
	puts("PASS: loaded the saved game list");
	if (!mode[0] && !captureLayout("LauncherTest:launcher-wide.ppm"))
		return FALSE;
	struct NativeGeometry menus = { 0 };
	if (!mode[0] && (!readNativeGeometry(&state, &menus) ||
	    !expectMainMenus(screen, &menus, FALSE)))
		return FALSE;
	if (checkGameCommands && !expectGameCommands(screen, TRUE))
		return FALSE;

	if (!strcmp(mode, "scan"))
	{
		if (!recoveryPath)
		{
			if (!selectRepository(io, screen, &state, SCAN_CANCEL) ||
			    !expectStableTitle(screen, APP_DISPLAY_NAME " - Dune [1]") ||
			    !click(io, screen, x, firstRow + 3 * rowHeight) ||
			    !expectStableTitle(screen, APP_DISPLAY_NAME " - Dune [1]"))
				return FALSE;
			puts("PASS: cancelling the requester left the saved list unchanged");
		}
		for (int scans = 0; scans < (recoveryPath ? 1 : 2); scans++)
		{
			BOOL started = recoveryPath ? scanRepositoriesExpectSuccess(io, screen, &state) :
				selectRepository(io, screen, &state, scans ? SCAN_REPEAT : SCAN_ADD);
			if (!started || !expectTitle(screen, APP_DISPLAY_NAME) ||
			    !click(io, screen, x, firstRow + 4 * rowHeight) ||
			    !expectStableTitle(screen, APP_DISPLAY_NAME) ||
			    !click(io, screen, x, firstRow + 3 * rowHeight) ||
			    !expectTitle(screen, APP_DISPLAY_NAME " - Fixture Game"))
				return FALSE;
		}
		puts(recoveryPath ? "PASS: scanned the configured games drawer once with no duplicate or .info row" :
		     "PASS: selected and scanned the games drawer twice with no duplicate or .info row");
		if (recoveryPath)
			return captureSmokeList(recoveryPath, "scan-save", 1) && exitWorkflow(io, screen);
	}

	if (!searchForDune(io, screen, nativeSearchX(&state), searchY) ||
	    !click(io, screen, x, firstRow + 2 * rowHeight) ||
	    !expectStableTitle(screen, APP_DISPLAY_NAME) ||
	    (checkGameCommands && !expectGameCommands(screen, FALSE)))
		return FALSE;
	puts("PASS: hidden and deleted entries excluded");
	if (!click(io, screen, x, firstRow) || !expectTitle(screen, APP_DISPLAY_NAME " - Dune II") ||
	    !click(io, screen, x, firstRow + rowHeight) || !expectTitle(screen, APP_DISPLAY_NAME " - Dune [1]") ||
	    (checkGameCommands && !expectGameCommands(screen, TRUE)))
		return FALSE;
	puts("PASS: search matched the two visible Dune entries and selection identified each title");
	if (checkGameCommands)
		puts("PASS: Game commands followed selection and search cleared them when no game was selected");

	if (!mode[0])
	{
		/* Leave "Dune i" pending while the applied "Dune" still selects Dune [1]. */
		if (!click(io, screen, nativeSearchX(&state), searchY))
			return FALSE;
		Delay(5);
		if (!press(io, IECLASS_RAWKEY, 0x40, FALSE) || !press(io, IECLASS_RAWKEY, 0x40, TRUE) ||
		    !press(io, IECLASS_RAWKEY, 0x17, FALSE) || !press(io, IECLASS_RAWKEY, 0x17, TRUE))
			return FALSE;
		Delay(10);
	}
	WORD sizeX = state.left + state.width - 5;
	WORD sizeY = state.top + state.height - state.borderBottom / 2;
	WORD shrink = state.width - state.minWidth;
	if (shrink < 50)
		shrink = 50;
	if (!movePointer(io, screen, sizeX, sizeY) ||
	    !press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, FALSE) ||
	    !positionPointer(io, screen, sizeX - shrink, sizeY - 28, IEQUALIFIER_LEFTBUTTON))
		return FALSE;
	Delay(10);
	if (!press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE))
		return FALSE;
	Delay(10);
	struct WindowState resized;
	if (!snapshot(screen, &resized) || resized.width >= state.width || resized.height >= state.height)
	{
		puts("FAIL: dragging the size gadget did not resize the window");
		return FALSE;
	}
	struct NativeGeometry compact;
	if (!mode[0] && !captureLayout("LauncherTest:launcher-compact.ppm"))
		return FALSE;
	if (!settledNativeGeometry(screen, &resized, &compact) || !compact.compact ||
	    compact.searchWidth < compact.listWidth / 2 ||
	    compact.searchTop + compact.searchHeight > compact.groupTop ||
	    compact.groupTop + compact.groupHeight > compact.listTop)
	{
		puts("FAIL: compact search, filters and list did not occupy separate rows");
		return FALSE;
	}
	if (!expectStableTitle(screen, APP_DISPLAY_NAME " - Dune [1]"))
		return FALSE;
	puts("PASS: resizing preserved the selected search result");
	if (!mode[0])
	{
		/* Without clicking the field, complete and submit "Dune ii". */
		if (!press(io, IECLASS_RAWKEY, 0x17, FALSE) || !press(io, IECLASS_RAWKEY, 0x17, TRUE) ||
		    !press(io, IECLASS_RAWKEY, KEY_RETURN, FALSE) || !press(io, IECLASS_RAWKEY, KEY_RETURN, TRUE) ||
		    !expectTitle(screen, APP_DISPLAY_NAME) ||
		    !click(io, screen, nativeGameX(&resized), nativeFirstRowY(&resized)) ||
		    !expectTitle(screen, APP_DISPLAY_NAME " - Dune II"))
		{
			puts("FAIL: the size-gadget drag did not preserve the active search and pending query");
			return FALSE;
		}
		puts("PASS: typing and submitting the pending query worked after the real size-gadget drag");
		if (!exerciseFooterDetails(io, screen, &resized, &compact) ||
		    !expectStableTitle(screen, APP_DISPLAY_NAME " - Dune II"))
			return FALSE;
	}

	BOOL closeGadget = !strcmp(mode, "close");
	const char *action = closeGadget ? "Close gadget" : "Quit";
	if (!(closeGadget ? click(io, screen, resized.left + 8, resized.top + resized.borderTop / 2) :
	      pressWindowMenuKey(io, screen, &resized, KEY_QUIT)))
		return FALSE;
	for (int retry = 0; retry < 25; retry++)
	{
		if (!snapshot(screen, &state))
		{
			printf("PASS: %s closed the window\n", action);
			return TRUE;
		}
		Delay(4);
	}
	printf("FAIL: %s left the window open\n", action);
	return FALSE;
}

#include "settings-input.h"
#include "game-edit-input.h"
#include "choice-input.h"
#include "repositories-input.h"
#ifdef SMOKE_SCAN_OUTCOMES
#include "scan-outcomes-input.h"
#endif

static BOOL scanFixtureRepository(struct IOStdReq *io, struct Screen *screen, enum ScanStep step)
{
	static const char rows[] = "LauncherTest:Repository With Spaces\n";
	struct RepositoryState state;
	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, &state, step == SCAN_REPEAT ? rows : "", -1, FALSE,
	                           step == SCAN_REPEAT ? "reopen saved location" : "open empty scan dialog"))
		return FALSE;
	if (step == SCAN_CANCEL)
		return clickRepositoryControl(io, screen, &state, RP_CANCEL) &&
		       waitForGameEditClose(screen, repositoriesTitle);
	if (step == SCAN_ADD &&
	    (!typeRepositoryPath(io, screen, &state, "LauncherTest:Repository With Spaces") ||
	     !expectRepositoryState(screen, &state, rows, -1, TRUE, "add first scan location")))
		return FALSE;
	return waitForScanDialog(screen) && pressScanDefault(io) &&
	       dismissScanSuccess(io, screen, TRUE, 600) &&
	       waitForGameEditClose(screen, repositoriesTitle);
}

#include "preview-input.h"
#include "search-input.h"
#include "skipped-rows-input.h"

static BOOL exitWorkflow(struct IOStdReq *io, struct Screen *screen)
{
	if (!pressMenuKey(io, 0x10))
		return FALSE;
	struct WindowState state;
	/* On a stock 68000, releasing a large ListBrowser can take several seconds. */
	for (unsigned int attempt = 0; attempt < 150; attempt++)
	{
		Delay(4);
		if (!snapshot(screen, &state))
			return TRUE;
	}
	puts("FAIL: launcher window stayed open after Quit");
	return FALSE;
}

static BOOL exerciseEditedList(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState state;
	if (!waitForNativeList(screen, &state) || !waitForGameEditMain(screen, &state, APP_DISPLAY_NAME))
		return FALSE;
	WORD x = nativeGameX(&state);
	WORD y = nativeFirstRowY(&state);
	if (!click(io, screen, x, y) || !waitForGameEditMain(screen, &state, APP_DISPLAY_NAME " - added") ||
	    !click(io, screen, x, y + nativeRowHeight(&state)) ||
	    !waitForGameEditMain(screen, &state, APP_DISPLAY_NAME " - renamed") ||
	    !pressMenuKey(io, 0x25) || !waitForGameEditMain(screen, &state, APP_DISPLAY_NAME) ||
	    !click(io, screen, x, y) || !waitForGameEditMain(screen, &state, APP_DISPLAY_NAME " - edited"))
		return FALSE;
	int positions[GE_INFO_COUNT][2];
	static const char *const persisted[] = {
		"edited", "143", "Updated Studio", "Fixture Developer", "1995", "3", "3"
	};
	if (!openGameInformationProbe(io, screen, positions) || !expectGameInformationValues(persisted))
		return FALSE;
	puts("PASS: restart reopened all seven saved information fields");
	if (!replaceGameEditField(io, screen, positions, GE_INFO_TITLE, "edited", "") ||
	    !chooseNestedGenre(io, screen, positions, GE_INFO_GENRE, 0, TRUE) ||
	    !replaceGameEditField(io, screen, positions, GE_INFO_PUBLISHER, "Updated Studio", "") ||
	    !replaceGameEditField(io, screen, positions, GE_INFO_DEVELOPER, "Fixture Developer", "") ||
	    !replaceGameEditField(io, screen, positions, GE_INFO_YEAR, "1995", "") ||
	    !chooseGameInfoOption(io, screen, positions, GE_INFO_PLAYERS, 3, 0) ||
	    !chooseGameInfoOption(io, screen, positions, GE_INFO_CHIPSET, 3, 0) ||
	    !clickGameEditControl(io, screen, positions, GE_INFO_SAVE) ||
	    !waitForGameEditClose(screen, editInfoTitle) ||
	    !captureSmokeList(SMOKE_LIST_DRAWER CSV_LIST_NAME, "clear-save", 1) ||
	    !waitForGameEditMain(screen, &state, APP_DISPLAY_NAME " - alpha"))
		return FALSE;
	puts("PASS: clearing all editable fields restored the discovered title and removed optional values");
	return pressMenuKey(io, KEY_QUIT) && waitForGameEditClose(screen, NULL);
}

static BOOL exerciseHiddenView(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState state;
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !snapshot(screen, &state))
		return FALSE;
	Delay(50);
	if (!click(io, screen, state.left + state.width / 2, state.top + state.borderTop / 2))
		return FALSE;
	struct NativeGeometry geometry;
	BOOL viewMenu = readNativeGeometry(&state, &geometry) && geometry.detailsX == 0;
	const char *stages[] = { "hidden", "restored" };
	for (unsigned i = 0; i < sizeof(stages) / sizeof(stages[0]); i++)
	{
		if (!pressMenuKey(io, 0x25))
			return FALSE;
		Delay(30);
		if (!recordRows(io, screen, &state, stages[i], 0, 0) ||
		    (viewMenu && !expectMainMenus(screen, &geometry, i == 0)))
			return FALSE;
	}
	return exitWorkflow(io, screen);
}

static BOOL dismissOfflineRepositoryWarning(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState error;
	for (int attempt = 0; !snapshotWindow(screen, &error, APP_DISPLAY_NAME " Error"); attempt++)
	{
		if (attempt == 100)
		{
			puts("FAIL: scan did not report the inaccessible saved repository");
			return FALSE;
		}
		Delay(5);
	}
	return click(io, screen, error.left + error.width / 2, error.top + error.height - error.borderBottom - 8) &&
		waitForGameEditClose(screen, APP_DISPLAY_NAME " Error");
}

static BOOL dismissOfflineRepository(struct IOStdReq *io, struct Screen *screen)
{
	BOOL dialog = hasScanDialog(screen);
	return pressMenuKey(io, KEY_SCAN) &&
	       (!dialog || (waitForScanDialog(screen) && pressScanDefault(io))) &&
	       dismissOfflineRepositoryWarning(io, screen);
}

static BOOL exerciseSavedRepositories(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState main;
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !waitForGameEditMain(screen, &main, APP_DISPLAY_NAME))
		return FALSE;
	BOOL dialog = hasScanDialog(screen);
	const char *label = dialog ? scanDialogMenuLabel : legacyScanMenuLabel;
	if (!pickFirstMenuItem(io, screen, "Library", label, GL_SHORTCUT_SCAN[0]) ||
	    (dialog && (!waitForScanDialog(screen) || !pressScanDefault(io))))
		return FALSE;
	printf("PASS: picked %s from Library\n", label);
	if (!dismissOfflineRepositoryWarning(io, screen) ||
	    !waitForSavedList("Repository Alpha") || !waitForSavedList("Repository Beta"))
		return FALSE;
	puts("PASS: scan reported the missing saved path and saved games from both accessible repositories");
	return exitWorkflow(io, screen);
}

static BOOL exerciseRealTitleCollision(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState main;
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !waitForNativeList(screen, &main) ||
	    !scanRepositoriesExpectSuccess(io, screen, &main) ||
	    !waitForSavedList("Superfrog") || !waitForSavedList("Superfrog Intro"))
	{
		puts("FAIL: the fresh same-drawer scan did not save both embedded Superfrog titles");
		return FALSE;
	}
	puts("PASS: scanned the real Superfrog slave pair without launching either slave");
	return exitWorkflow(io, screen);
}

static const char titleStorageSnapshot[] = "LauncherTest:title-storage.txt";

static BOOL expectRebuiltTitle(const char *expected, ULONG *identity)
{
	for (int attempt = 0; attempt < 75; attempt++)
	{
		FILE *file = fopen(titleStorageSnapshot, "r");
		if (file)
		{
			ULONG game = 0;
			char title[128];
			BOOL read = fscanf(file, "%lx\n", &game) == 1 && fgets(title, sizeof(title), file);
			fclose(file);
			if (read)
			{
				title[strcspn(title, "\r\n")] = '\0';
				if (!game || (*identity && game != *identity) || strcmp(title, expected))
				{
					printf("FAIL: rebuilt node text '%s', expected '%s', same game %d\n",
					       title, expected, !*identity || game == *identity);
					return FALSE;
				}
				*identity = game;
				printf("TITLE_STORAGE %s\n", title);
				return TRUE;
			}
		}
		Delay(4);
	}
	printf("FAIL: no rebuilt node text for '%s'\n", expected);
	return FALSE;
}

static BOOL saveRebuiltTitle(struct IOStdReq *io, struct Screen *screen, const char *before, const char *after)
{
	int controls[GE_COUNT][2];
	return openGameEditProbe(io, screen, 0x17, editInfoTitle, controls) &&
		replaceGameEditField(io, screen, controls, GE_FIRST, before, after) &&
		remove(titleStorageSnapshot) == 0 &&
		clickGameEditControl(io, screen, controls, GE_SAVE) &&
		waitForGameEditClose(screen, editInfoTitle);
}

static BOOL clickDetailsCenter(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *main, const struct NativeGeometry *geometry)
{
	if (!geometry->paneObserved || !geometry->detailsShown ||
	    geometry->paneWidth <= 0 || geometry->paneHeight <= 0)
	{
		puts("FAIL: missing geometry for the visible Details pane");
		return FALSE;
	}
	return click(io, screen, main->left + geometry->paneLeft + geometry->paneWidth / 2,
		main->top + geometry->paneTop + geometry->paneHeight / 2);
}

static BOOL showFixtureDetails(struct IOStdReq *io, struct Screen *screen,
	struct WindowState *main, struct NativeGeometry *geometry)
{
	if (!waitForNativeList(screen, main) || !settledNativeGeometry(screen, main, geometry))
		return FALSE;
	if (!geometry->paneObserved)
	{
		puts("FAIL: missing Details pane geometry from the startup observer");
		return FALSE;
	}
	return geometry->detailsShown ||
		(pickFirstMenuItem(io, screen, "View", "Show Details", 0) &&
		 waitForDetailsState(screen, main, TRUE, geometry));
}

static BOOL expectDetailsCenterInactive(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState main, dialog;
	struct NativeGeometry geometry;
	if (!showFixtureDetails(io, screen, &main, &geometry))
		return FALSE;
	if (geometry.paneWidth > 0 && geometry.paneHeight > 0 &&
	    !clickDetailsCenter(io, screen, &main, &geometry))
		return FALSE;
	Delay(15);
	if (snapshotWindow(screen, &dialog, scanDialogTitle))
	{
		puts("FAIL: clicking Details opened the Scan for Games dialog");
		return FALSE;
	}
	return expectStableTitle(screen, APP_DISPLAY_NAME);
}

static BOOL scanFirstLibrary(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState main;
	struct NativeGeometry geometry;
	if (!expectDetailsCenterInactive(io, screen) || !waitForNativeList(screen, &main) ||
	    !captureLayout("LauncherTest:empty-library-details.ppm") ||
	    !pickFirstMenuItem(io, screen, "View", "Show Details", 0) ||
	    !waitForDetailsState(screen, &main, FALSE, &geometry) ||
	    !pickFirstMenuItem(io, screen, "Library", scanDialogMenuLabel, GL_SHORTCUT_SCAN[0]) ||
	    !waitForScanDialog(screen) || !pressScanDefault(io) ||
	    !dismissOfflineRepositoryWarning(io, screen))
		return FALSE;
	puts("PASS: an empty library has no Details scan button and the Library menu scans with Details hidden");
	return TRUE;
}

static BOOL exerciseTitleStorage(struct IOStdReq *io, struct Screen *screen)
{
	ULONG identity = 0;
	const char *ordinary = "Repository Alpha";
	const char *custom = "Repository Alias";
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !scanFirstLibrary(io, screen) ||
	    !expectRebuiltTitle(ordinary, &identity))
		return FALSE;
	puts("PASS: first scan derived Repository Alpha from the RepositoryAlpha drawer");
	if (!selectGameEditFirstRow(io, screen, APP_DISPLAY_NAME " - Repository Alpha") ||
	    !saveRebuiltTitle(io, screen, ordinary, custom) || !expectRebuiltTitle(custom, &identity))
		return FALSE;
	if (remove(titleStorageSnapshot) != 0 ||
	    !dismissOfflineRepository(io, screen) || !expectRebuiltTitle(custom, &identity))
		return FALSE;
	puts("PASS: rescan kept the manual title on the same game");
	return exitWorkflow(io, screen);
}

static BOOL exerciseTitleStorageReopen(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState main;
	ULONG identity = 0;
	if (!expectDetailsCenterInactive(io, screen) || !waitForNativeList(screen, &main) ||
	    !selectGameEditFirstRow(io, screen, APP_DISPLAY_NAME " - Repository Alias") ||
	    !saveRebuiltTitle(io, screen, "Repository Alias", "") ||
	    !expectRebuiltTitle("Repository Alpha", &identity) ||
	    !selectGameEditFirstRow(io, screen, APP_DISPLAY_NAME " - Repository Alpha") ||
	    !click(io, screen, nativeGameX(&main), nativeFirstRowY(&main) + nativeRowHeight(&main)) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - Repository Beta"))
		return FALSE;
	puts("PASS: manual title survived restart and clearing it exposed the stored drawer title");
	return exitWorkflow(io, screen);
}

static BOOL addFirstStandalone(struct IOStdReq *io, struct Screen *screen, struct WindowState *main)
{
	int controls[GE_COUNT][2];
	return openGameEditProbe(io, screen, 0x20, editAddTitle, controls) &&
	       replaceGameEditField(io, screen, controls, GE_FIRST, "", "added") &&
	       replaceGameEditField(io, screen, controls, GE_SECOND, "", "LauncherTest:" APP_FILE_STEM) &&
	       clickGameEditControl(io, screen, controls, GE_SAVE) &&
	       waitForGameEditClose(screen, editAddTitle) &&
	       waitForGameEditMain(screen, main, APP_DISPLAY_NAME " - added") &&
	       expectStandaloneRemovalEnabled(screen);
}

static BOOL removeAddedStandalone(struct IOStdReq *io, struct Screen *screen, struct WindowState *main)
{
	struct WindowState requester;
	if (!pickMenuItemAt(io, screen, "Library", 2, "Remove Standalone Game...", 0))
		return FALSE;
	BOOL confirmed = FALSE;
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS && !confirmed; attempt++)
	{
		/* The confirmation shares the bare window title but has no menus. */
		confirmed = snapshotWindow(screen, &requester, APP_DISPLAY_NAME) && requester.active &&
			!(requester.inputEvents & IDCMP_MENUPICK);
		if (!confirmed)
			Delay(GAME_EDIT_POLL_TICKS);
	}
	/* Left Amiga+V activates EasyRequest's leftmost Remove gadget. */
	if (!confirmed || !gameEditKey(io, 0x34, IEQUALIFIER_LCOMMAND) ||
	    !waitForGameEditMain(screen, main, APP_DISPLAY_NAME))
	{
		puts("FAIL: the standalone removal confirmation did not return to the list");
		return FALSE;
	}
	FILE *file = fopen("LauncherTest:gameslist.csv", "rb");
	BOOL removed = file && readRepositoryContents(file, "@locations\n@\n");
	if (file)
		fclose(file);
	if (!removed)
		puts("FAIL: the removed standalone game remained in the saved library");
	return removed;
}

static BOOL exerciseFirstStandaloneAdd(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState main;
	struct NativeGeometry geometry;
	if (!showFixtureDetails(io, screen, &main, &geometry) || !addFirstStandalone(io, screen, &main) ||
	    !removeAddedStandalone(io, screen, &main) || !addFirstStandalone(io, screen, &main))
		return FALSE;
	puts("PASS: the removed standalone game left the saved library and its path could be added again");
	const UWORD query[] = { 0x20, 0x22, KEY_RETURN }; /* ad */
	if (!enterSearch(io, screen, nativeSearchX(&main), nativeSearchY(&main),
	    query, sizeof(query) / sizeof(query[0])) || !expectDetailsCenterInactive(io, screen))
		return FALSE;
	puts("PASS: the first standalone addition kept its entered title");
	return exitWorkflow(io, screen);
}

static BOOL exerciseRealRepositories(struct IOStdReq *io, struct Screen *screen, const char *library)
{
	struct WindowState state;
	if (!waitForNativeList(screen, &state) || !expectTitle(screen, APP_DISPLAY_NAME))
		return FALSE;
	/* The matched A600 first scan already takes about 27 guest seconds. */
	if (!scanRepositoriesExpectSuccess(io, screen, &state) ||
	    !captureSmokeListWithin(library, "scan-save", 1, 60))
	{
		puts("FAIL: real scan did not save games from both repositories");
		return FALSE;
	}
	puts("PASS: scan completed the native saved-list replacement");
	return pressMenuKey(io, KEY_QUIT) && waitForGameEditClose(screen, NULL);
}

static BOOL exerciseAbout(struct IOStdReq *io, struct Screen *screen)
{
	static const char title[] = "About " APP_DISPLAY_NAME;
	if (!gameEditKey(io, 0x3a, IEQUALIFIER_RCOMMAND | IEQUALIFIER_LSHIFT))
		return FALSE;
	struct WindowState about;
	for (int retry = 0; !snapshotWindow(screen, &about, title); retry++)
	{
		if (retry == 50)
		{
			puts("FAIL: About did not open its requester");
			return FALSE;
		}
		Delay(4);
	}
	return click(io, screen, about.left + about.width / 2,
		about.top + about.height - about.borderBottom - 8) &&
		waitForGameEditClose(screen, title);
}

static BOOL exerciseDesktopActions(struct IOStdReq *io, struct Screen *screen)
{
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !selectGameEditFirstRow(io, screen, APP_DISPLAY_NAME " - alpha") ||
	    !pressMenuKey(io, 0x22))
		return FALSE;
	struct WindowState drawer;
	for (int retry = 0; !snapshotWindow(screen, &drawer, "edits"); retry++)
	{
		if (retry == 75)
		{
			puts("FAIL: Open Game Dir did not open the selected drawer");
			return FALSE;
		}
		Delay(4);
	}
	if (!click(io, screen, drawer.left + 5, drawer.top + drawer.borderTop / 2) ||
	    !waitForGameEditClose(screen, "edits"))
		return FALSE;
	struct WindowState app;
	if (!snapshot(screen, &app) || !click(io, screen, app.left + app.width / 2, app.top + app.borderTop / 2) ||
	    !exerciseAbout(io, screen))
		return FALSE;
	puts("PASS: Open Game Dir opened the selected drawer and About opened and closed");
	return exitWorkflow(io, screen);
}

static BOOL pulseWinUAEPort(const char *event)
{
	/* On the WinUAE guest, uaelib call 82 delivers named input events to the emulated port. */
	typedef ULONG (*UAECommand)(ULONG, ULONG, const char *, ULONG, char *, ULONG);
	const ULONG addresses[] = { 0xF0FF60, 0xEFFF60, 0xDBFF60 };
	UAECommand command = NULL;
	for (unsigned i = 0; i < sizeof(addresses) / sizeof(addresses[0]); i++)
	{
		const volatile UWORD *entry = (const volatile UWORD *)addresses[i];
		if (((entry[0] & 0xF000) == 0xA000 && entry[1] == 0x4E75) ||
		    (entry[0] == 0x4EB9 && entry[3] == 0x4E75))
		{
			command = (UAECommand)entry;
			break;
		}
	}
	if (!command)
	{
		puts("FAIL: the WinUAE boot ROM input service is unavailable");
		return FALSE;
	}
	char argument[40];
	const volatile UWORD *joy1dat = (const volatile UWORD *)0xDFF00C;
	UWORD idle = *joy1dat;
	snprintf(argument, sizeof(argument), "%s 1", event);
	if (command(82, ~0UL, argument, 0, NULL, 0))
		return FALSE;
	Delay(14);
	printf("%s: JOY1DAT %04x -> %04x\n", event, idle, *joy1dat);
	snprintf(argument, sizeof(argument), "%s 0", event);
	if (command(82, ~0UL, argument, 0, NULL, 0))
		return FALSE;
	Delay(12);
	return TRUE;
}

static BOOL exerciseJoystick(struct IOStdReq *io, struct Screen *screen, BOOL digital)
{
	if (!expectTitle(screen, APP_DISPLAY_NAME))
		return FALSE;
	if (digital)
	{
		/* Lowlevel uses the first movements to distinguish a joystick from a mouse. */
		if (!pulseWinUAEPort("JOY2_LEFT") || !pulseWinUAEPort("JOY2_RIGHT") ||
		    !pulseWinUAEPort("JOY2_UP") || !pressMenuKey(io, 0x25))
			return FALSE;
		Delay(15);
		if (!pressMenuKey(io, 0x25) || !expectTitle(screen, APP_DISPLAY_NAME))
			return FALSE;
		Delay(15);
	}
	const char *events[] = { "JOY2_DOWN", "JOY2_RIGHT", "JOY2_LEFT", "JOY2_DOWN", "JOY2_DOWN", "JOY2_UP" };
	const char *titles[] = { "Alpha", "Beta", "Alpha", "Beta", "Gamma", "Beta" };
	for (int i = 0; i < sizeof(titles) / sizeof(titles[0]); i++)
	{
		char expected[32];
		snprintf(expected, sizeof(expected), APP_DISPLAY_NAME " - %s", titles[i]);
		if (!pulseWinUAEPort(events[i]) || !expectTitle(screen, expected))
		{
			printf("FAIL: %s did not select %s\n", events[i], titles[i]);
			return FALSE;
		}
	}
	if (!pulseWinUAEPort(digital ? "JOY2_FIRE_BUTTON" : "JOY2_CD32_RED"))
		return FALSE;
	for (int attempt = 0; attempt < 100; attempt++)
	{
		FILE *launch = fopen("LauncherTest:joystick-launch.txt", "r");
		if (launch)
		{
			fclose(launch);
			puts("PASS: port 1 moved between rows and letters and launched with the fire button");
			return pressMenuKey(io, 0x10);
		}
		Delay(4);
	}
	puts("FAIL: port 1 fire did not launch the fixture");
	return FALSE;
}

struct FirstMenuTarget
{
	const struct Window *window;
	const struct Menu *menu;
	const struct MenuItem *item;
	WORD menuX, itemX, itemY;
};

static BOOL findMenuTargetAt(struct Screen *screen, const char *menuTitle, ULONG itemIndex,
	const char *itemLabel, char shortcut, struct FirstMenuTarget *target)
{
	ULONG lock = LockIBase(0);
	const struct Window *window = IntuitionBase->ActiveWindow;
	target->item = NULL;
	if (window && window->WScreen == screen && (window->IDCMPFlags & IDCMP_MENUPICK) && window->Title &&
	    (!strcmp(window->Title, APP_DISPLAY_NAME) || !strncmp(window->Title, APP_DISPLAY_NAME " -", sizeof(APP_DISPLAY_NAME " -") - 1)))
	{
		for (const struct Menu *menu = window->MenuStrip; menu; menu = menu->NextMenu)
		{
			if (strcmp(menu->MenuName, menuTitle))
				continue;
			const struct MenuItem *first = menu->FirstItem;
			for (ULONG index = 0; first && index < itemIndex; index++)
				first = first->NextItem;
			UWORD expectedFlags = ITEMENABLED | ITEMTEXT | (shortcut ? COMMSEQ : 0);
			if ((menu->Flags & MENUENABLED) && first && first->ItemFill &&
			    (first->Flags & (ITEMENABLED | ITEMTEXT | COMMSEQ)) == expectedFlags &&
			    (!shortcut || toupper((unsigned char)first->Command) == shortcut) &&
			    !strcmp(((const struct IntuiText *)first->ItemFill)->IText, itemLabel))
			{
				target->window = window;
				target->menu = menu;
				target->item = first;
				target->menuX = menu->LeftEdge + menu->Width / 2;
				target->itemX = menu->LeftEdge + first->LeftEdge + first->Width / 2;
				target->itemY = screen->BarHeight + 1 + first->TopEdge + first->Height / 2;
			}
			break;
		}
	}
	UnlockIBase(lock);
	return target->item != NULL;
}

static BOOL findFirstMenuTarget(struct Screen *screen, const char *menuTitle,
	const char *itemLabel, char shortcut, struct FirstMenuTarget *target)
{
	return findMenuTargetAt(screen, menuTitle, 0, itemLabel, shortcut, target);
}

static BOOL waitForFirstMenuTarget(struct Screen *screen, const char *menuTitle,
	const char *itemLabel, char shortcut, struct FirstMenuTarget *target)
{
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		if (findFirstMenuTarget(screen, menuTitle, itemLabel, shortcut, target))
			return TRUE;
		Delay(GAME_EDIT_POLL_TICKS);
	}
	printf("FAIL: menu '%s' did not become ready with '%s'\n", menuTitle, itemLabel);
	return FALSE;
}

static BOOL waitForMenuTargetAt(struct Screen *screen, const char *menuTitle, ULONG itemIndex,
	const char *itemLabel, char shortcut, struct FirstMenuTarget *target)
{
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		if (findMenuTargetAt(screen, menuTitle, itemIndex, itemLabel, shortcut, target))
			return TRUE;
		Delay(GAME_EDIT_POLL_TICKS);
	}
	printf("FAIL: menu '%s' item %lu did not become ready with '%s'\n",
		menuTitle, (unsigned long)itemIndex, itemLabel);
	return FALSE;
}

static BOOL waitForMenuDraw(const struct FirstMenuTarget *target, BOOL itemSelected)
{
	for (int attempt = 0; attempt < 50; attempt++)
	{
		ULONG lock = LockIBase(0);
		BOOL ready = IntuitionBase->ActiveWindow == target->window &&
			(itemSelected ? (target->item->Flags & HIGHITEM) : (target->menu->Flags & MIDRAWN));
		UnlockIBase(lock);
		if (ready)
			return TRUE;
		Delay(2);
	}
	return FALSE;
}

static BOOL pickFirstMenuItem(struct IOStdReq *io, struct Screen *screen,
	const char *menuTitle, const char *itemLabel, char shortcut)
{
	struct FirstMenuTarget target;
	if (!waitForMenuTargetAt(screen, menuTitle, 0, itemLabel, shortcut, &target))
		return FALSE;
	if (!movePointer(io, screen, target.menuX, screen->BarHeight / 2) ||
	    !press(io, IECLASS_RAWMOUSE, IECODE_RBUTTON, FALSE))
		return FALSE;
	if (!waitForMenuDraw(&target, FALSE) ||
	    !movePointer(io, screen, target.itemX, target.itemY) ||
	    !waitForMenuDraw(&target, TRUE) ||
	    !press(io, IECLASS_RAWMOUSE, IECODE_RBUTTON, TRUE))
	{
		printf("FAIL: could not pick '%s' at %d,%d (menu drawn %d, item highlighted %d)\n",
			itemLabel, target.itemX, target.itemY, target.menu->Flags & MIDRAWN,
			target.item->Flags & HIGHITEM);
		return FALSE;
	}
	return TRUE;
}

static BOOL pickMenuItemAt(struct IOStdReq *io, struct Screen *screen, const char *menuTitle,
	ULONG itemIndex, const char *itemLabel, char shortcut)
{
	struct FirstMenuTarget target;
	if (!waitForMenuTargetAt(screen, menuTitle, itemIndex, itemLabel, shortcut, &target))
		return FALSE;
	if (!movePointer(io, screen, target.menuX, screen->BarHeight / 2) ||
	    !press(io, IECLASS_RAWMOUSE, IECODE_RBUTTON, FALSE))
	{
		printf("FAIL: could not open menu '%s' for '%s'\n", menuTitle, itemLabel);
		return FALSE;
	}
	BOOL opened = waitForMenuDraw(&target, FALSE);
	BOOL highlighted = opened &&
		positionPointer(io, screen, target.itemX, target.itemY, IEQUALIFIER_RBUTTON) &&
		waitForMenuDraw(&target, TRUE);
	BOOL released = press(io, IECLASS_RAWMOUSE, IECODE_RBUTTON, TRUE);
	if (!highlighted || !released)
	{
		printf("FAIL: could not pick '%s' at %d,%d (menu drawn %d, item highlighted %d)\n",
			itemLabel, target.itemX, target.itemY, opened, highlighted);
		return FALSE;
	}
	return TRUE;
}

/* A command's ASL picker has a close gadget, while its result requester does not. */
static BOOL waitForCommandWindow(struct Screen *screen, struct WindowState *window, const char *title, BOOL requester)
{
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		if (snapshotWindow(screen, window, title) &&
		    !!(window->inputEvents & IDCMP_CLOSEWINDOW) == requester && windowAcceptsInput(window))
			return TRUE;
		Delay(GAME_EDIT_POLL_TICKS);
	}
	printf(requester ? "FAIL: '%s' ASL file requester did not open\n" :
		"FAIL: '%s' result requester did not open\n", title);
	if (snapshotWindow(screen, window, title))
		printf("Command requester state: flags %08lx active %d closewindow %d\n",
			(unsigned long)window->inputEvents, window->active,
			!!(window->inputEvents & IDCMP_CLOSEWINDOW));
	ULONG lock = LockIBase(0);
	for (struct Window *open = screen->FirstWindow; open; open = open->NextWindow)
		printf("Command requester window: %s active %d flags %08lx\n",
			open->Title ? open->Title : "(untitled)", open == IntuitionBase->ActiveWindow,
			(unsigned long)open->IDCMPFlags);
	UnlockIBase(lock);
	return FALSE;
}

static BOOL waitForImportList(struct Screen *screen, struct WindowState *main)
{
	if (waitForNativeList(screen, main))
		return TRUE;
	if (snapshot(screen, main))
		printf("Import diagnostic: main '%s' %d,%d %dx%d active %d requester %d port %d IDCMP %08lx\n",
			main->title, main->left, main->top, main->width, main->height, main->active,
			main->requesting, main->hasUserPort, (unsigned long)main->inputEvents);
	ULONG lock = LockIBase(0);
	for (struct Window *window = screen->FirstWindow; window; window = window->NextWindow)
		printf("Import window: %s %d,%d %dx%d active %d\n", window->Title ? window->Title : "(untitled)",
			window->LeftEdge, window->TopEdge, window->Width, window->Height,
			window == IntuitionBase->ActiveWindow);
	UnlockIBase(lock);
	return FALSE;
}

static const char metadataTitle[] = "Import WHDLoad Database";
static const char metadataPickerTitle[] = "Select WHDLoad_Database.csv";

static BOOL openMetadataRequester(struct IOStdReq *io, struct Screen *screen, struct WindowState *requester)
{
	return pickMenuItemAt(io, screen, "Library", 4, "Import WHDLoad Database...", 0) &&
		waitForCommandWindow(screen, requester, metadataPickerTitle, TRUE);
}

static BOOL commandFileField(struct Screen *screen, const char *title, int position[2], char *current, size_t capacity)
{
	BOOL found = FALSE;
	ULONG lock = LockIBase(0);
	for (const struct Window *window = screen->FirstWindow; window; window = window->NextWindow)
	{
		if (!window->Title || strcmp(window->Title, title))
			continue;
		/* The ASL File field is below Drawer when the pattern field is disabled. */
		for (const struct Gadget *gadget = window->FirstGadget; gadget; gadget = gadget->NextGadget)
		{
			if ((gadget->GadgetType & (GTYP_SYSGADGET | GTYP_GTYPEMASK)) != GTYP_STRGADGET)
				continue;
			const struct StringInfo *info = gadget->SpecialInfo;
			if (!info || !info->Buffer)
				continue;
			WORD y = window->TopEdge + gadget->TopEdge + gadget->Height / 2;
			if (gadget->Flags & GFLG_RELBOTTOM)
				y += window->Height - 1;
			if (found && y <= position[1])
				continue;
			position[0] = window->LeftEdge + gadget->LeftEdge + 8;
			if (gadget->Flags & GFLG_RELRIGHT)
				position[0] += window->Width - 1;
			position[1] = y;
			snprintf(current, capacity, "%s", info->Buffer);
			found = TRUE;
		}
		break;
	}
	UnlockIBase(lock);
	return found;
}

/* Enter file and choose OK, or choose Cancel when file is NULL. */
static BOOL finishCommandPicker(struct IOStdReq *io, struct Screen *screen, const char *title,
	const char *file, const char *initial)
{
	struct WindowState requester;
	if (!waitForCommandWindow(screen, &requester, title, TRUE))
		return FALSE;
	if (requester.top + requester.height > screen->Height &&
	    (!dragVertically(io, screen, requester.left + requester.width / 2,
		requester.top + requester.borderTop / 2, 16 - requester.top) ||
	     !waitForCommandWindow(screen, &requester, title, TRUE)))
		return FALSE;
	Delay(8);
	if (file || initial)
	{
		int field[1][2];
		char current[256];
		if (!commandFileField(screen, title, field[0], current, sizeof(current)))
		{
			printf("FAIL: could not locate the '%s' picker's File field\n", title);
			return FALSE;
		}
		if (initial && strcmp(current, initial))
		{
			printf("FAIL: '%s' prefilled '%s', expected '%s'\n", title, current, initial);
			return FALSE;
		}
		if (file && strcmp(current, file) && !replaceGameEditField(io, screen, field, 0, current, file))
		{
			printf("FAIL: could not enter %s in the '%s' picker's File field\n", file, title);
			return FALSE;
		}
	}
	WORD buttonX = file ? requester.width / 9 : requester.width - requester.width / 9;
	return click(io, screen, requester.left + buttonX,
		requester.top + requester.height - requester.borderBottom - 8);
}

static BOOL expectCommandMessages(const char *path, const char *const *expected, size_t count)
{
	FILE *file = fopen(path, "r");
	if (!file)
		return count == 0;
	char line[128];
	for (size_t i = 0; i < count; i++)
	{
		if (!fgets(line, sizeof(line), file))
		{
			fclose(file);
			return FALSE;
		}
		line[strcspn(line, "\r\n")] = '\0';
		if (strcmp(line, expected[i]))
		{
			printf("FAIL: command result %lu was '%s', expected '%s'\n",
				(unsigned long)i, line, expected[i]);
			fclose(file);
			return FALSE;
		}
	}
	BOOL complete = fgetc(file) == EOF;
	fclose(file);
	return complete;
}

static const char metadataResults[] = "LauncherTest:metadata-import-results.txt";

static BOOL exerciseMetadataImport(struct IOStdReq *io, struct Screen *screen,
	const char *mode, const char *library)
{
	const BOOL one = !strcmp(mode, "metadata-import-one");
	const char *messages[2] = {
		one ? "Updated 1 game.\tGames shown - 3" : "Updated 3 games.\tNo games in this view.",
		one ? "No games updated.\tGames shown - 3" : "No games updated.\tNo games in this view."
	};
	struct WindowState main, requester;
	remove(metadataResults);
	if (!waitForImportList(screen, &main) ||
	    !openMetadataRequester(io, screen, &requester) ||
	    !finishCommandPicker(io, screen, metadataPickerTitle, NULL, NULL) ||
	    !waitForImportList(screen, &main) ||
	    !expectCommandMessages(metadataResults, NULL, 0) ||
	    !captureSmokeList(library, "metadata-cancel", 0))
		return FALSE;
	if (!one && (!click(io, screen, nativeSearchX(&main), nativeSearchY(&main)) ||
	    !typeGameEditText(io, "zznomatch") || !gameEditKey(io, 0x44, 0)))
		return FALSE;
	if (!openMetadataRequester(io, screen, &requester) ||
	    !finishCommandPicker(io, screen, metadataPickerTitle, "A.csv", "") ||
	    !waitForCommandWindow(screen, &requester, metadataTitle, FALSE) ||
	    !expectCommandMessages(metadataResults, messages, 1) ||
	    !pressRequesterDefault(io) || !waitForImportList(screen, &main) ||
	    !captureSmokeList(library, "metadata-first", 1))
		return FALSE;
	puts("PASS: import picker Cancel is silent and the renamed CSV reports the updated count");
	if (!openMetadataRequester(io, screen, &requester) ||
	    !finishCommandPicker(io, screen, metadataPickerTitle, "A.csv", "") ||
	    !waitForCommandWindow(screen, &requester, metadataTitle, FALSE) ||
	    !expectCommandMessages(metadataResults, messages, 2) ||
	    !pressRequesterDefault(io) || !waitForImportList(screen, &main))
		return FALSE;
	puts("PASS: repeating an import reports no updates and dismissal returns to the list");
	return exitWorkflow(io, screen);
}

static const char backupTitle[] = "Back Up My Game Data";
static const char backupPickerTitle[] = "Save " APP_DISPLAY_NAME " Backup";
static const char backupFilename[] = APP_FILE_STEM "_Backup.csv";
static const char backupResults[] = "LauncherTest:game-data-backup-results.txt";
static const char backupDefaultPath[] = "LauncherTest:" APP_FILE_STEM "_Backup.csv";

static BOOL backUpThroughMenu(struct IOStdReq *io, struct Screen *screen, const char *file, const char *result)
{
	struct WindowState window;
	return pickMenuItemAt(io, screen, "Library", 6, "Back Up My Game Data...", 0) &&
		finishCommandPicker(io, screen, backupPickerTitle, file, backupFilename) &&
		(!file || (waitForCommandWindow(screen, &window, result, FALSE) && pressRequesterDefault(io)));
}

/* Report whether a file holds exactly the expected bytes. */
static BOOL fileHolds(const char *path, const char *expected)
{
	char buffer[64];
	size_t length = strlen(expected);
	FILE *file = fopen(path, "rb");
	if (!file)
		return FALSE;
	size_t count = fread(buffer, 1, sizeof(buffer), file);
	return !fclose(file) && count == length && !memcmp(buffer, expected, length);
}

/* Report whether no object exists at path. */
static BOOL fileAbsent(const char *path)
{
	BPTR lock = Lock(path, SHARED_LOCK);
	UnLock(lock);
	return !lock && IoErr() == ERROR_OBJECT_NOT_FOUND;
}

/* Make a RAM: soft link to target, choose it as the backup and expect the result requester. */
static BOOL backUpThroughLink(struct IOStdReq *io, struct Screen *screen, const char *alias, const char *target,
	const char *result)
{
	if (!MakeLink((STRPTR)alias, (LONG)target, LINK_SOFT))
	{
		printf("FAIL: could not make the soft link %s (DOS error %ld)\n", alias, (long)IoErr());
		return FALSE;
	}
	struct WindowState main;
	BOOL finished = backUpThroughMenu(io, screen, alias, result) && waitForImportList(screen, &main);
	return DeleteFile((STRPTR)alias) && finished;
}

/*
 * The full library refuses an existing saved list through a case variant and a
 * differently named soft link. The empty library backs up 0 games, then deletes
 * the saved list: its name stays reserved in the program drawer, a dangling soft
 * link to it is refused, a soft link to an unrelated existing file writes that
 * file and a gameslist.csv elsewhere is allowed. Typed names avoid hyphens.
 */
static BOOL exerciseGameDataBackup(struct IOStdReq *io, struct Screen *screen,
	const char *mode, const char *library)
{
	static const char failed[] = "Could not write the game data backup.";
	static const char alert[] = APP_DISPLAY_NAME " Error";
	static const char elsewhere[] = "RAM:gameslist.csv";
	static const char unrelated[] = "RAM:unrelated.csv";
	static const char marker[] = "GameRunWB game data\n";
	BOOL empty = !strcmp(mode, "game-data-backup-empty");
	static const char none[] = "Backed up 0 games.";
	static const char *const full[] = { "Backed up 4 games.", failed, failed, failed };
	static const char *const absent[] = { none, failed, failed, none, none, failed };
	const char *const *messages = empty ? absent : full;
	int count = empty ? 6 : 4;
	struct WindowState main;
	remove(backupResults);
	if (!waitForImportList(screen, &main) || !backUpThroughMenu(io, screen, NULL, NULL) ||
	    !waitForImportList(screen, &main) || !expectCommandMessages(backupResults, NULL, 0) ||
	    !captureSmokeList(library, "backup-cancel", 0))
		return FALSE;
	if (!fileAbsent(backupDefaultPath))
	{
		puts("FAIL: cancelling the backup picker created a backup file");
		return FALSE;
	}
	puts("PASS: backup picker Cancel writes nothing and shows no requester");
	if (!backUpThroughMenu(io, screen, backupFilename, backupTitle) || !waitForImportList(screen, &main) ||
	    !expectCommandMessages(backupResults, messages, 1))
		return FALSE;
	puts("PASS: Library > Back Up My Game Data... prefills the filename and reports the number of backed-up games");
	if (!empty)
	{
		/* PROGDIR: is LauncherTest:, and the case-insensitive name reaches the same library file. */
		if (!backUpThroughMenu(io, screen, "LauncherTest:GAMESLIST.CSV", alert) ||
		    !waitForImportList(screen, &main) || !expectCommandMessages(backupResults, messages, 2))
			return FALSE;
		puts("PASS: choosing the saved game list through an equivalent path is refused");
		if (!backUpThroughLink(io, screen, "RAM:libraryalias.csv", library, alert) ||
		    !expectCommandMessages(backupResults, messages, 3) || !captureSmokeList(library, "backup-refused", 0))
			return FALSE;
		puts("PASS: choosing the saved game list through a differently named soft link is refused");
	}
	else
	{
		if (!DeleteFile((STRPTR)library) ||
		    !backUpThroughMenu(io, screen, "PROGDIR:GamesList.csv", alert) || !waitForImportList(screen, &main) ||
		    !expectCommandMessages(backupResults, messages, 2) || !fileAbsent(library))
		{
			puts("FAIL: the absent saved game list was not reserved");
			return FALSE;
		}
		puts("PASS: the saved game list name stays reserved in the program drawer before the file exists");
		if (!backUpThroughLink(io, screen, "RAM:alias.csv", library, alert) ||
		    !expectCommandMessages(backupResults, messages, 3) || !fileAbsent(library))
		{
			puts("FAIL: a dangling soft link reached the absent saved game list");
			return FALSE;
		}
		puts("PASS: a dangling soft link to the absent saved game list is refused");
		FILE *earlier = fopen(unrelated, "wb");
		if (!earlier || fputs("An earlier, longer backup that the new one replaces.\n", earlier) < 0 || fclose(earlier) ||
		    !backUpThroughLink(io, screen, "RAM:linked.csv", unrelated, backupTitle) ||
		    !expectCommandMessages(backupResults, messages, 4) || !fileHolds(unrelated, marker) ||
		    !DeleteFile((STRPTR)unrelated) || !fileAbsent(library))
		{
			puts("FAIL: a soft link to an unrelated existing file did not receive the backup");
			return FALSE;
		}
		puts("PASS: a soft link to an unrelated existing file receives the backup before the first save");
		if (!backUpThroughMenu(io, screen, elsewhere, backupTitle) || !waitForImportList(screen, &main) ||
		    !expectCommandMessages(backupResults, messages, 5) || !fileHolds(elsewhere, marker) ||
		    !DeleteFile((STRPTR)elsewhere))
		{
			puts("FAIL: a gameslist.csv backup in another drawer was not written");
			return FALSE;
		}
		puts("PASS: a gameslist.csv backup in another drawer is written");
	}
	if (!backUpThroughMenu(io, screen, "Missing/Backup.csv", alert) || !waitForImportList(screen, &main) ||
	    !expectCommandMessages(backupResults, messages, count))
		return FALSE;
	puts("PASS: a backup that cannot be created reports the write error");
	return exitWorkflow(io, screen);
}

static const char removalLibrary[] = "LauncherTest:gameslist.csv";
static const char removalBackup[] = "LauncherTest:Backup.csv";
static const char removalBoth[] = "LauncherTest:Gone\nLauncherTest:Keep\n";
static const char removalKept[] = "LauncherTest:Keep\n";
static char removalOriginal[1024];
static size_t removalOriginalSize;

/* Draft actions leave every byte of the live library alone. */
static BOOL removalLibraryUnchanged(const char *stage)
{
	char bytes[sizeof(removalOriginal)];
	FILE *file = fopen(removalLibrary, "rb");
	size_t size = file ? fread(bytes, 1, sizeof(bytes), file) : 0;
	BOOL same = file && !ferror(file) && size == removalOriginalSize && !memcmp(bytes, removalOriginal, size);
	if (file)
		fclose(file);
	if (!same)
		printf("FAIL: the saved library changed after %s\n", stage);
	return same;
}

static BOOL selectFirstLocation(struct IOStdReq *io, struct Screen *screen, struct RepositoryState *state,
	const char *stage)
{
	const struct RepositoryControl *list = &state->control[RP_LIST];
	return click(io, screen, list->x + list->width / 3, list->y + 2 + state->window.fontHeight / 2) &&
	       expectRepositoryState(screen, state, removalBoth, 0, FALSE, stage);
}

/* Answer Back up... and finish its picker with file, or Cancel it when file is NULL. */
static BOOL backUpBeforeRemoval(struct IOStdReq *io, struct Screen *screen, struct RepositoryState *state,
	const char *file, const char *result)
{
	struct WindowState window;
	if (!answerLocationRemoval(io, screen, state, REMOVAL_BACK_UP) ||
	    !finishCommandPicker(io, screen, backupPickerTitle, file, backupFilename))
		return FALSE;
	return file ? waitForCommandWindow(screen, &window, result, FALSE) && pressRequesterDefault(io) &&
		waitForGameEditClose(screen, result) : waitForGameEditClose(screen, backupPickerTitle);
}

/* Copy the committed library for the host's exact comparison. */
static BOOL copyCommittedRemoval(void)
{
	char bytes[sizeof(removalOriginal)];
	FILE *input = fopen(removalLibrary, "rb");
	size_t size = input ? fread(bytes, 1, sizeof(bytes), input) : 0;
	BOOL read = input && !ferror(input) && size < sizeof(bytes);
	if (input)
		fclose(input);
	FILE *output = read ? fopen("LauncherTest:location-removal-committed.csv", "wb") : NULL;
	BOOL copied = output && fwrite(bytes, 1, size, output) == size;
	if (output && fclose(output))
		copied = FALSE;
	if (!copied)
		puts("FAIL: could not copy the committed library");
	return copied;
}

/*
 * On PAL 640x256, Remove asks before changing the draft. Cancel keeps the location.
 * Remove without backup takes it off at once and the dialog's Cancel discards that draft.
 * In a new draft, a cancelled picker and a failed backup keep the location. A successful
 * backup through the Library command removes it and only Save & Scan commits that draft.
 */
static BOOL exerciseLocationRemoval(struct IOStdReq *io, struct Screen *screen)
{
	static const char failed[] = "Could not write the game data backup.";
	static const char *const messages[] = { failed, "Backed up 2 games." };
	static const char alert[] = APP_DISPLAY_NAME " Error";
	struct RepositoryState state;
	FILE *file = fopen(removalLibrary, "rb");
	removalOriginalSize = file ? fread(removalOriginal, 1, sizeof(removalOriginal), file) : 0;
	if (!file || ferror(file) || removalOriginalSize == sizeof(removalOriginal))
	{
		puts("FAIL: could not read the staged library");
		if (file)
			fclose(file);
		return FALSE;
	}
	fclose(file);
	remove(backupResults);
	remove(removalFrame);
	removalFrameRequired = TRUE;
	if (!waitForRepositoriesMenu(screen) || !openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, &state, removalBoth, -1, FALSE, "open") ||
	    !checkRepositoryLayout(screen, &state) || !selectFirstLocation(io, screen, &state, "select location") ||
	    !answerLocationRemoval(io, screen, &state, REMOVAL_CANCEL) ||
	    !expectRepositoryState(screen, &state, removalBoth, 0, FALSE, "removal Cancel") ||
	    !removalLibraryUnchanged("removal Cancel"))
		return FALSE;
	puts("PASS: Cancel on the removal requester keeps the selected location");
	if (!answerLocationRemoval(io, screen, &state, REMOVAL_WITHOUT_BACKUP) ||
	    !expectRepositoryState(screen, &state, removalKept, -1, FALSE, "Remove without backup") ||
	    !expectRepositoryPrimaryState(&state, FALSE, "Remove without backup") ||
	    !removalLibraryUnchanged("Remove without backup") || !expectCommandMessages(backupResults, NULL, 0))
		return FALSE;
	puts("PASS: Remove without backup takes the location off the draft at once");
	if (!clickRepositoryControl(io, screen, &state, RP_CANCEL) ||
	    !waitForGameEditClose(screen, repositoriesTitle) || !removalLibraryUnchanged("dialog Cancel"))
		return FALSE;
	puts("PASS: the dialog's Cancel discards the removal");
	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, &state, removalBoth, -1, FALSE, "reopen after Cancel") ||
	    !selectFirstLocation(io, screen, &state, "select location again") ||
	    !backUpBeforeRemoval(io, screen, &state, NULL, NULL) ||
	    !expectRepositoryState(screen, &state, removalBoth, 0, FALSE, "backup picker Cancel") ||
	    !expectCommandMessages(backupResults, NULL, 0) || !fileAbsent(backupDefaultPath) ||
	    !removalLibraryUnchanged("backup picker Cancel"))
		return FALSE;
	puts("PASS: cancelling the backup picker keeps the location and writes nothing");
	if (!backUpBeforeRemoval(io, screen, &state, "LauncherTest:Missing/Backup.csv", alert) ||
	    !expectRepositoryState(screen, &state, removalBoth, 0, FALSE, "failed backup") ||
	    !expectCommandMessages(backupResults, messages, 1) || !removalLibraryUnchanged("failed backup"))
		return FALSE;
	puts("PASS: a failed backup reports the write error and keeps the location");
	if (!backUpBeforeRemoval(io, screen, &state, removalBackup, backupTitle) ||
	    !expectRepositoryState(screen, &state, removalKept, -1, FALSE, "successful backup") ||
	    !expectRepositoryPrimaryState(&state, FALSE, "successful backup") ||
	    !expectCommandMessages(backupResults, messages, 2) || !removalLibraryUnchanged("successful backup"))
		return FALSE;
	puts("PASS: a successful Library backup removes the location from the draft only");
	/* The result requester shares the dialog's title, so wait for it before the close. */
	if (!clickRepositoryControl(io, screen, &state, RP_SCAN) || !dismissScanSuccess(io, screen, TRUE, 600) ||
	    !waitForGameEditClose(screen, repositoriesTitle) || !expectRepositoriesFile(removalKept, "Save & Scan") ||
	    !copyCommittedRemoval())
		return FALSE;
	puts("PASS: Save & Scan committed the backed-up removal");
	return exitWorkflow(io, screen);
}

static BOOL exerciseLocationRemovalReopen(struct IOStdReq *io, struct Screen *screen)
{
	struct RepositoryState state;
	if (!waitForRepositoriesMenu(screen) || !openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, &state, removalKept, -1, FALSE, "restart") ||
	    !clickRepositoryControl(io, screen, &state, RP_CANCEL) ||
	    !waitForGameEditClose(screen, repositoriesTitle) || !expectRepositoriesFile(removalKept, "restart"))
		return FALSE;
	puts("PASS: after restart the dialog lists only the kept location");
	return exitWorkflow(io, screen);
}

static const char restoreTitle[] = "Restore My Game Data";
static const char restorePickerTitle[] = "Select " APP_DISPLAY_NAME " Backup";
static const char restoreResults[] = "LauncherTest:game-data-restore-results.txt";

static BOOL restoreThroughMenu(struct IOStdReq *io, struct Screen *screen, const char *file, const char *result,
	const char *const *messages, size_t count, const char *stage, const char *library, int saves)
{
	struct WindowState window, main;
	return pickMenuItemAt(io, screen, "Library", 7, "Restore My Game Data...", 0) &&
		finishCommandPicker(io, screen, restorePickerTitle, file, "") &&
		(!file || (waitForCommandWindow(screen, &window, result, FALSE) && pressRequesterDefault(io))) &&
		waitForImportList(screen, &main) &&
		expectCommandMessages(restoreResults, messages, count) && captureSmokeList(library, stage, saves);
}

/*
 * Cancel, a file without the marker and a backup with a malformed row after a valid
 * update change nothing. The backup then restores four games with one save, and a
 * repeat writes nothing. After restart the repeat still writes nothing, and a new
 * change saves, so the restored rows reopened writable.
 */
/* Ace, instance 2, sorts first. Its restored title override hides the instance. */
static BOOL expectFirstGame(struct IOStdReq *io, struct Screen *screen, const struct WindowState *main,
	const char *title)
{
	char expected[64];
	snprintf(expected, sizeof(expected), APP_DISPLAY_NAME " - %s", title);
	if (!click(io, screen, nativeGameX(main), nativeFirstRowY(main)) || !expectTitle(screen, expected))
		return FALSE;
	printf("PASS: the first game shows as %s\n", title);
	return TRUE;
}

static BOOL exerciseGameDataRestore(struct IOStdReq *io, struct Screen *screen,
	const char *mode, const char *library)
{
	static const char failed[] = "Could not read the game data backup.";
	static const char alert[] = APP_DISPLAY_NAME " Error";
	static const char none[] = "No games updated.";
	static const char *const messages[] = { failed, failed, "Updated 5 games.", none, none, "Updated 1 game." };
	struct WindowState main;
	if (!waitForImportList(screen, &main))
		return FALSE;
	if (!strcmp(mode, "game-data-restore-reopen"))
	{
		if (!expectFirstGame(io, screen, &main, "Ace") ||
		    !restoreThroughMenu(io, screen, "Restore.csv", restoreTitle, messages, 5, "restore-reopen", library, 1))
			return FALSE;
		puts("PASS: after restart the same restore reports no updates and writes nothing");
		if (!restoreThroughMenu(io, screen, "Extra.csv", restoreTitle, messages, 6, "restore-extra", library, 2))
			return FALSE;
		puts("PASS: the reopened library saves a later restore");
		return exitWorkflow(io, screen);
	}
	remove(restoreResults);
	if (!expectFirstGame(io, screen, &main, "Ace [2]") ||
	    !restoreThroughMenu(io, screen, NULL, NULL, NULL, 0, "restore-cancel", library, 0))
		return FALSE;
	puts("PASS: restore picker Cancel changes nothing and shows no requester");
	if (!restoreThroughMenu(io, screen, "Wrong.csv", alert, messages, 1, "restore-wrong", library, 0) ||
	    !restoreThroughMenu(io, screen, "Broken.csv", alert, messages, 2, "restore-broken", library, 0))
		return FALSE;
	puts("PASS: a file without the backup marker and a backup with a malformed row change nothing");
	if (!restoreThroughMenu(io, screen, "Restore.csv", restoreTitle, messages, 3, "restore-first", library, 1) ||
	    !expectFirstGame(io, screen, &main, "Ace"))
		return FALSE;
	puts("PASS: Library > Restore My Game Data... saves once and reports each changed game");
	if (!restoreThroughMenu(io, screen, "Restore.csv", restoreTitle, messages, 4, "restore-repeat", library, 1))
		return FALSE;
	puts("PASS: repeating the restore reports no updates and writes nothing");
	return exitWorkflow(io, screen);
}

struct LocaleFixture
{
	const char *alert;
	const char *menu;
	const char *play;
};

static const struct LocaleFixture localeFixtures[] = {
	{ APP_DISPLAY_NAME " Error", "Game", "Play" },
	{ "Erreur " APP_DISPLAY_NAME, "Jeu", "Lancer le jeu s\351lectionn\351" },
	{ APP_DISPLAY_NAME "-Fehler", "Spiel", "Gew\344hltes Spiel starten" },
};

static BOOL dismissSelectionAlert(struct IOStdReq *io, struct Screen *screen, const char *title)
{
	struct WindowState state;
	for (int attempt = 0; !snapshotWindow(screen, &state, title); attempt++)
	{
		if (attempt == 50)
		{
			printf("FAIL: the missing-selection requester did not appear as '%s'\n", title);
			ULONG lock = LockIBase(0);
			for (struct Window *window = screen->FirstWindow; window; window = window->NextWindow)
				if (window->Title)
					printf("  %s (active %d)\n", window->Title, window == IntuitionBase->ActiveWindow);
			UnlockIBase(lock);
			return FALSE;
		}
		Delay(4);
	}
	return click(io, screen, state.left + state.width / 2,
	       state.top + state.height - state.borderBottom - 8) && waitForGameEditClose(screen, title);
}

static BOOL exerciseLocale(struct IOStdReq *io, struct Screen *screen,
	const struct LocaleFixture *fixture, BOOL workbenchStart)
{
	struct WindowState state;
	if (!waitForGameEditMain(screen, &state, APP_DISPLAY_NAME) ||
	    !checkLaunchMode(screen, &state, workbenchStart) ||
	    !click(io, screen, state.left + state.width / 2, state.top + state.borderTop / 2))
		return FALSE;
	if (!pickFirstMenuItem(io, screen, fixture->menu, fixture->play, 0) ||
	    !dismissSelectionAlert(io, screen, fixture->alert))
		return FALSE;
	printf("PASS: Play menu pick opened '%s'\n", fixture->alert);
	struct FirstMenuTarget target;
	if (!waitForGameEditMain(screen, &state, APP_DISPLAY_NAME) ||
	    !waitForFirstMenuTarget(screen, fixture->menu, fixture->play, 0, &target) ||
	    !pressWindowMenuKey(io, screen, &state, GL_KEY_EDIT_INFO) ||
	    !dismissSelectionAlert(io, screen, fixture->alert))
		return FALSE;
	printf("PASS: Game Information shortcut opened '%s'\n", fixture->alert);
	return exitWorkflow(io, screen);
}

#include "scan-bench-input.h"
#include "ui-perf-input.h"

#ifdef SMOKE_WAIT_FOR_WINDOW
static BOOL waitForSmokeWindow(struct Screen *screen)
{
	struct WindowState state;
	struct NativeGeometry geometry;
	for (int attempt = 0; attempt < 200; attempt++)
	{
		if (snapshot(screen, &state) && state.hasUserPort && !state.requesting &&
		    readNativeGeometry(&state, &geometry))
			return TRUE;
		Delay(5);
	}
	return FALSE;
}
#endif

int main(int argc, char **argv)
{
	const char *mode = argc >= 2 ? argv[1] : "";
	if (!strcmp(mode, "ui-startup-files"))
		return (argc == 3 || argc == 4) &&
			checkUiStartupFiles(argv[2], argc == 4 ? argv[3] : CSV_LIST_NAME) ? 0 : 10;
	char smokeLibrary[SMOKE_LIST_PATH_SIZE];
	BOOL rejected = !strcmp(mode, "rejected-snapshot");
	BOOL skipped = !strcmp(mode, "skipped-rows");
	BOOL saveOnExit = skipped && argc >= 3 && !strcmp(argv[argc - 1], "save-on-exit");
	if (rejected || skipped)
	{
		int arguments = argc - saveOnExit;
		if ((rejected && arguments != 3) || arguments > 3 ||
		    !smokeListPath(smokeLibrary, arguments == 3 ? argv[2] : CSV_LIST_NAME) ||
		    !smokeListPresent(smokeLibrary))
			return 10;
	}
	BOOL recovering = !strcmp(mode, "scan") && argc >= 3;
	if (recovering && (argc != 3 || !smokeListPath(smokeLibrary, argv[2])))
		return 10;
	if (!strcmp(mode, "game-edit") || !strcmp(mode, "game-edit-title-instance") ||
	    !strcmp(mode, "metadata-import") || !strcmp(mode, "metadata-import-one") ||
	    !strcmp(mode, "game-data-backup") || !strcmp(mode, "game-data-backup-empty") ||
	    !strcmp(mode, "game-data-restore") || !strcmp(mode, "game-data-restore-reopen") ||
	    !strcmp(mode, "edit-reopen") || !strcmp(mode, "real-repositories") ||
	    !strcmp(mode, "live-search") || !strcmp(mode, "enter-search"))
		if (argc > 3 || !smokeListPath(smokeLibrary, argc == 3 ? argv[2] : CSV_LIST_NAME) ||
		    !smokeListPresent(smokeLibrary))
			return 10;
	IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 47);
	if (!IntuitionBase)
		return 10;
	GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 39);
	if (!GfxBase)
	{
		puts("FAIL: unable to open graphics.library");
		CloseLibrary((struct Library *)IntuitionBase);
		return 10;
	}

	int result = 10;
	struct Screen *screen = LockPubScreen(NULL);
	struct MsgPort *port = CreateMsgPort();
	struct IOStdReq *io = port ? (struct IOStdReq *)CreateIORequest(port, sizeof(*io)) : NULL;
	if (screen && io && OpenDevice("input.device", 0, (struct IORequest *)io, 0) == 0)
	{
		BOOL passed = FALSE;
		if (rejected)
			passed = exerciseRejectedSnapshot(io, screen, smokeLibrary);
		else
#ifdef SMOKE_WAIT_FOR_WINDOW
		if (!waitForSmokeWindow(screen))
			puts("FAIL: the 68000 native smoke window did not become ready");
		else
#endif
		if (argc >= 3 && (!strcmp(mode, "native-launch") || !strcmp(mode, "packaged-launch") ||
		                  !strcmp(mode, "native-launch-real")))
			passed = exerciseLaunch(io, screen, mode, argv[2], argc == 4 && !strcmp(argv[3], "workbench-start"),
				argc == 4 && !strcmp(argv[3], "timed"));
		else if (!strcmp(mode, "settings"))
			passed = exerciseSettings(io, screen);
		else if (!strcmp(mode, "settings-restart"))
			passed = exerciseSettingsRestart(io, screen);
		else if (!strcmp(mode, "repositories"))
			passed = exerciseRepositories(io, screen);
		else if (!strcmp(mode, "repositories-restart"))
			passed = exerciseRepositoriesRestart(io, screen);
#ifdef SMOKE_SCAN_OUTCOMES
		else if (!strcmp(mode, "scan-outcomes"))
			passed = exerciseScanOutcomes(io, screen);
#endif
		else if (!strcmp(mode, "game-edit"))
			passed = exerciseGameEdit(io, screen, smokeLibrary);
		else if (!strcmp(mode, "game-edit-title-instance"))
			passed = exerciseGameEditInstanceTitle(io, screen, smokeLibrary);
		else if (!strcmp(mode, "metadata-import") || !strcmp(mode, "metadata-import-one"))
			passed = exerciseMetadataImport(io, screen, mode, smokeLibrary);
		else if (!strcmp(mode, "game-data-backup") || !strcmp(mode, "game-data-backup-empty"))
			passed = exerciseGameDataBackup(io, screen, mode, smokeLibrary);
		else if (!strcmp(mode, "game-data-restore") || !strcmp(mode, "game-data-restore-reopen"))
			passed = exerciseGameDataRestore(io, screen, mode, smokeLibrary);
		else if (!strcmp(mode, "location-removal"))
			passed = exerciseLocationRemoval(io, screen);
		else if (!strcmp(mode, "location-removal-reopen"))
			passed = exerciseLocationRemovalReopen(io, screen);
		else if (!strcmp(mode, "hidden-genres"))
			passed = exerciseHiddenGenres(io, screen);
		else if (skipped)
			passed = exerciseSkippedRows(io, screen, smokeLibrary, saveOnExit);
		else if (!strcmp(mode, "game-information"))
			passed = exerciseGameEdit(io, screen, smokeLibrary);
		else if (!strcmp(mode, "real-icon"))
			passed = exerciseRealIcon(io, screen);
		else if (!strcmp(mode, "real-whdload"))
			passed = exerciseRealWHDLoad(io, screen);
		else if (!strcmp(mode, "edit-reopen"))
			passed = exerciseEditedList(io, screen);
		else if (!strcmp(mode, "scan-repositories"))
			passed = exerciseSavedRepositories(io, screen);
		else if (!strcmp(mode, "title-collision-real"))
			passed = exerciseRealTitleCollision(io, screen);
		else if (!strcmp(mode, "title-storage"))
			passed = exerciseTitleStorage(io, screen);
		else if (!strcmp(mode, "title-storage-reopen"))
			passed = exerciseTitleStorageReopen(io, screen);
		else if (!strcmp(mode, "first-standalone-add"))
			passed = exerciseFirstStandaloneAdd(io, screen);
		else if (!strcmp(mode, "real-repositories"))
			passed = exerciseRealRepositories(io, screen, smokeLibrary);
		else if (!strcmp(mode, "scan-bench"))
			passed = exerciseScanBench(port, io, screen, argc, argv);
		else if (argc == 3 && (!strcmp(mode, "ui-startup") || !strcmp(mode, "ui-startup-launch") ||
		                      !strcmp(mode, "ui-startup-records")))
		{
			char *end;
			ULONG rows = strtoul(argv[2], &end, 10);
			passed = end != argv[2] && !*end && rows <= UI_STARTUP_MAX_ROWS &&
				exerciseUiStartup(io, screen, rows, !strcmp(mode, "ui-startup-launch"),
				                  !strcmp(mode, "ui-startup-records"));
		}
		else if (argc == 3 && (!strcmp(mode, "ui-perf") || !strcmp(mode, "ui-perf-raster")))
			passed = exerciseUiPerf(io, screen, strtoul(argv[2], NULL, 10), !strcmp(mode, "ui-perf-raster"));
		else if (!strcmp(mode, "desktop"))
			passed = exerciseDesktopActions(io, screen);
		else if (!strcmp(mode, "preview"))
			passed = exercisePreview(io, screen);
		else if (!strcmp(mode, "joystick") || !strcmp(mode, "joystick-autosense"))
			passed = exerciseJoystick(io, screen, !strcmp(mode, "joystick-autosense"));
		else if (!strcmp(mode, "locale") || !strcmp(mode, "locale-de"))
		{
			BOOL fallback = argc > 2 && !strcmp(argv[2], "fallback");
			BOOL workbenchStart = argc > 2 && !strcmp(argv[argc - 1], "workbench-start");
			int language = fallback ? 0 : !strcmp(mode, "locale") ? 1 : 2;
			passed = exerciseLocale(io, screen, &localeFixtures[language], workbenchStart);
		}
		else if (!strcmp(mode, "live-search") || !strcmp(mode, "enter-search"))
			passed = exerciseSearch(io, screen, !strcmp(mode, "live-search"));
		else if (!strcmp(mode, "hidden-view"))
			passed = exerciseHiddenView(io, screen);
		else if (!strncmp(mode, "choice-", 7))
			passed = exerciseLocalizedChoices(io, screen, mode);
		else if (!strcmp(mode, "genre") || !strcmp(mode, "chipset"))
			passed = exerciseFilters(io, screen, !strcmp(mode, "chipset"));
		else if (!strcmp(mode, "choices-empty") || !strcmp(mode, "choices-assigned"))
			passed = exerciseLibraryChoices(io, screen, !strcmp(mode, "choices-assigned"));
		else
			passed = exerciseWindow(io, screen, mode, recovering ? smokeLibrary : NULL);
		if (passed)
			result = 0;
		CloseDevice((struct IORequest *)io);
	}
	else
		puts("FAIL: unable to open Workbench or input.device");

	if (io)
		DeleteIORequest((struct IORequest *)io);
	if (port)
		DeleteMsgPort(port);
	if (screen)
		UnlockPubScreen(NULL, screen);
	CloseLibrary((struct Library *)GfxBase);
	CloseLibrary((struct Library *)IntuitionBase);
	return result;
}
