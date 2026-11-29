/* Drive the normal GameLaunch executable through Intuition on the test guest. */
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
#include "gameLaunchShortcuts.h"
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
			puts("Resolved the GameLaunch window's DOS process after it became visible");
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
static BOOL scanTemporaryRepository(struct IOStdReq *io, struct Screen *screen, BOOL cancel);
static const char scanDialogMenuLabel[] = "Scan for Games...";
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
		if (snapshotWindow(screen, &dialog, "Drawers to Scan") && windowAcceptsInput(&dialog))
			return TRUE;
		Delay(3);
	}
	puts("FAIL: the scan drawer dialog did not become ready");
	return FALSE;
}

static BOOL pressScanDefault(struct IOStdReq *io)
{
	return press(io, IECLASS_RAWKEY, KEY_RETURN, FALSE) &&
	       press(io, IECLASS_RAWKEY, KEY_RETURN, TRUE);
}

static BOOL selectRepository(struct IOStdReq *io, struct Screen *screen, const struct WindowState *main,
	BOOL cancel)
{
	if (hasScanDialog(screen))
		return scanTemporaryRepository(io, screen, cancel);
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
		/* Keep the ASL buttons on screen when the larger GameLaunch window was moved down. */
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
			puts("PASS: GameLaunch reported the launch error");
			return TRUE;
		}
		Delay(5);
	}
	puts("FAIL: GameLaunch did not show a launch error");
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
			puts("FAIL: GameLaunch reported a real WHDLoad launch error");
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
						puts("PASS: WHDLoad returned to GameLaunch and Quit closed its window");
						return TRUE;
					}
					Delay(5);
				}
				puts("FAIL: GameLaunch did not close after WHDLoad returned");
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
	puts("FAIL: GameLaunch did not regain keyboard input after Help");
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
			puts("FAIL: GameLaunch window did not open for launch test");
			return FALSE;
		}
		Delay(5);
	}
	if (workbenchStart && !checkLaunchMode(screen, &main, TRUE))
		return FALSE;
	if (workbenchStart)
		puts("PASS: GameLaunch started as a Workbench process");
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

	if (!strcmp(scenario, "missing") || !strcmp(scenario, "failed") || !strcmp(scenario, "no-icon"))
	{
		if (!expectLaunchError(io, screen))
			return FALSE;
	}
	else
	{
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
		puts("PASS: GameLaunch started the fixture launcher");
	}

	if (!click(io, screen, main.left + 8, main.top + main.borderTop / 2))
		return FALSE;
	for (int retry = 0; retry < 50; retry++)
	{
		if (!snapshot(screen, &main))
			return TRUE;
		Delay(5);
	}
	puts("FAIL: GameLaunch did not close after launch");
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
	puts("FAIL: GameLaunch did not close after sorting");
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
	puts("FAIL: GameLaunch did not close after filtering");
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
	puts("FAIL: GameLaunch did not close after play-history filtering");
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

static BOOL expectMainMenus(struct Screen *screen, const struct NativeGeometry *geometry, BOOL hidden)
{
	static const struct {
		const char *label;
		const char *key;
	} entries[][5] = {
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
			matches = FALSE;
			break;
		}
		const struct MenuItem *item = menu->FirstItem;
		for (size_t i = 1; matches && i < sizeof(entries[0]) / sizeof(entries[0][0]); i++)
		{
			const char *label = entries[group][i].label;
			const char *key = entries[group][i].key;
			if (scanDialog && group == 2)
			{
				if (i == 1)
					label = scanDialogMenuLabel;
				else if (i == 2)
				{
					label = "Add Game...";
					key = GL_SHORTCUT_ADD_GAME;
				}
				else
					break;
			}
			else if (!viewMenu && group == 2 && i == 4)
			{
				label = "Show Hidden Games Only";
				key = GL_SHORTCUT_HIDDEN_ONLY;
			}
			if (!label)
				break;
			UWORD mask = ITEMTEXT | COMMSEQ;
			UWORD flags = ITEMTEXT | (key ? COMMSEQ : 0);
			if (viewMenu)
			{
				mask |= CHECKIT | MENUTOGGLE | CHECKED;
				if (group == 3)
					flags |= CHECKIT | MENUTOGGLE | ((i == 1 ? geometry->detailsShown : hidden) ? CHECKED : 0);
			}
			matches = item && (item->Flags & mask) == flags && item->ItemFill &&
				(!key || toupper((unsigned char)item->Command) == key[0]) &&
				!strcmp(((const struct IntuiText *)item->ItemFill)->IText, label);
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
		if (snapshot(screen, &current) && current.width == window->width &&
		    readNativeGeometry(&current, geometry) && geometry->detailsShown == shown)
			return TRUE;
		Delay(2);
	}
	printf("FAIL: details toggle at %d,%d did not set pane state to %d (observed %d)\n",
		window->left + geometry->detailsX, window->top + geometry->detailsY, shown, geometry->detailsShown);
	return FALSE;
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
			if (!pickFirstMenuItem(io, screen, "View", "Show Details", 0) ||
			    !waitForDetailsState(screen, window, !current.detailsShown, &current) ||
			    !expectMainMenus(screen, &current, FALSE))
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
			puts("FAIL: GameLaunch window did not become ready");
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
				puts("FAIL: GameLaunch's Workbench task did not exit after Quit");
				return FALSE;
			}
			Delay(5);
		}
		struct WindowState current;
		if (snapshot(screen, &current))
		{
			puts("FAIL: packaged GameLaunch still has an open window after Quit");
			return FALSE;
		}
		printf("PASS: the package opened from %s with an empty game list\n",
		       workbenchStart ? "Workbench" : "Shell");
		if (workbenchStart)
			puts("PASS: GameLaunch's Workbench task exited after Quit");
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
	if (!mode[0] && !captureLayout("LauncherTest:gamelaunch-wide.ppm"))
		return FALSE;
	struct NativeGeometry menus = { 0 };
	if (!mode[0] && (!readNativeGeometry(&state, &menus) ||
	    !expectMainMenus(screen, &menus, FALSE)))
		return FALSE;

	if (!strcmp(mode, "scan"))
	{
		if (!recoveryPath)
		{
			if (!selectRepository(io, screen, &state, TRUE) ||
			    !expectStableTitle(screen, APP_DISPLAY_NAME " - Dune [1]") ||
			    !click(io, screen, x, firstRow + 3 * rowHeight) ||
			    !expectStableTitle(screen, APP_DISPLAY_NAME " - Dune [1]"))
				return FALSE;
			puts("PASS: cancelling the requester left the saved list unchanged");
		}
		for (int scans = 0; scans < 2; scans++)
		{
			BOOL started = recoveryPath ? scanRepositories(io, screen, &state) :
				selectRepository(io, screen, &state, FALSE);
			if (!started || !expectTitle(screen, APP_DISPLAY_NAME) ||
			    !click(io, screen, x, firstRow + 4 * rowHeight) ||
			    !expectStableTitle(screen, APP_DISPLAY_NAME) ||
			    !click(io, screen, x, firstRow + 3 * rowHeight) ||
			    !expectTitle(screen, APP_DISPLAY_NAME " - Repository Fixture"))
				return FALSE;
		}
		puts(recoveryPath ? "PASS: scanned the configured games drawer twice with no duplicate or .info row" :
		     "PASS: selected and scanned the games drawer twice with no duplicate or .info row");
		if (recoveryPath)
			return captureSmokeList(recoveryPath, "scan-save", 2) && exitWorkflow(io, screen);
	}

	if (!searchForDune(io, screen, nativeSearchX(&state), searchY) ||
	    !click(io, screen, x, firstRow + 2 * rowHeight) ||
	    !expectStableTitle(screen, APP_DISPLAY_NAME))
		return FALSE;
	puts("PASS: hidden and deleted entries excluded");
	if (!click(io, screen, x, firstRow) || !expectTitle(screen, APP_DISPLAY_NAME " - Dune II") ||
	    !click(io, screen, x, firstRow + rowHeight) || !expectTitle(screen, APP_DISPLAY_NAME " - Dune [1]"))
		return FALSE;
	puts("PASS: search matched the two visible Dune entries and selection identified each title");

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
	if (!mode[0] && !captureLayout("LauncherTest:gamelaunch-compact.ppm"))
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

static BOOL scanTemporaryRepository(struct IOStdReq *io, struct Screen *screen, BOOL cancel)
{
	struct RepositoryState state;
	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, &state, "", -1, FALSE, "one-time scan starts with no saved drawers"))
		return FALSE;
	if (cancel)
		return clickRepositoryControl(io, screen, &state, RP_CANCEL) &&
		       waitForGameEditClose(screen, repositoriesTitle);
	return typeRepositoryPath(io, screen, &state, "LauncherTest:Repository With Spaces") &&
	       expectRepositoryState(screen, &state, "LauncherTest:Repository With Spaces\n",
	                             -1, TRUE, "one-time scan draft") &&
	       waitForScanDialog(screen) && pressScanDefault(io) &&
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
	Delay(20);
	return !snapshot(screen, &state);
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
	puts("PASS: reopened list retained edited title, visibility, and addition");
	return pressMenuKey(io, KEY_QUIT) && waitForGameEditClose(screen, NULL);
}

static BOOL exerciseDisplayRestart(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState state;
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !expectPreview("hidden") || !snapshot(screen, &state))
		return FALSE;
	Delay(25);
	if (!click(io, screen, nativeGameX(&state), nativeFirstRowY(&state)) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - Slave Header Title"))
		return FALSE;
	puts("PASS: after restart the details strip stayed collapsed and game selection still worked");
	return exitWorkflow(io, screen);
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

static BOOL exerciseTitleStorage(struct IOStdReq *io, struct Screen *screen)
{
	ULONG identity = 0;
	const char *ordinary = "Repository Alpha";
	const char *custom = "Repository Alias";
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !dismissOfflineRepository(io, screen) ||
	    !expectRebuiltTitle(ordinary, &identity) ||
	    !selectGameEditFirstRow(io, screen, APP_DISPLAY_NAME " - Repository Alpha") ||
	    !saveRebuiltTitle(io, screen, ordinary, custom) || !expectRebuiltTitle(custom, &identity) ||
	    !saveRebuiltTitle(io, screen, custom, ordinary) || !expectRebuiltTitle(ordinary, &identity))
		return FALSE;
	FILE *metadata = fopen("LauncherTest:First Repository/gamelaunch.data", "w");
	if (!metadata)
		return FALSE;
	BOOL wrote = fputs("title=Repository Altered\n", metadata) >= 0;
	if (fclose(metadata) || !wrote || remove(titleStorageSnapshot) != 0 ||
	    !dismissOfflineRepository(io, screen) || !expectRebuiltTitle("Repository Altered", &identity))
		return FALSE;
	puts("PASS: title edit and rescan rebuilt the same game's node after dismissing the offline repository");
	return exitWorkflow(io, screen);
}

static BOOL exerciseRealRepositories(struct IOStdReq *io, struct Screen *screen, const char *library)
{
	struct WindowState state;
	if (!waitForNativeList(screen, &state) || !expectTitle(screen, APP_DISPLAY_NAME))
		return FALSE;
	/* The matched A600 first scan already takes about 27 guest seconds. */
	if (!scanRepositories(io, screen, &state) ||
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

static BOOL findFirstMenuTarget(struct Screen *screen, const char *menuTitle,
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
	if (!waitForFirstMenuTarget(screen, menuTitle, itemLabel, shortcut, &target))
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
	if (!strcmp(mode, "game-edit") || !strcmp(mode, "edit-reopen") || !strcmp(mode, "real-repositories") ||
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
		else if (!strcmp(mode, "title-settings"))
			passed = exerciseTitleSettings(io, screen) && exerciseDisplaySettings(io, screen) &&
				exitWorkflow(io, screen);
		else if (!strcmp(mode, "title-settings-restart"))
			passed = exerciseDisplayRestart(io, screen);
		else if (!strcmp(mode, "repositories"))
			passed = exerciseRepositories(io, screen);
		else if (!strcmp(mode, "repositories-restart"))
			passed = exerciseRepositoriesRestart(io, screen);
		else if (!strcmp(mode, "game-edit"))
			passed = exerciseGameEdit(io, screen, smokeLibrary);
		else if (!strcmp(mode, "hidden-genres"))
			passed = exerciseHiddenGenres(io, screen);
		else if (skipped)
			passed = exerciseSkippedRows(io, screen, smokeLibrary, saveOnExit);
		else if (!strcmp(mode, "game-information"))
			passed = exerciseGameInformation(io, screen, !(argc == 3 && !strcmp(argv[2], "no-openurl")));
		else if (!strcmp(mode, "real-icon"))
			passed = exerciseRealIcon(io, screen);
		else if (!strcmp(mode, "real-whdload"))
			passed = exerciseRealWHDLoad(io, screen);
		else if (!strcmp(mode, "edit-reopen"))
			passed = exerciseEditedList(io, screen);
		else if (!strcmp(mode, "scan-repositories"))
			passed = exerciseSavedRepositories(io, screen);
		else if (!strcmp(mode, "title-storage"))
			passed = exerciseTitleStorage(io, screen);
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
