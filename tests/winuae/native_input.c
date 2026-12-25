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
#include "launch_clock.h"
#include "saved_list_input.h"

struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;

/* VBCC startup reserves this stack for the probe's nested UI and file checks. */
unsigned long __stack = 65536;

enum { KEY_QUIT = 0x10, KEY_SCAN = 0x13, KEY_RETURN = 0x44 };

struct WindowState
{
	WORD left, top, width, height;
	WORD borderLeft, borderRight, borderTop, borderBottom, fontHeight, minWidth, minHeight;
	BOOL hasUserPort, requesting, active, trapsMenu;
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
	int groupX, groupTop, groupHeight, genreX, genreTop, genreHeight, chipsetX, chipsetY;
	int yearWidth, playersWidth;
	int detailsShown;
	int paneLeft, paneTop, paneWidth, paneHeight;
	BOOL paneObserved;
	int clearLeft, clearTop, clearWidth, clearHeight;
	BOOL clearObserved;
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
	fields += fscanf(file, "%d %d %d %d %d %d %d %d",
		&geometry->groupX, &geometry->groupTop, &geometry->groupHeight,
		&geometry->genreX, &geometry->genreTop, &geometry->genreHeight,
		&geometry->chipsetX, &geometry->chipsetY);
	geometry->yearWidth = geometry->playersWidth = 0;
	fscanf(file, "%d %d", &geometry->yearWidth, &geometry->playersWidth);
	geometry->detailsShown = -1;
	fscanf(file, "%d", &geometry->detailsShown);
	geometry->paneObserved = fscanf(file, "%d %d %d %d", &geometry->paneLeft,
		&geometry->paneTop, &geometry->paneWidth, &geometry->paneHeight) == 4;
	geometry->clearObserved = geometry->paneObserved && fscanf(file, " clear %d %d %d %d", &geometry->clearLeft,
		&geometry->clearTop, &geometry->clearWidth, &geometry->clearHeight) == 4 && geometry->clearWidth > 0;
	fclose(file);
	return fields == 17 && geometry->width == state->width &&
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
	/* Stock 8-pixel font: the list starts at 50 and the first row is at 71.
	 * The archive has no observer, so use the same point as the source run. */
	return state->top + (state->fontHeight == 8 ? 71 : state->borderTop + 64);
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
		state->minHeight = window->MinHeight;
		state->borderLeft = window->BorderLeft;
		state->borderRight = window->BorderRight;
		state->borderTop = window->BorderTop;
		state->borderBottom = window->BorderBottom;
		state->fontHeight = window->RPort->TxHeight;
		struct Task *owner = window->UserPort ? window->UserPort->mp_SigTask : NULL;
		state->hasUserPort = window->UserPort != NULL;
		state->requesting = window->FirstRequest != NULL;
		state->active = (window->Flags & WFLG_WINDOWACTIVE) != 0;
		state->trapsMenu = (window->Flags & WFLG_RMBTRAP) != 0;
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
static const char scanDialogMenuLabel[] = "Game Locations...";
static const char scanDialogTitle[] = "Game Locations";

/* A visible main window can precede its live menu strip on full-speed startup. */
static BOOL scanMenuReady(struct Screen *screen)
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
	return pressWindowMenuKey(io, screen, state, KEY_SCAN) && waitForScanDialog(screen) && pressScanDefault(io);
}

static BOOL scanRepositoriesExpectSuccess(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *state)
{
	return scanRepositories(io, screen, state) && dismissScanSuccess(io, screen, TRUE, 600);
}

static BOOL waitForSavedList(const char *text)
{
	BOOL found = FALSE;
	for (int retry = 0; retry < 100 && !found; retry++)
	{
		FILE *file = fopen("LauncherTest:" SNAPSHOT_NAME, "rb");
		if (file)
		{
			struct SnapshotRow row;
			if (skipSnapshotLocations(file))
				while (!found && readSnapshotRow(file, &row) == 1)
					found = !strcmp(row.title, text) || !strcmp(row.path, text);
			fclose(file);
		}
		Delay(5);
	}
	return found;
}

static BOOL waitForSavedGenre(const char *path, const char *genre)
{
	for (int retry = 0; retry < 100; retry++)
	{
		FILE *file = fopen("LauncherTest:" SNAPSHOT_NAME, "rb");
		if (file)
		{
			struct SnapshotRow row;
			int status = skipSnapshotLocations(file) ? readSnapshotRow(file, &row) : -1;
			while (status > 0)
			{
				if (!strcmp(row.path, path) && !strcmp(row.genre, genre))
				{
					fclose(file);
					return TRUE;
				}
				status = readSnapshotRow(file, &row);
			}
			fclose(file);
		}
		Delay(5);
	}
	printf("FAIL: saved list did not give %s genre %s\n", path, genre);
	return FALSE;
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
		if (!doubleClick(io, screen, nativeGameX(&main), nativeFirstRowY(&main)))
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

enum GroupIndex { GROUP_ALL, GROUP_FAVOURITES, GROUP_RECENTLY_PLAYED, GROUP_UNPLAYED, GROUP_HIDDEN };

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
		return choosePopup(io, screen, state->left + geometry.groupX,
			state->top + geometry.groupTop + geometry.groupHeight / 2,
			state->fontHeight + 3, previous, next);
	/* View is the first compact chooser. */
	return choosePopup(io, screen, state->left + state->width / 8,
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

/* The centre of Clear All as laid out. An older geometry record has no Clear line: Clear All ends the
 * chooser row, right-aligned with Search. */
static WORD nativeClearX(const struct WindowState *state)
{
	struct NativeGeometry geometry;
	if (!readNativeGeometry(state, &geometry))
		return -1;
	if (geometry.clearObserved)
		return state->left + geometry.clearLeft + geometry.clearWidth / 2;
	return state->left + geometry.searchLeft + geometry.searchWidth - 2 * state->fontHeight;
}

static WORD nativeClearY(const struct WindowState *state)
{
	struct NativeGeometry geometry;
	if (!readNativeGeometry(state, &geometry))
		return nativeChooserY(state);
	if (geometry.clearObserved)
		return state->top + geometry.clearTop + geometry.clearHeight / 2;
	return state->top + geometry.chipsetY;
}

/* Only the first rows: the whole library may not fit the window. */
static BOOL expectFirstHistoryRows(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *state, WORD rowHeight, const char *const *titles)
{
	WORD rowY = nativeFirstRowY(state);
	char expected[144];
	for (; *titles; titles++, rowY += rowHeight)
	{
		snprintf(expected, sizeof(expected), APP_DISPLAY_NAME " - %s", *titles);
		if (!click(io, screen, nativeGameX(state), rowY) || !expectTitle(screen, expected))
			return FALSE;
	}
	return TRUE;
}

/* Match the pacing of HISTORY_TITLE_SORT below. A row click can replace the
 * ListBrowser release event before the launcher reads the header click. */
static BOOL clickListHeader(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y)
{
	if (!click(io, screen, x, y))
		return FALSE;
	Delay(10);
	return TRUE;
}

enum HistoryAction { HISTORY_CHOOSE, HISTORY_PLAYERS_DOWN, HISTORY_TITLE_SORT, HISTORY_HIDDEN_KEY, HISTORY_CLEAR,
	HISTORY_SEARCH };

static BOOL exercisePlayHistory(struct IOStdReq *io, struct Screen *screen, struct WindowState *state,
	WORD rowHeight)
{
	/* Ranks 1, 2 and 6 are listed newest first. Rank 3 is hidden and rank 4 was removed. */
	static const char *const recent[] = { "Banshee", "Dune B", "Dune A", NULL };
	static const char *const recentByTitle[] = { "Banshee", "Dune A", "Dune B", NULL };
	/* The library's own sort is Players, most first: 7, 6, 5 and 4 players. */
	static const char *const allByPlayers[] = { "Dune Zero", "Arctic", "Dune B", "Banshee", NULL };
	static const char *const unplayed[] = { "Dune Zero", "Arctic", NULL };
	static const char *const hidden[] = { "Dune Hidden", NULL };
	static const char *const recentWithQuery[] = { "Dune B", "Dune A", NULL };
	static const char *const unplayedWithQuery[] = { "Dune Zero", NULL };
	if (!moveWindowDown(io, screen, state))
		return FALSE;

	/* Each step acts, then expects the selection it leaves and the rows. A header click keeps the row
	 * selected by the last check, Dune A, while every view change and Search clears the selection.
	 * Every way out of Recently Played after a temporary Title sort must restore the library's sort. */
	static const struct {
		enum HistoryAction action;
		enum GroupIndex group;
		const char *const *titles;
		BOOL firstRows;
		const char *label;
	} steps[] = {
		{ HISTORY_PLAYERS_DOWN, GROUP_ALL, allByPlayers, TRUE, "All Games under a reverse Players sort" },
		{ HISTORY_CHOOSE, GROUP_RECENTLY_PLAYED, recent, FALSE, "Recently Played newest first" },
		{ HISTORY_TITLE_SORT, GROUP_RECENTLY_PLAYED, recentByTitle, FALSE,
		  "Recently Played under a temporary Title sort" },
		{ HISTORY_CHOOSE, GROUP_ALL, allByPlayers, TRUE, "All Games by reverse Players again from the chooser" },
		{ HISTORY_CHOOSE, GROUP_UNPLAYED, unplayed, FALSE,
		  "Unplayed by reverse Players, with zero and negative counts" },
		{ HISTORY_CHOOSE, GROUP_RECENTLY_PLAYED, recent, FALSE, "Recently Played newest first again on re-entry" },
		{ HISTORY_TITLE_SORT, GROUP_RECENTLY_PLAYED, recentByTitle, FALSE,
		  "Recently Played under a second temporary Title sort" },
		{ HISTORY_HIDDEN_KEY, GROUP_HIDDEN, hidden, FALSE, "Hidden Games from Recently Played by Right Amiga+H" },
		{ HISTORY_HIDDEN_KEY, GROUP_ALL, allByPlayers, TRUE, "All Games by reverse Players again after Right Amiga+H" },
		{ HISTORY_CHOOSE, GROUP_RECENTLY_PLAYED, recent, FALSE, "Recently Played newest first a third time" },
		{ HISTORY_TITLE_SORT, GROUP_RECENTLY_PLAYED, recentByTitle, FALSE,
		  "Recently Played under a third temporary Title sort" },
		{ HISTORY_CLEAR, GROUP_ALL, allByPlayers, TRUE, "All Games by reverse Players again after Clear Filters" },
		{ HISTORY_CHOOSE, GROUP_RECENTLY_PLAYED, recent, FALSE, "Recently Played newest first a fourth time" },
		{ HISTORY_SEARCH, GROUP_RECENTLY_PLAYED, recentWithQuery, FALSE, "Recently Played with the Dune query" },
		{ HISTORY_CHOOSE, GROUP_UNPLAYED, unplayedWithQuery, FALSE, "Unplayed with the Dune query" },
		{ HISTORY_CHOOSE, GROUP_HIDDEN, hidden, FALSE, "Hidden Games with the Dune query" }
	};
	enum GroupIndex group = GROUP_ALL;
	for (int i = 0; i < sizeof(steps) / sizeof(steps[0]); i++)
	{
		BOOL acted;
		switch (steps[i].action)
		{
			case HISTORY_CHOOSE:
				acted = chooseGroup(io, screen, state, group, steps[i].group);
				break;
			case HISTORY_PLAYERS_DOWN:
				/* Ascending, then descending. */
				acted = click(io, screen, nativeHeaderX(state, 92), nativeHeaderY(state)) &&
					(Delay(30), click(io, screen, nativeHeaderX(state, 92), nativeHeaderY(state)));
				break;
			case HISTORY_TITLE_SORT:
				acted = click(io, screen, nativeHeaderX(state, 20), nativeHeaderY(state));
				break;
			case HISTORY_HIDDEN_KEY:
				acted = pressMenuKey(io, 0x25);
				break;
			case HISTORY_CLEAR:
				acted = click(io, screen, nativeClearX(state), nativeClearY(state));
				break;
			default:
				acted = searchForDune(io, screen, nativeSearchX(state), nativeSearchY(state));
				break;
		}
		if (!acted)
			return FALSE;
		Delay(10);
		group = steps[i].group;
		const char *expectedWindowTitle = steps[i].action == HISTORY_TITLE_SORT ? APP_DISPLAY_NAME " - Dune A" :
			APP_DISPLAY_NAME;
		if (!expectTitle(screen, expectedWindowTitle) ||
		    !(steps[i].firstRows ? expectFirstHistoryRows : expectHistoryRows)(io, screen, state, rowHeight,
			    steps[i].titles))
		{
			printf("FAIL: %s did not show the expected rows\n", steps[i].label);
			return FALSE;
		}
		printf("PASS: %s showed the expected rows\n", steps[i].label);
	}
	static const char *const allByTitle[] = { "Arctic", "Banshee", "Dune A", "Dune B", NULL };
	static const char *const recentReverseTitle[] = { "Dune B", "Dune A", "Banshee", NULL };
	static const char *const searchByTitle[] = { "Dune A", "Dune B", "Dune C", "Dune Tie", NULL };
	WORD titleX = nativeHeaderX(state, 20), headingY = nativeHeaderY(state);
	/* A temporary reverse Title sort must restore the library's forward Title sort on exit. */
	const char *stage = "initial All Games forward Title";
	if (!click(io, screen, nativeClearX(state), nativeClearY(state)) ||
	    !expectTitle(screen, APP_DISPLAY_NAME) || !clickListHeader(io, screen, titleX, headingY) ||
	    !expectFirstHistoryRows(io, screen, state, rowHeight, allByTitle))
		goto historyFailure;
	stage = "Recently Played forward Title";
	if (!chooseGroup(io, screen, state, GROUP_ALL, GROUP_RECENTLY_PLAYED) ||
	    !expectTitle(screen, APP_DISPLAY_NAME) ||
	    !clickListHeader(io, screen, titleX, headingY) ||
	    !expectHistoryRows(io, screen, state, rowHeight, recentByTitle))
		goto historyFailure;
	stage = "Recently Played reverse Title";
	if (!clickListHeader(io, screen, titleX, headingY) ||
	    !expectHistoryRows(io, screen, state, rowHeight, recentReverseTitle))
		goto historyFailure;
	stage = "restored All Games forward Title";
	if (!chooseGroup(io, screen, state, GROUP_RECENTLY_PLAYED, GROUP_ALL) ||
	    !expectTitle(screen, APP_DISPLAY_NAME) ||
	    !expectFirstHistoryRows(io, screen, state, rowHeight, allByTitle))
		goto historyFailure;
	stage = "Dune search after restoring forward Title";
	if (!searchForDune(io, screen, nativeSearchX(state), nativeSearchY(state)) ||
	    !expectTitle(screen, APP_DISPLAY_NAME) ||
	    !expectFirstHistoryRows(io, screen, state, rowHeight, searchByTitle))
		goto historyFailure;
	puts("PASS: leaving a temporary reverse Title sort restored forward Title filtering");
	if (!click(io, screen, state->left + 8, state->top + state->borderTop / 2))
		return FALSE;
	Delay(10);
	if (!snapshot(screen, state))
		return TRUE;
	puts("FAIL: launcher did not close after play-history filtering");
	return FALSE;

historyFailure:
	printf("FAIL: play-history stage %s\n", stage);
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

static void printWindowTitles(struct Screen *screen)
{
	ULONG lock = LockIBase(0);
	for (const struct Window *window = screen->FirstWindow; window; window = window->NextWindow)
		if (window->Title)
			puts(window->Title);
	UnlockIBase(lock);
}

static BOOL moveGuideInDepth(struct Screen *screen, const char *title, BOOL front)
{
	ULONG lock = LockIBase(0);
	struct Window *guide = screen->FirstWindow;
	while (guide && (!guide->Title || strcmp(guide->Title, title)))
		guide = guide->NextWindow;
	UnlockIBase(lock);
	if (!guide)
	{
		printf("FAIL: the guide '%s' was gone before it moved to the %s. Guest windows:\n",
		       title, front ? "front" : "back");
		printWindowTitles(screen);
		return FALSE;
	}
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
	{
		puts("FAIL: could not send the Help key");
		return FALSE;
	}
	struct WindowState guide;
	for (int attempt = 0; attempt < 75; attempt++)
	{
		if (snapshotWindow(screen, &guide, APP_DISPLAY_NAME " documentation") ||
		    snapshotWindow(screen, &guide, APP_FILE_STEM ".guide"))
		{
			puts("PASS: Help opened the packaged guide");
			if (parent)
			{
				if (!moveGuideInDepth(screen, guide.title, FALSE))
					return FALSE;
				if (!doubleClick(io, screen, parent->left + parent->width / 3, nativeFirstRowY(parent)) ||
				    !press(io, IECLASS_RAWKEY, 0x4d, FALSE) || !press(io, IECLASS_RAWKEY, 0x4d, TRUE))
				{
					puts("FAIL: could not send input to the launcher behind the guide");
					return FALSE;
				}
				if (!moveGuideInDepth(screen, guide.title, TRUE))
					return FALSE;
			}
			if (!click(io, screen, guide.left + 6, guide.top + guide.borderTop / 2))
			{
				puts("FAIL: could not click the guide's close gadget");
				return FALSE;
			}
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
	puts("FAIL: Help did not open the packaged guide. Guest windows:");
	printWindowTitles(screen);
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

#include "smoke_list_input.h"

static BOOL pickFirstMenuItem(struct IOStdReq *io, struct Screen *screen,
	const char *menuTitle, const char *itemLabel, char shortcut);
static BOOL pickMenuItemAt(struct IOStdReq *io, struct Screen *screen, const char *menuTitle,
	ULONG itemIndex, const char *itemLabel, char shortcut);

/* The quick edits name the way the selected game would change. The core fixture's only favourite is
 * Dune II and its only hidden game Dune Hidden. The selection is read from the window title the app
 * sets, so no selection expects the labels of an ordinary game. */
static void expectedQuickEditLabels(const struct Window *window, const char **favourite, const char **hide)
{
	const char *title = window && window->Title ? (const char *)window->Title : "";
	*favourite = strcmp(title, APP_DISPLAY_NAME " - Dune II") ? "Add to Favourites" : "Remove from Favourites";
	*hide = strcmp(title, APP_DISPLAY_NAME " - Dune Hidden") ? "Hide Game" : "Unhide Game";
}

static BOOL expectMainMenus(struct Screen *screen, const struct NativeGeometry *geometry, BOOL hidden)
{
	enum { ITEM_ANY, ITEM_DISABLED, ITEM_ENABLED, ITEM_SEPARATOR };
	static const struct {
		const char *label;
		const char *key;
		UBYTE state;
	} entries[][9] = {
		{ { APP_DISPLAY_NAME }, { "About...", GL_SHORTCUT_ABOUT }, { "Open Guide" }, { "Quit", GL_SHORTCUT_QUIT } },
		/* The two quick edit labels come from the selected game, below. */
		{ { "Game" }, { "Play" }, { NULL, NULL, ITEM_SEPARATOR }, { "", GL_SHORTCUT_FAVOURITE },
		  { "", GL_SHORTCUT_HIDE_GAME }, { NULL, NULL, ITEM_SEPARATOR },
		  { "Edit Game Details...", GL_SHORTCUT_EDIT_INFO },
		  { "Launch Options...", GL_SHORTCUT_LAUNCH_OPTIONS }, { "Open Drawer", GL_SHORTCUT_OPEN_DRAWER } },
		/* The core fixture selects a scanned game, so removal must be disabled. */
		{ { "Library" }, { scanDialogMenuLabel, GL_SHORTCUT_SCAN },
		  { "Add Standalone Game...", GL_SHORTCUT_ADD_GAME }, { "Remove Standalone Game...", NULL, ITEM_DISABLED },
		  { NULL, NULL, ITEM_SEPARATOR }, { "Import WHDLoad Database...", NULL, ITEM_ENABLED },
		  { NULL, NULL, ITEM_SEPARATOR }, { "Back Up Game Data...", NULL, ITEM_ENABLED },
		  { "Restore Game Data...", NULL, ITEM_ENABLED } },
		{ { "View" }, { "Show Details" }, { "Hidden Games", GL_SHORTCUT_HIDDEN_VIEW } },
		/* The settings workflow checks these checkmarks against the saved preferences. */
		{ { "Settings" }, { "Search as you type" }, { "Remember my view" }, { "Save play history before each launch" } },
	};
	ULONG lock = LockIBase(0);
	const struct Window *window = IntuitionBase->ActiveWindow;
	const struct Menu *menu = window && window->WScreen == screen ? window->MenuStrip : NULL;
	const char *quickEdits[2];
	expectedQuickEditLabels(window, &quickEdits[0], &quickEdits[1]);
	BOOL matches = TRUE;
	for (size_t group = 0; matches && group < sizeof(entries) / sizeof(entries[0]); group++)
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
			const char *label = group == 1 && (i == 3 || i == 4) ? quickEdits[i - 3] : entries[group][i].label;
			const char *key = entries[group][i].key;
			UBYTE state = entries[group][i].state;
			if (state == ITEM_SEPARATOR)
			{
				matches = item && item->ItemFill && !(item->Flags & (ITEMTEXT | COMMSEQ | ITEMENABLED));
				if (!matches)
				{
					printf("FAIL: expected a separator at %s item %lu\n", menu->MenuName, (unsigned long)i);
					break;
				}
				item = item->NextItem;
				continue;
			}
			if (!label)
				break;
			UWORD mask = ITEMTEXT | COMMSEQ | CHECKIT | MENUTOGGLE | CHECKED;
			UWORD flags = ITEMTEXT | (key ? COMMSEQ : 0);
			if (state != ITEM_ANY)
				mask |= ITEMENABLED;
			if (state == ITEM_ENABLED)
				flags |= ITEMENABLED;
			if (group == 3)
				flags |= CHECKIT | MENUTOGGLE | ((i == 1 ? geometry->detailsShown : hidden) ? CHECKED : 0);
			if (group == 4)
			{
				mask &= ~CHECKED;
				flags |= CHECKIT | MENUTOGGLE;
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

static BOOL waitForDetailsState(struct Screen *screen, int shown, struct NativeGeometry *geometry)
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
	printf("FAIL: the details toggle did not set pane state to %d (observed %d)\n", shown, geometry->detailsShown);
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
	const char *quickEdits[2];
	expectedQuickEditLabels(window, &quickEdits[0], &quickEdits[1]);
	/* Play, Add or Remove Favourite, Hide or Unhide, Edit Information, Launch Options and Open Drawer
	 * follow the selection. The separators after Play and Hide stay disabled. */
	for (UWORD index = 0; matches && index < 8; index++)
	{
		const struct MenuItem *item = ItemAddress(window->MenuStrip, FULLMENUNUM(1, index, NOSUB));
		BOOL separator = index == 1 || index == 4;
		matches = item && ((item->Flags & ITEMENABLED) != 0) == (enabled && !separator) &&
			((item->Flags & ITEMTEXT) != 0) == !separator;
		if (matches && (index == 2 || index == 3))
			matches = item->ItemFill && !strcmp(((const struct IntuiText *)item->ItemFill)->IText,
				quickEdits[index - 2]);
	}
	UnlockIBase(lock);
	if (!matches)
		printf("FAIL: expected all six Game commands %s, with their selection's labels and two separators\n",
			enabled ? "enabled" : "disabled");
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

static BOOL exerciseDetailsMenu(struct IOStdReq *io, struct Screen *screen, const struct NativeGeometry *opened)
{
	struct NativeGeometry current = *opened;
	for (int i = 0; i < 2; i++)
	{
		WORD listHeight = current.listHeight;
		/* Like a real menu drag, the pointer moves to the item with the right button held. */
		if (!pickMenuItemAt(io, screen, "View", 0, "Show Details", 0))
			return FALSE;
		if (!waitForDetailsState(screen, !current.detailsShown, &current))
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

static BOOL exerciseWindow(struct IOStdReq *io, struct Screen *screen, const char *mode, BOOL recovering)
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
	if (recovering && (!smokeStagingAbsent() || !captureSmokeList("startup", 0)))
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
	BOOL checkGameCommands = !mode[0];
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
		puts("PASS: Hidden Games view excluded deleted games and restored the normal list");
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
	/* Dune II, the favourite, offers Remove from Favourites before Dune [1] offers Add again. */
	if (!click(io, screen, x, firstRow + rowHeight) || !expectTitle(screen, APP_DISPLAY_NAME " - Dune II") ||
	    (checkGameCommands && !expectGameCommands(screen, TRUE)) ||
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
		if (!recovering)
		{
			if (!scanFixtureRepository(io, screen, SCAN_CANCEL) ||
			    !expectStableTitle(screen, APP_DISPLAY_NAME " - Dune [1]") ||
			    !click(io, screen, x, firstRow + 3 * rowHeight) ||
			    !expectStableTitle(screen, APP_DISPLAY_NAME " - Dune [1]"))
				return FALSE;
			puts("PASS: cancelling the requester left the saved list unchanged");
		}
		for (int scans = 0; scans < (recovering ? 1 : 2); scans++)
		{
			BOOL started = recovering ? scanRepositoriesExpectSuccess(io, screen, &state) :
				scanFixtureRepository(io, screen, scans ? SCAN_REPEAT : SCAN_ADD);
			if (!started || !expectTitle(screen, APP_DISPLAY_NAME) ||
			    !click(io, screen, x, firstRow + 4 * rowHeight) ||
			    !expectStableTitle(screen, APP_DISPLAY_NAME) ||
			    !click(io, screen, x, firstRow + 3 * rowHeight) ||
			    !expectTitle(screen, APP_DISPLAY_NAME " - Fixture Game"))
				return FALSE;
		}
		puts(recovering ? "PASS: scanned the configured games drawer once with no duplicate or .info row" :
		     "PASS: selected and scanned the games drawer twice with no duplicate or .info row");
		if (recovering)
			return captureSmokeList("scan-save", 1) && exitWorkflow(io, screen);
	}

	if (!searchForDune(io, screen, nativeSearchX(&state), searchY) ||
	    !click(io, screen, x, firstRow + 2 * rowHeight) ||
	    !expectStableTitle(screen, APP_DISPLAY_NAME) ||
	    (checkGameCommands && !expectGameCommands(screen, FALSE)))
		return FALSE;
	puts("PASS: hidden and deleted entries excluded");
	if (!click(io, screen, x, firstRow) || !expectTitle(screen, APP_DISPLAY_NAME " - Dune II") ||
	    (checkGameCommands && !expectGameCommands(screen, TRUE)) ||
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
	if (!settledNativeGeometry(screen, &resized, &compact) ||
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
		if (!exerciseDetailsMenu(io, screen, &compact) ||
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

#include "settings_input.h"
#include "game_edit_input.h"
#include "choice_input.h"
#include "search_keyboard_input.h"
#include "repositories_input.h"
#ifdef SMOKE_SCAN_OUTCOMES
#include "scan_outcomes_input.h"
#endif

static BOOL scanFixtureRepository(struct IOStdReq *io, struct Screen *screen, enum ScanStep step)
{
	static const char rows[] = "LauncherTest:Repository With Spaces\n";
	struct RepositoryState state;
	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, &state, step == SCAN_REPEAT ? rows : "", -1, FALSE,
	                           step == SCAN_REPEAT ? "reopen saved location" : "open empty Game Locations dialog"))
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

#include "preview_input.h"
#include "search_input.h"
#include "skipped_rows_input.h"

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
	    !click(io, screen, x, y) || !waitForGameEditMain(screen, &state, APP_DISPLAY_NAME " - " EDITED_INFO_TITLE))
		return FALSE;
	int positions[GE_INFO_COUNT][2];
	static const char *const persisted[] = {
		EDITED_INFO_TITLE, "143", "Updated Studio", "Fixture Developer", "1995", "3", "3"
	};
	if (!openGameInformationProbe(io, screen, positions) || !expectGameInformationValues(persisted))
		return FALSE;
	puts("PASS: restart reopened all seven saved information fields");
	if (!replaceGameEditField(io, screen, positions, GE_INFO_TITLE, EDITED_INFO_TITLE, "") ||
	    !chooseNestedGenre(io, screen, positions, GE_INFO_GENRE, 0, TRUE) ||
	    !replaceGameEditField(io, screen, positions, GE_INFO_PUBLISHER, "Updated Studio", "") ||
	    !replaceGameEditField(io, screen, positions, GE_INFO_DEVELOPER, "Fixture Developer", "") ||
	    !replaceGameEditField(io, screen, positions, GE_INFO_YEAR, "1995", "") ||
	    !chooseGameInfoOption(io, screen, positions, GE_INFO_PLAYERS, 3, 0) ||
	    !chooseGameInfoOption(io, screen, positions, GE_INFO_CHIPSET, 3, 0) ||
	    !clickGameEditControl(io, screen, positions, GE_INFO_SAVE) ||
	    !waitForGameEditClose(screen, editInfoTitle) ||
	    !captureSmokeList("clear-save", 1) ||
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
	BOOL viewMenu = readNativeGeometry(&state, &geometry);
	const char *stages[] = { "hidden", "restored" };
	for (unsigned i = 0; i < sizeof(stages) / sizeof(stages[0]); i++)
	{
		if (!pressMenuKey(io, 0x25))
			return FALSE;
		Delay(30);
		if (!recordRows(io, screen, &state, stages[i], 0, 0))
			return FALSE;
		/* recordRows leaves its last row selected. In Hidden Games that is Dune Hidden, whose Hide item
		 * must read Unhide Game. */
		if (i == 0 && (!expectTitle(screen, APP_DISPLAY_NAME " - Dune Hidden") ||
		    !expectGameCommands(screen, TRUE)))
			return FALSE;
		if (viewMenu && !expectMainMenus(screen, &geometry, i == 0))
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
	return pressMenuKey(io, KEY_SCAN) && waitForScanDialog(screen) && pressScanDefault(io) &&
	       dismissOfflineRepositoryWarning(io, screen);
}

static BOOL exerciseSavedRepositories(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState main;
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !waitForGameEditMain(screen, &main, APP_DISPLAY_NAME))
		return FALSE;
	if (!pickFirstMenuItem(io, screen, "Library", scanDialogMenuLabel, GL_SHORTCUT_SCAN[0]) ||
	    !waitForScanDialog(screen) || !pressScanDefault(io))
		return FALSE;
	printf("PASS: picked %s from Library\n", scanDialogMenuLabel);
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
		 waitForDetailsState(screen, TRUE, geometry));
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
		puts("FAIL: clicking Details opened the Game Locations dialog");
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
	    !waitForDetailsState(screen, FALSE, &geometry) ||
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
	FILE *file = fopen(SMOKE_LIST_PATH, "rb");
	struct SnapshotRow row;
	char entered[256];
	BOOL removed = file && readSnapshotHeader(file) && readSnapshotLocation(file, entered) == 0 &&
		readSnapshotRow(file, &row) == 0;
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

static BOOL exerciseRealRepositories(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState state;
	if (!waitForNativeList(screen, &state) || !expectTitle(screen, APP_DISPLAY_NAME))
		return FALSE;
	/* The matched A600 first scan already takes about 27 guest seconds. */
	if (!scanRepositoriesExpectSuccess(io, screen, &state) ||
	    !captureSmokeListWithin("scan-save", 1, 60))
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
	/* Workbench traps the menu button while it fills a new drawer, and ignores its close gadget until it finishes. */
	for (int retry = 0; !snapshotWindow(screen, &drawer, "edits") || drawer.trapsMenu; retry++)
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

/* uaelib call 82 changes or reads a WinUAE option, or delivers a named input event to the emulated port. */
typedef ULONG (*UAECommand)(ULONG, ULONG, const char *, ULONG, char *, ULONG);

static UAECommand findWinUAECommand(void)
{
	const ULONG addresses[] = { 0xF0FF60, 0xEFFF60, 0xDBFF60 };
	for (unsigned i = 0; i < sizeof(addresses) / sizeof(addresses[0]); i++)
	{
		const volatile UWORD *entry = (const volatile UWORD *)addresses[i];
		if (((entry[0] & 0xF000) == 0xA000 && entry[1] == 0x4E75) ||
		    (entry[0] == 0x4EB9 && entry[3] == 0x4E75))
			return (UAECommand)entry;
	}
	puts("FAIL: the WinUAE boot ROM command service is unavailable");
	return NULL;
}

static BOOL sendWinUAECommand(const char *argument)
{
	UAECommand command = findWinUAECommand();
	return command && !command(82, ~0UL, argument, 0, NULL, 0);
}

/* WinUAE accepts unknown options and applies known ones later, so wait until it reports the new value. */
static BOOL endWarpMode(void)
{
	static const char option[] = "warp";
	char value[16] = "";
	UAECommand command = findWinUAECommand();
	if (!command)
		return FALSE;
	command(82, ~0UL, "warp false", 0, NULL, 0);
	for (int retry = 0; retry < 100; retry++)
	{
		Delay(1);
		/* The first call selects the option. The second reads it. */
		command(82, ~0UL, option, sizeof(option) - 1, value, sizeof(value) - 1);
		value[0] = '\0';
		command(82, 0, option, sizeof(option) - 1, value, sizeof(value) - 1);
		if (!strcmp(value, "false"))
			return TRUE;
	}
	printf("FAIL: WinUAE did not return to normal speed (warp is '%s')\n", value);
	return FALSE;
}

static BOOL pulseWinUAEPort(const char *event)
{
	char argument[40];
	const volatile UWORD *joy1dat = (const volatile UWORD *)0xDFF00C;
	UWORD idle = *joy1dat;
	snprintf(argument, sizeof(argument), "%s 1", event);
	if (!sendWinUAECommand(argument))
		return FALSE;
	Delay(14);
	printf("%s: JOY1DAT %04x -> %04x\n", event, idle, *joy1dat);
	snprintf(argument, sizeof(argument), "%s 0", event);
	if (!sendWinUAECommand(argument))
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
	const char *itemLabel, char shortcut, BOOL enabled, struct FirstMenuTarget *target)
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
			UWORD expectedFlags = ITEMTEXT | (enabled ? ITEMENABLED : 0) | (shortcut ? COMMSEQ : 0);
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

static BOOL waitForMenuTargetAt(struct Screen *screen, const char *menuTitle, ULONG itemIndex,
	const char *itemLabel, char shortcut, BOOL enabled, struct FirstMenuTarget *target)
{
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		if (findMenuTargetAt(screen, menuTitle, itemIndex, itemLabel, shortcut, enabled, target))
			return TRUE;
		Delay(GAME_EDIT_POLL_TICKS);
	}
	printf("FAIL: menu '%s' item %lu did not become %s with '%s'\n",
		menuTitle, (unsigned long)itemIndex, enabled ? "ready" : "disabled", itemLabel);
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
	if (!waitForMenuTargetAt(screen, menuTitle, 0, itemLabel, shortcut, TRUE, &target))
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
	if (!waitForMenuTargetAt(screen, menuTitle, itemIndex, itemLabel, shortcut, TRUE, &target))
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

/* Choose the renamed CSV and expect the import's count result requester. */
static BOOL importRenamedCatalogue(struct IOStdReq *io, struct Screen *screen, const char *const *messages, size_t count)
{
	struct WindowState main, requester;
	return openMetadataRequester(io, screen, &requester) &&
		finishCommandPicker(io, screen, metadataPickerTitle, "A.csv", "") &&
		waitForCommandWindow(screen, &requester, metadataTitle, FALSE) &&
		expectCommandMessages(metadataResults, messages, count) &&
		pressRequesterDefault(io) && waitForImportList(screen, &main);
}

/*
 * The relaunched app loads the imported rows, so the same import finds nothing to fill and
 * writes nothing.
 */
static BOOL isMetadataImportMode(const char *mode)
{
	return !strcmp(mode, "metadata-import") || !strcmp(mode, "metadata-import-one") ||
		!strcmp(mode, "metadata-import-reopen") || !strcmp(mode, "metadata-import-one-reopen");
}

static BOOL exerciseMetadataImport(struct IOStdReq *io, struct Screen *screen, const char *mode)
{
	const BOOL one = !strncmp(mode, "metadata-import-one", 19);
	const char *messages[3] = {
		one ? "Updated 1 game.\tGames shown: 7" : "Updated 6 games.\tNo games in this view.",
		one ? "No games updated.\tGames shown: 7" : "No games updated.\tNo games in this view.",
		"No games updated.\tGames shown: 7"
	};
	struct WindowState main, requester;
	if (strstr(mode, "-reopen"))
	{
		if (!waitForImportList(screen, &main) || !importRenamedCatalogue(io, screen, messages, 3) ||
		    !captureSmokeList("metadata-reopen", 1))
			return FALSE;
		puts("PASS: after restart the same import reports no updates and writes nothing");
		return exitWorkflow(io, screen);
	}
	remove(metadataResults);
	if (!waitForImportList(screen, &main) ||
	    !openMetadataRequester(io, screen, &requester) ||
	    !finishCommandPicker(io, screen, metadataPickerTitle, NULL, NULL) ||
	    !waitForImportList(screen, &main) ||
	    !expectCommandMessages(metadataResults, NULL, 0) ||
	    !captureSmokeList("metadata-cancel", 0))
		return FALSE;
	if (!one && (!click(io, screen, nativeSearchX(&main), nativeSearchY(&main)) ||
	    !typeGameEditText(io, "zznomatch") || !gameEditKey(io, 0x44, 0)))
		return FALSE;
	if (!importRenamedCatalogue(io, screen, messages, 1) || !captureSmokeList("metadata-first", 1))
		return FALSE;
	puts("PASS: import picker Cancel is silent and the renamed CSV reports the updated count");
	if (!importRenamedCatalogue(io, screen, messages, 2))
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
	return pickMenuItemAt(io, screen, "Library", 6, "Back Up Game Data...", 0) &&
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
 * file and a matching filename elsewhere is allowed.
 */
static BOOL exerciseGameDataBackup(struct IOStdReq *io, struct Screen *screen, const char *mode)
{
	static const char failed[] = "Could not write the game data backup.";
	static const char alert[] = APP_DISPLAY_NAME " Error";
	static const char elsewhere[] = "RAM:" SNAPSHOT_NAME;
	static const char unrelated[] = "RAM:unrelated.csv";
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
	    !captureSmokeList("backup-cancel", 0))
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
	puts("PASS: Library > Back Up Game Data... prefills the filename and reports the number of backed-up games");
	if (!empty)
	{
		/* PROGDIR: is LauncherTest:, and the case-insensitive name reaches the same library file. */
		if (!backUpThroughMenu(io, screen, "LauncherTest:GAMES_DATA.SNAPSHOT", alert) ||
		    !waitForImportList(screen, &main) || !expectCommandMessages(backupResults, messages, 2))
			return FALSE;
		puts("PASS: choosing the saved game list through an equivalent path is refused");
		if (!backUpThroughLink(io, screen, "RAM:libraryalias.csv", SMOKE_LIST_PATH, alert) ||
		    !expectCommandMessages(backupResults, messages, 3) || !captureSmokeList("backup-refused", 0))
			return FALSE;
		puts("PASS: choosing the saved game list through a differently named soft link is refused");
	}
	else
	{
		if (!DeleteFile((STRPTR)SMOKE_LIST_PATH) ||
		    !backUpThroughMenu(io, screen, "PROGDIR:Games_Data.snapshot", alert) || !waitForImportList(screen, &main) ||
		    !expectCommandMessages(backupResults, messages, 2) || !fileAbsent(SMOKE_LIST_PATH))
		{
			puts("FAIL: the absent saved game list was not reserved");
			return FALSE;
		}
		puts("PASS: the saved game list name stays reserved in the program drawer before the file exists");
		if (!backUpThroughLink(io, screen, "RAM:alias.csv", SMOKE_LIST_PATH, alert) ||
		    !expectCommandMessages(backupResults, messages, 3) || !fileAbsent(SMOKE_LIST_PATH))
		{
			puts("FAIL: a dangling soft link reached the absent saved game list");
			return FALSE;
		}
		puts("PASS: a dangling soft link to the absent saved game list is refused");
		FILE *earlier = fopen(unrelated, "wb");
		if (!earlier || fputs("An earlier, longer backup that the new one replaces.\n", earlier) < 0 || fclose(earlier) ||
		    !backUpThroughLink(io, screen, "RAM:linked.csv", unrelated, backupTitle) ||
		    !expectCommandMessages(backupResults, messages, 4) || !fileHolds(unrelated, CSV_BACKUP_MARKER) ||
		    !DeleteFile((STRPTR)unrelated) || !fileAbsent(SMOKE_LIST_PATH))
		{
			puts("FAIL: a soft link to an unrelated existing file did not receive the backup");
			return FALSE;
		}
		puts("PASS: a soft link to an unrelated existing file receives the backup before the first save");
		if (!backUpThroughMenu(io, screen, elsewhere, backupTitle) || !waitForImportList(screen, &main) ||
		    !expectCommandMessages(backupResults, messages, 5) || !fileHolds(elsewhere, CSV_BACKUP_MARKER) ||
		    !DeleteFile((STRPTR)elsewhere))
		{
			puts("FAIL: a " SNAPSHOT_NAME " backup in another drawer was not written");
			return FALSE;
		}
		puts("PASS: a " SNAPSHOT_NAME " backup in another drawer is written");
	}
	if (!backUpThroughMenu(io, screen, "Missing/Backup.csv", alert) || !waitForImportList(screen, &main) ||
	    !expectCommandMessages(backupResults, messages, count))
		return FALSE;
	puts("PASS: a backup that cannot be created reports the write error");
	return exitWorkflow(io, screen);
}

static const char removalLibrary[] = SMOKE_LIST_PATH;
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
 * On PAL 640x256, Remove Location asks before changing the draft. Cancel keeps the location.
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
	const char *const *messages, size_t count, const char *stage, int saves)
{
	struct WindowState window, main;
	return pickMenuItemAt(io, screen, "Library", 7, "Restore Game Data...", 0) &&
		finishCommandPicker(io, screen, restorePickerTitle, file, "") &&
		(!file || (waitForCommandWindow(screen, &window, result, FALSE) && pressRequesterDefault(io))) &&
		waitForImportList(screen, &main) &&
		expectCommandMessages(restoreResults, messages, count) && captureSmokeList(stage, saves);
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

static BOOL exerciseGameDataRestore(struct IOStdReq *io, struct Screen *screen, const char *mode)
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
		    !restoreThroughMenu(io, screen, "Restore.csv", restoreTitle, messages, 5, "restore-reopen", 1))
			return FALSE;
		puts("PASS: after restart the same restore reports no updates and writes nothing");
		if (!restoreThroughMenu(io, screen, "Extra.csv", restoreTitle, messages, 6, "restore-extra", 2))
			return FALSE;
		puts("PASS: the reopened library saves a later restore");
		return exitWorkflow(io, screen);
	}
	remove(restoreResults);
	if (!expectFirstGame(io, screen, &main, "Ace [2]") ||
	    !restoreThroughMenu(io, screen, NULL, NULL, NULL, 0, "restore-cancel", 0))
		return FALSE;
	puts("PASS: restore picker Cancel changes nothing and shows no requester");
	if (!restoreThroughMenu(io, screen, "Wrong.csv", alert, messages, 1, "restore-wrong", 0) ||
	    !restoreThroughMenu(io, screen, "Broken.csv", alert, messages, 2, "restore-broken", 0))
		return FALSE;
	puts("PASS: a file without the backup marker and a backup with a malformed row change nothing");
	if (!restoreThroughMenu(io, screen, "Restore.csv", restoreTitle, messages, 3, "restore-first", 1) ||
	    !expectFirstGame(io, screen, &main, "Ace"))
		return FALSE;
	puts("PASS: Library > Restore Game Data... saves once and reports each changed game");
	if (!restoreThroughMenu(io, screen, "Restore.csv", restoreTitle, messages, 4, "restore-repeat", 1))
		return FALSE;
	puts("PASS: repeating the restore reports no updates and writes nothing");
	return exitWorkflow(io, screen);
}

struct LocaleFixture
{
	const char *menu;
	const char *play;
};

static const struct LocaleFixture localeFixtures[] = {
	{ "Game", "Play" },
	{ "Jeu", "Lancer le jeu s\351lectionn\351" },
	{ "Spiel", "Gew\344hltes Spiel starten" },
};

static BOOL exerciseLocale(struct IOStdReq *io, struct Screen *screen,
	const struct LocaleFixture *fixture, BOOL workbenchStart)
{
	struct WindowState state;
	if (!waitForGameEditMain(screen, &state, APP_DISPLAY_NAME) ||
	    !checkLaunchMode(screen, &state, workbenchStart) ||
	    !click(io, screen, state.left + state.width / 2, state.top + state.borderTop / 2))
		return FALSE;
	/* The library starts with no selection, so the app disables its game commands. */
	struct FirstMenuTarget target;
	if (!waitForMenuTargetAt(screen, fixture->menu, 0, fixture->play, 0, FALSE, &target))
		return FALSE;
	printf("PASS: '%s' is translated and disabled with no game selected\n", fixture->play);
	return exitWorkflow(io, screen);
}

#include "scan_bench_input.h"
#include "ui_perf_input.h"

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
	if (!strcmp(mode, "normal-speed"))
		return endWarpMode() ? 0 : 10;
	if (!strcmp(mode, "ui-startup-files"))
		return argc == 3 && checkUiStartupFiles(argv[2]) ? 0 : 10;
	BOOL skipped = !strcmp(mode, "skipped-rows");
	BOOL saveOnExit = skipped && argc == 3 && !strcmp(argv[2], "save-on-exit");
	if (skipped && (argc != 2 + saveOnExit || !smokeListPresent()))
		return 10;
	BOOL recovering = !strcmp(mode, "scan") && argc >= 3;
	if (recovering && (argc != 3 || strcmp(argv[2], "recover")))
		return 10;
	if (!strcmp(mode, "game-edit") || !strcmp(mode, "game-edit-title-instance") ||
	    isMetadataImportMode(mode) ||
	    !strcmp(mode, "game-data-backup") || !strcmp(mode, "game-data-backup-empty") ||
	    !strcmp(mode, "game-data-restore") || !strcmp(mode, "game-data-restore-reopen") ||
	    !strcmp(mode, "edit-reopen") || !strcmp(mode, "real-repositories") ||
	    !strcmp(mode, "live-search") || !strcmp(mode, "enter-search"))
		if (argc != 2 || !smokeListPresent())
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
#ifdef SMOKE_WAIT_FOR_WINDOW
		if (!waitForSmokeWindow(screen))
			puts("FAIL: the native smoke window did not become ready");
		else
#endif
		if (argc == 4 && !strcmp(mode, "native-launch") && !strcmp(argv[2], "whdload") &&
		    !strcmp(argv[3], "search"))
			passed = exerciseKeyboardLaunch(io, screen);
		else if (argc >= 3 && (!strcmp(mode, "native-launch") || !strcmp(mode, "packaged-launch") ||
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
			passed = exerciseGameEdit(io, screen);
		else if (!strcmp(mode, "game-edit-title-instance"))
			passed = exerciseGameEditInstanceTitle(io, screen);
		else if (isMetadataImportMode(mode))
			passed = exerciseMetadataImport(io, screen, mode);
		else if (!strcmp(mode, "game-data-backup") || !strcmp(mode, "game-data-backup-empty"))
			passed = exerciseGameDataBackup(io, screen, mode);
		else if (!strcmp(mode, "game-data-restore") || !strcmp(mode, "game-data-restore-reopen"))
			passed = exerciseGameDataRestore(io, screen, mode);
		else if (!strcmp(mode, "location-removal"))
			passed = exerciseLocationRemoval(io, screen);
		else if (!strcmp(mode, "location-removal-reopen"))
			passed = exerciseLocationRemovalReopen(io, screen);
		else if (!strcmp(mode, "hidden-genres"))
			passed = exerciseHiddenGenres(io, screen);
		else if (skipped)
			passed = exerciseSkippedRows(io, screen, saveOnExit);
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
			passed = exerciseRealRepositories(io, screen);
		else if (!strcmp(mode, "scan-bench"))
			passed = exerciseScanBench(port, io, screen, argc, argv);
		else if (argc == 3 && (!strcmp(mode, "ui-startup") || !strcmp(mode, "ui-startup-launch")))
		{
			char *end;
			ULONG rows = strtoul(argv[2], &end, 10);
			passed = end != argv[2] && !*end && rows <= UI_STARTUP_MAX_ROWS &&
				exerciseUiStartup(io, screen, rows, !strcmp(mode, "ui-startup-launch"));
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
			passed = exerciseWindow(io, screen, mode, recovering);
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
