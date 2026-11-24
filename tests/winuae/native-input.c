/* Drive the normal iGame executable through Intuition on the test guest. */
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

struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;

enum { KEY_QUIT = 0x10, KEY_SCAN = 0x13, KEY_RETURN = 0x44 };

struct WindowState
{
	WORD left, top, width, height;
	WORD borderTop, borderBottom, fontHeight, minWidth;
	BOOL hasUserPort, requesting;
	UBYTE ownerType;
	BPTR ownerCli;
	struct Task *owner;
	char ownerName[144];
	char title[144];
};

/* Measured on Topaz 8 and on the previous 11-pixel Workbench font. */
static BOOL nativeLayoutCalibrated(const struct WindowState *state)
{
	return state->width == 567 && ((state->fontHeight == 8 && state->height == 358) ||
		(state->fontHeight == 11 && state->height == 367));
}

static WORD nativeFirstRowY(const struct WindowState *state)
{
	return state->top + state->borderTop + (state->fontHeight == 8 ? 50 : 64);
}

static WORD nativeRowHeight(const struct WindowState *state)
{
	return state->fontHeight == 8 ? 8 : state->fontHeight + 3;
}

static WORD nativeHeaderY(const struct WindowState *state)
{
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
		    (strcmp(window->Title, "iGame") && strncmp(window->Title, "iGame - ", 8) &&
		     strcmp(window->Title, "iGame 68K") && strncmp(window->Title, "iGame 68K - ", 12)))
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
		state->owner = owner;
		state->ownerType = owner ? owner->tc_Node.ln_Type : 0;
		state->ownerCli = state->ownerType == NT_PROCESS ? ((struct Process *)owner)->pr_CLI : 0;
		snprintf(state->ownerName, sizeof(state->ownerName), "%s",
		         owner && owner->tc_Node.ln_Name ? owner->tc_Node.ln_Name : "");
		if (!requester && !strncmp(window->Title, "iGame 68K", 9))
			snprintf(state->title, sizeof(state->title), "iGame%s", window->Title + 9);
		else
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
			puts("Resolved the iGame window's DOS process after it became visible");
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

static BOOL enterSearch(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y,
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
	return expectTitle(screen, "iGame");
}

static BOOL searchForDune(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y)
{
	const UWORD keys[] = { 0x22, 0x16, 0x36, 0x12, 0x44 };
	return enterSearch(io, screen, x, y, keys, sizeof(keys) / sizeof(keys[0]));
}

static WORD nativeHeaderX(const struct WindowState *state, WORD percent)
{
	return state->left + 6 + (state->width / 2 - 14) * percent / 100;
}

static BOOL scanRepositories(struct IOStdReq *io, struct Screen *screen, const struct WindowState *state);

static BOOL selectRepository(struct IOStdReq *io, struct Screen *screen, const struct WindowState *main,
	BOOL cancel)
{
	static const char requesterTitle[] = "Scan Repositories";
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
		/* Keep the ASL buttons on screen when the larger iGame window was moved down. */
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
	return pressWindowMenuKey(io, screen, state, KEY_SCAN);
}

static BOOL waitForSavedList(const char *text)
{
	BOOL found = FALSE;
	for (int retry = 0; retry < 100 && !found; retry++)
	{
		FILE *file = fopen("IGAMETEST:gameslist.csv", "r");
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

static BOOL exerciseMui(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState state;
	for (int retry = 0; !snapshot(screen, &state); retry++)
	{
		if (retry == 150)
		{
			puts("FAIL: MUI iGame window did not open");
			return FALSE;
		}
		Delay(5);
	}
	Delay(50); /* The MUI window opens before app_start has finished loading. */
	if (!scanRepositories(io, screen, &state) || !waitForSavedList("Repository Fixture"))
	{
		puts("FAIL: MUI scan did not save the fixture title");
		return FALSE;
	}
	puts("PASS: MUI scan updated its saved list");
	if (!click(io, screen, state.left + 8, state.top + state.borderTop / 2))
		return FALSE;
	for (int retry = 0; retry < 50; retry++)
	{
		if (!snapshot(screen, &state))
		{
			puts("PASS: MUI Close gadget exited cleanly");
			return TRUE;
		}
		Delay(5);
	}
	puts("FAIL: MUI Close gadget left the window open");
	return FALSE;
}

static BOOL expectLaunchError(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *main, BOOL mui)
{
	struct WindowState error;
	for (int retry = 0; retry < 50; retry++)
	{
		if (snapshotWindow(screen, &error, mui ? "iGame" : "iGame error") &&
		    (!mui || error.width != main->width || error.height != main->height))
		{
			if (!click(io, screen, error.left + error.width / 2,
			           error.top + error.height - error.borderBottom - 8))
				return FALSE;
			Delay(10);
			puts("PASS: iGame reported the launch error");
			return TRUE;
		}
		Delay(5);
	}
	puts("FAIL: iGame did not show a launch error");
	return FALSE;
}

static BOOL exercisePackagedGuide(struct IOStdReq *io, struct Screen *screen, const struct WindowState *parent);

static BOOL exerciseRealWHDLoad(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState window;
	if (!expectTitle(screen, "iGame") || !snapshot(screen, &window))
		return FALSE;
	Delay(25);
	WORD x = window.left + window.width / 3;
	WORD y = nativeFirstRowY(&window);
	if (!doubleClick(io, screen, x, y))
		return FALSE;

	/* WHDLoad stops Workbench tasks while the slave has control. */
	for (int retry = 0; retry < 200; retry++)
	{
		struct WindowState error;
		if (snapshotWindow(screen, &error, "iGame error"))
		{
			puts("FAIL: iGame reported a real WHDLoad launch error");
			return FALSE;
		}
		FILE *marker = fopen("IGAMETEST:whdload-return.txt", "r");
		if (marker)
		{
			BOOL completed = fgetc(marker) != EOF;
			fclose(marker);
			if (completed)
			{
				Delay(25);
				if (!expectTitle(screen, "iGame - Sqrxz") ||
				    snapshotWindow(screen, &error, "iGame error") ||
				    !pressWindowMenuKey(io, screen, &window, KEY_QUIT))
					return FALSE;
				for (int attempt = 0; attempt < 50; attempt++)
				{
					if (!snapshot(screen, &window))
					{
						puts("PASS: WHDLoad returned to iGame and Quit closed its window");
						return TRUE;
					}
					Delay(5);
				}
				puts("FAIL: iGame did not close after WHDLoad returned");
				return FALSE;
			}
		}
		Delay(5);
	}
	puts("FAIL: WHDLoad did not run its cleanup script");
	return FALSE;
}

static BOOL exerciseLaunch(struct IOStdReq *io, struct Screen *screen, const char *mode,
	const char *scenario, BOOL workbenchStart)
{
	BOOL reference = !strcmp(mode, "reference-launch");
	BOOL mui = reference || !strcmp(mode, "mui-launch");
	struct WindowState main;
	for (int retry = 0; !snapshot(screen, &main); retry++)
	{
		if (retry == 150)
		{
			puts("FAIL: iGame window did not open for launch test");
			return FALSE;
		}
		Delay(5);
	}
	if (workbenchStart && !checkLaunchMode(screen, &main, TRUE))
		return FALSE;
	if (workbenchStart)
		puts("PASS: iGame started as a Workbench process");
	Delay(50);
	if (!strcmp(mode, "packaged-launch") && !exercisePackagedGuide(io, screen, &main))
		return FALSE;
	WORD x = main.left + main.width / 3;
	WORD y = nativeFirstRowY(&main);
	if (mui)
	{
		/* Startup puts the keyboard focus on the game list. */
		if (!press(io, IECLASS_RAWKEY, 0x4d, FALSE) ||
		    !press(io, IECLASS_RAWKEY, 0x4d, TRUE) ||
		    !press(io, IECLASS_RAWKEY, KEY_RETURN, FALSE) ||
		    !press(io, IECLASS_RAWKEY, KEY_RETURN, TRUE))
			return FALSE;
	}
	else if (!strcmp(scenario, "workbench"))
	{
		if (!doubleClick(io, screen, x, y))
			return FALSE;
	}
	else if (!click(io, screen, x, y) || !expectTitle(screen, "iGame - Launch Fixture") ||
	         !press(io, IECLASS_RAWKEY, KEY_RETURN, FALSE) ||
	         !press(io, IECLASS_RAWKEY, KEY_RETURN, TRUE))
		return FALSE;

	if (!strcmp(scenario, "missing") ||
	    (!reference && (!strcmp(scenario, "failed") || !strcmp(scenario, "no-icon"))))
	{
		if (!expectLaunchError(io, screen, &main, mui))
			return FALSE;
	}
	else if (reference && !strcmp(scenario, "no-icon"))
		Delay(50);
	else
	{
		BOOL launched = FALSE;
		for (int retry = 0; retry < 50 && !launched; retry++)
		{
			FILE *log = fopen("IGAMETEST:launch.log", "r");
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
			printf("FAIL: no launch from %s window at %d,%d (%dx%d)\n",
			       mui ? "MUI" : "ReAction", main.left, main.top, main.width, main.height);
			return FALSE;
		}
		puts("PASS: iGame started the fixture launcher");
	}

	if (!click(io, screen, main.left + 8, main.top + main.borderTop / 2))
		return FALSE;
	for (int retry = 0; retry < 50; retry++)
	{
		if (!snapshot(screen, &main))
			return TRUE;
		Delay(5);
	}
	puts("FAIL: iGame did not close after launch");
	return FALSE;
}

static BOOL exerciseSort(struct IOStdReq *io, struct Screen *screen, struct WindowState *state,
	WORD firstRow, WORD rowHeight)
{
	static const char *titles[] = {
		"iGame - Alpha Mission", "iGame - Beta Arcade", "iGame - Dune II",
		"iGame - Dune [1]", "iGame - alpha Rally"
	};
	/* Row orders observed after the same sequence of clicks in the MUI 68k reference. */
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
	WORD rowX = state->left + state->width / 3;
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
		printf("PASS: %s matches MUI\n", steps[i].label);
	}
	if (!click(io, screen, nativeHeaderX(state, 92), headingY) ||
	    !searchForDune(io, screen, rowX, state->top + state->borderTop + 8) ||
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
	puts("FAIL: iGame did not close after sorting");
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
	WORD x = state->left + state->width / 3;
	WORD headingY = nativeHeaderY(state);
	const char *dune = "iGame - Dune [1]";
	const char *duneII = "iGame - Dune II";
	const char *all[] = { "iGame - Alpha Mission", dune, "iGame - Beta Arcade", "iGame - Dune Arcade", duneII };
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
	if (!chooseGroup(io, screen, state, GROUP_ALL, GROUP_FAVOURITES) || !expectTitle(screen, "iGame") ||
	    !click(io, screen, x, firstRow) || !expectTitle(screen, "iGame - Alpha Mission") ||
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

	if (!chooseGroup(io, screen, state, GROUP_FAVOURITES, GROUP_ALL) || !expectTitle(screen, "iGame") ||
	    !click(io, screen, x, firstRow) || !expectTitle(screen, dune) ||
	    !click(io, screen, x, firstRow + rowHeight) || !expectTitle(screen, "iGame - Dune Arcade") ||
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
	puts("FAIL: iGame did not close after filtering");
	return FALSE;
}

static BOOL expectHistoryRows(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *state, WORD rowHeight, const char *const *titles)
{
	WORD rowX = state->left + state->width / 3;
	WORD rowY = nativeFirstRowY(state);
	char expected[144] = "iGame";
	for (; *titles; titles++, rowY += rowHeight)
	{
		snprintf(expected, sizeof(expected), "iGame - %s", *titles);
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
		if (i == 4 && !searchForDune(io, screen, state->left + state->width / 3,
		                           state->top + state->borderTop + 8))
			return FALSE;
		if (!expectTitle(screen, "iGame") || !expectHistoryRows(io, screen, state, rowHeight, states[i].titles))
		{
			printf("FAIL: %s did not match the MUI reference\n", states[i].label);
			return FALSE;
		}
		printf("PASS: %s matches MUI\n", states[i].label);
	}
	if (!click(io, screen, state->left + 8, state->top + state->borderTop / 2))
		return FALSE;
	Delay(10);
	if (!snapshot(screen, state))
		return TRUE;
	puts("FAIL: iGame did not close after play-history filtering");
	return FALSE;
}

static BOOL setParityStep(const char *name)
{
	for (int retry = 0; retry < 25; retry++)
	{
		/* The MUI observer may have the step file open for reading. */
		FILE *file = fopen("IGAMETEST:parity-step.txt", "w");
		if (file)
		{
			fputs(name, file);
			return fclose(file) == 0;
		}
		Delay(2);
	}
	printf("FAIL: could not stage the %s comparison step\n", name);
	return FALSE;
}

static BOOL recordParityWindow(const struct WindowState *state)
{
	FILE *out = fopen("IGAMETEST:parity-window.txt", "w");
	if (!out)
		return FALSE;
	fprintf(out, "%d %d\n", state->width, state->height);
	return fclose(out) == 0;
}

static BOOL recordNativeRows(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *window, const char *stage, WORD genre, WORD chipset)
{
	char titles[5][128];
	char previous[144] = "iGame";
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
		if (strncmp(row.title, "iGame - ", 8))
			return FALSE;
		strncpy(titles[count], row.title + 8, sizeof(titles[count]) - 1);
		titles[count][sizeof(titles[count]) - 1] = '\0';
		strcpy(previous, row.title);
	}
	/* The comparison fixtures fit in the visible list and always have an empty row. */
	if (count == sizeof(titles) / sizeof(titles[0]))
	{
		printf("FAIL: %s exceeded the visible row limit\n", stage);
		return FALSE;
	}
	FILE *trace = fopen("IGAMETEST:parity-rows.tsv", "a");
	if (!trace)
		return FALSE;
	fprintf(trace, "%s\t%d\t%d\t%d", stage, genre, chipset, count);
	for (int i = 0; i < count; i++)
		fprintf(trace, "\t%s", titles[i]);
	fputc('\n', trace);
	return fclose(trace) == 0;
}

static BOOL chooseMuiChipset(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y,
	WORD previous, WORD next)
{
	/* The Show All stage follows the last choice and wraps with one click. */
	WORD clicks = next ? next - previous : 1;
	for (WORD i = 0; i < clicks; i++)
	{
		if (!click(io, screen, x, y))
			return FALSE;
		Delay(5);
	}
	return TRUE;
}

static BOOL scanChipsetFixture(struct IOStdReq *io, struct Screen *screen, const struct WindowState *state,
	BOOL mui)
{
	if (SystemTagList("C:Copy IGAMETEST:gameslist.csv IGAMETEST:before-scan.csv", NULL) != 0 ||
	    !(mui ? scanRepositories(io, screen, state) : selectRepository(io, screen, state, FALSE)) ||
	    !waitForSavedList(";\"CDTV\";"))
	{
		puts("FAIL: chipset scan did not save the updated CDTV value");
		return FALSE;
	}
	Delay(20);
	return TRUE;
}

static BOOL exerciseParity(struct IOStdReq *io, struct Screen *screen, BOOL mui, BOOL compareChipset)
{
	struct WindowState state;
	for (int retry = 0; !snapshot(screen, &state); retry++)
	{
		if (retry == 150)
		{
			puts("FAIL: iGame did not open for the filter comparison");
			return FALSE;
		}
		Delay(5);
	}
	Delay(50);
	if (!snapshot(screen, &state))
		return FALSE;
	if (!recordParityWindow(&state))
		return FALSE;
	if (!mui && compareChipset && !moveWindowDown(io, screen, &state))
		return FALSE;
	WORD playersX = nativeHeaderX(&state, 92);
	WORD headerY = nativeHeaderY(&state);
	WORD genreX = state.left + state.width - 52;
	WORD chipsetX = genreX;
	WORD chipsetY = nativeChooserY(&state);
	WORD firstGenreY = nativeFirstRowY(&state);
	WORD genreHeight = nativeRowHeight(&state);
	WORD queryX = state.left + state.width / 3;
	WORD queryY = state.top + state.borderTop + 8;
	WORD groupX = 0, groupY = 0;
	if (mui)
	{
		long x[5], y[5], width[5], height[5];
		FILE *rects = fopen("IGAMETEST:parity-rects.txt", "r");
		if (!rects)
			return FALSE;
		for (int i = 0; i < 5; i++)
		{
			if (fscanf(rects, "%ld %ld %ld %ld", &x[i], &y[i], &width[i], &height[i]) != 4)
			{
				fclose(rects);
				return FALSE;
			}
		}
		fclose(rects);
		playersX = state.left + x[0] + width[0] * 92 / 100;
		headerY = state.top + y[0] + 6;
		groupX = state.left + x[1] + 12;
		groupY = state.top + y[1] + height[1] / 2;
		queryX = state.left + x[2] + width[2] / 2;
		queryY = state.top + y[2] + height[2] / 2;
		genreX = state.left + x[3] + width[3] / 3;
		firstGenreY = state.top + y[3] + 8;
		genreHeight = state.fontHeight + 1;
		chipsetX = state.left + x[4] + 12;
		chipsetY = state.top + y[4] + height[4] / 2;
	}
	else if (!nativeLayoutCalibrated(&state))
	{
		printf("FAIL: filter calibration mismatch: %dx%d, font height %d\n",
		       state.width, state.height, state.fontHeight);
		return FALSE;
	}
	if (!click(io, screen, playersX, headerY))
		return FALSE;
	Delay(10);

	const UWORD query[] = { 0x17, 0x17, 0x44 }; /* ii, Return */
	const UWORD clear[] = { 0x41, 0x41, 0x44 }; /* Backspace twice, Return */
	struct FilterStep {
		const char *name;
		WORD genre, chipset;
		BOOL selectFavourites;
		const UWORD *keys;
		size_t keyCount;
	};
	const struct FilterStep genreSteps[] = {
		{ "strategy", 2, 0, FALSE, NULL, 0 },
		{ "favourites", 2, 0, TRUE, NULL, 0 },
		{ "query", 2, 0, FALSE, query, sizeof(query) / sizeof(query[0]) },
		{ "unknown", 3, 0, FALSE, clear, sizeof(clear) / sizeof(clear[0]) },
		{ "unused", 4, 0, FALSE, NULL, 0 },
		{ "lowercase", 5, 0, FALSE, NULL, 0 },
		{ "arcade", 1, 0, FALSE, NULL, 0 },
	};
	const struct FilterStep chipsetSteps[] = {
		{ "ecs", 0, 1, FALSE, NULL, 0 },
		{ "aga", 0, 2, FALSE, NULL, 0 },
		{ "strategy", 3, 2, FALSE, NULL, 0 },
		{ "favourites", 3, 2, TRUE, NULL, 0 },
		{ "query", 3, 2, FALSE, query, sizeof(query) / sizeof(query[0]) },
		{ "lowercase", 0, 3, FALSE, clear, sizeof(clear) / sizeof(clear[0]) },
		{ "ocs", 0, 4, FALSE, NULL, 0 },
		{ "hidden-only", 0, 5, FALSE, NULL, 0 },
		{ "all", 2, 0, FALSE, NULL, 0 },
		{ "before-scan", 2, 2, FALSE, NULL, 0 },
		{ "after-scan", 0, 2, FALSE, NULL, 0 },
		{ "stale", 0, 4, FALSE, NULL, 0 },
		{ "scanned", 0, 6, FALSE, NULL, 0 },
	};
	const struct FilterStep *steps = compareChipset ? chipsetSteps : genreSteps;
	size_t stepCount = compareChipset ? sizeof(chipsetSteps) / sizeof(chipsetSteps[0]) :
		sizeof(genreSteps) / sizeof(genreSteps[0]);
	WORD genre = 0, chipset = 0;
	for (size_t i = 0; i < stepCount; i++)
	{
		if (mui && !setParityStep(steps[i].name))
			return FALSE;
		if (steps[i].selectFavourites &&
		    !(mui ? click(io, screen, groupX, groupY) :
			    chooseGroup(io, screen, &state, GROUP_ALL, GROUP_FAVOURITES)))
			return FALSE;
		if (steps[i].keys && !enterSearch(io, screen, queryX, queryY, steps[i].keys, steps[i].keyCount))
			return FALSE;
		if (compareChipset && !strcmp(steps[i].name, "after-scan"))
		{
			if (!scanChipsetFixture(io, screen, &state, mui))
				return FALSE;
			/* The scan returns Genre to Show All and retains the chipset index. */
			genre = 0;
		}
		if (genre != steps[i].genre &&
		    !click(io, screen, genreX, firstGenreY + steps[i].genre * genreHeight))
			return FALSE;
		if (chipset != steps[i].chipset &&
		    !(mui ? chooseMuiChipset(io, screen, chipsetX, chipsetY, chipset, steps[i].chipset) :
			    choosePopup(io, screen, chipsetX, chipsetY, state.fontHeight + 3, chipset, steps[i].chipset)))
			return FALSE;
		genre = steps[i].genre;
		chipset = steps[i].chipset;
		Delay(20);
		if (!mui && !recordNativeRows(io, screen, &state, steps[i].name, genre, chipset))
		{
			printf("FAIL: could not record the %s filter state\n", steps[i].name);
			return FALSE;
		}
	}
	if (!click(io, screen, state.left + 8, state.top + state.borderTop / 2))
		return FALSE;
	Delay(20);
	return !snapshot(screen, &state);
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
		if (snapshotWindow(screen, &guide, "iGame 68K documentation") ||
		    snapshotWindow(screen, &guide, "iGame.guide"))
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
				FILE *launch = fopen("IGAMETEST:launch.log", "r");
				if (launch)
				{
					fclose(launch);
					puts("FAIL: guide close replayed a queued parent launch");
					return FALSE;
				}
				if (!expectStableTitle(screen, "iGame"))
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

static BOOL checkListHighlights(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *state, WORD firstRow, WORD rowHeight, WORD searchY)
{
	/* The default fixture lists All genres, Adventure, Arcade, then Strategy. */
	WORD gameX = state->left + state->width / 4;
	WORD genreX = state->left + state->width - 52;
	WORD strategyY = firstRow + 3 * rowHeight;
	WORD titleX = state->left + state->width / 2;
	WORD titleY = state->top + state->borderTop / 2;
	struct RastPort *raster = &screen->RastPort;
	if (!movePointer(io, screen, titleX, titleY))
		return FALSE;
	Delay(10);
	/* Sample the row centre with the pointer out of the way. */
	LONG genreBackground = ReadPixel(raster, genreX, strategyY);
	if (!click(io, screen, genreX, strategyY) || !movePointer(io, screen, titleX, titleY))
		return FALSE;
	Delay(10);
	LONG genreHighlight = ReadPixel(raster, genreX, strategyY);

	LONG gameBackground = ReadPixel(raster, gameX, firstRow);
	if (!click(io, screen, gameX, firstRow) || !expectTitle(screen, "iGame - Dune [1]") ||
	    !movePointer(io, screen, titleX, titleY))
		return FALSE;
	Delay(10);
	LONG gameHighlight = ReadPixel(raster, gameX, firstRow);

	if (!click(io, screen, gameX, searchY))
		return FALSE;
	Delay(10);
	LONG gameUnfocused = ReadPixel(raster, gameX, firstRow);
	LONG genreUnfocused = ReadPixel(raster, genreX, strategyY);
	BOOL gameVisible = gameBackground >= 0 && gameHighlight >= 0 && gameUnfocused >= 0 &&
		gameBackground != gameHighlight && gameBackground != gameUnfocused;
	BOOL genreVisible = genreBackground >= 0 && genreHighlight >= 0 && genreUnfocused >= 0 &&
		genreBackground != genreHighlight && genreBackground != genreUnfocused;
	if (!gameVisible)
		puts("FAIL: the selected game row did not stay highlighted");
	if (!genreVisible)
		puts("FAIL: the selected genre row did not stay highlighted");
	if (!gameVisible || !genreVisible)
		return FALSE;

	puts("PASS: the selected game and genre rows stayed highlighted after focus moved");
	return click(io, screen, genreX, firstRow) && expectTitle(screen, "iGame");
}

static BOOL selectAcrossDivider(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *state, WORD firstRow)
{
	WORD divider = state->left + state->width / 2;
	WORD handleY = state->top + state->height / 2;
	WORD targetX = divider + 34;
	/* Before the drag, this hits the already active All genres row. */
	if (!click(io, screen, targetX, firstRow) || !expectStableTitle(screen, "iGame") ||
	    !movePointer(io, screen, divider, handleY) ||
	    !press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, FALSE) ||
	    !positionPointer(io, screen, divider + 64, handleY, IEQUALIFIER_LEFTBUTTON) ||
	    !press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE))
		return FALSE;
	Delay(10);
	if (!click(io, screen, targetX, firstRow) || !expectTitle(screen, "iGame - Alpha Mission"))
	{
		puts("FAIL: dragging the divider did not expand the games pane");
		return FALSE;
	}
	puts("PASS: dragging the divider expanded the games pane into the genre pane's previous bounds");
	return TRUE;
}

static BOOL exerciseWindow(struct IOStdReq *io, struct Screen *screen, const char *mode)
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
			puts("FAIL: iGame window did not become ready");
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
		    !expectStableTitle(screen, "iGame") || snapshotWindow(screen, &error, "iGame error") ||
		    !exercisePackagedGuide(io, screen, NULL) ||
		    !pressWindowMenuKey(io, screen, &state, KEY_QUIT))
			return FALSE;
		Delay(20);
		for (int retry = 0; workbenchStart && appTaskRunning(&state); retry++)
		{
			if (retry == 100)
			{
				puts("FAIL: iGame's Workbench task did not exit after Quit");
				return FALSE;
			}
			Delay(5);
		}
		struct WindowState current;
		if (snapshot(screen, &current))
		{
			puts("FAIL: packaged iGame still has an open window after Quit");
			return FALSE;
		}
		printf("PASS: the package opened from %s with an empty game list\n",
		       workbenchStart ? "Workbench" : "Shell");
		if (workbenchStart)
			puts("PASS: iGame's Workbench task exited after Quit");
		return TRUE;
	}

	/* Only drive the calibrated native layouts below. */
	if (!nativeLayoutCalibrated(&state))
	{
		printf("FAIL: guest calibration mismatch: %dx%d, font height %d\n",
		       state.width, state.height, state.fontHeight);
		return FALSE;
	}

	WORD x = state.left + state.width / 4;
	WORD searchY = state.top + state.borderTop + 8;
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
		if (!click(io, screen, x, firstRow) || !expectTitle(screen, "iGame - Dune Hidden") ||
		    !click(io, screen, x, firstRow + rowHeight) || !expectStableTitle(screen, "iGame - Dune Hidden") ||
		    !pressMenuKey(io, 0x25) || !expectTitle(screen, "iGame") ||
		    !click(io, screen, x, firstRow) || !expectTitle(screen, "iGame - Alpha Mission"))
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
			snprintf(expected, sizeof(expected), "iGame - %s", titles[i]);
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
	if (!strcmp(mode, "legacy-load"))
	{
		if (!click(io, screen, x, firstRow) || !expectTitle(screen, "iGame - Dune II") ||
		    !click(io, screen, x, firstRow + rowHeight) || !expectStableTitle(screen, "iGame - Dune II") ||
		    !pressMenuKey(io, 0x10))
			return FALSE;
		Delay(20);
		puts("PASS: the previous release's preferences started iGame with Favourites selected");
		return !snapshot(screen, &state);
	}

	if (!mode[0] && !checkListHighlights(io, screen, &state, firstRow, rowHeight, searchY))
		return FALSE;

	if (!(mode[0] ? click(io, screen, x, firstRow) && expectTitle(screen, "iGame - Alpha Mission") :
	             selectAcrossDivider(io, screen, &state, firstRow)))
		return FALSE;
	if (!click(io, screen, x, firstRow + rowHeight) || !expectTitle(screen, "iGame - Dune II") ||
	    !click(io, screen, x, firstRow + 2 * rowHeight) || !expectTitle(screen, "iGame - Dune [1]"))
		return FALSE;
	puts("PASS: loaded the saved game list");

	if (!strcmp(mode, "scan"))
	{
		if (!selectRepository(io, screen, &state, TRUE) ||
		    !expectStableTitle(screen, "iGame - Dune [1]") ||
		    !click(io, screen, x, firstRow + 3 * rowHeight) ||
		    !expectStableTitle(screen, "iGame - Dune [1]"))
			return FALSE;
		puts("PASS: cancelling the requester left the saved list unchanged");
		for (int scans = 0; scans < 2; scans++)
		{
			if (!selectRepository(io, screen, &state, FALSE) ||
			    !expectTitle(screen, "iGame") ||
			    !click(io, screen, x, firstRow + 4 * rowHeight) ||
			    !expectStableTitle(screen, "iGame") ||
			    !click(io, screen, x, firstRow + 3 * rowHeight) ||
			    !expectTitle(screen, "iGame - Repository Fixture"))
				return FALSE;
		}
		puts("PASS: selected and scanned the games drawer twice with no duplicate or .info row");
	}

	if (!searchForDune(io, screen, x, searchY) ||
	    !click(io, screen, x, firstRow + 2 * rowHeight) ||
	    !expectStableTitle(screen, "iGame"))
		return FALSE;
	puts("PASS: hidden and deleted entries excluded");
	if (!click(io, screen, x, firstRow) || !expectTitle(screen, "iGame - Dune II") ||
	    !click(io, screen, x, firstRow + rowHeight) || !expectTitle(screen, "iGame - Dune [1]"))
		return FALSE;
	puts("PASS: search matched the two visible Dune entries and selection identified each title");

	WORD sizeX = state.left + state.width - 5;
	WORD sizeY = state.top + state.height - state.borderBottom / 2;
	if (!movePointer(io, screen, sizeX, sizeY) ||
	    !press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, FALSE) ||
	    !movePointer(io, screen, sizeX - 50, sizeY - 28) ||
	    !press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE))
		return FALSE;
	Delay(10);
	struct WindowState resized;
	if (!snapshot(screen, &resized) || resized.width >= state.width || resized.height >= state.height)
	{
		puts("FAIL: dragging the size gadget did not resize the window");
		return FALSE;
	}
	puts("PASS: resized the window");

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
#include "repositories-input.h"
#include "preview-input.h"
#include "search-parity-input.h"
#include "skipped-rows-input.h"

static BOOL exitWorkflow(struct IOStdReq *io, struct Screen *screen)
{
	if (!pressMenuKey(io, 0x10))
		return FALSE;
	struct WindowState state;
	Delay(20);
	return !snapshot(screen, &state);
}

static BOOL exerciseEditedList(struct IOStdReq *io, struct Screen *screen, BOOL mui)
{
	if (!expectTitle(screen, "iGame"))
		return FALSE;
	Delay(50);
	if (mui)
	{
		struct WindowState state;
		if (!setParityStep("reopen") || !snapshot(screen, &state) ||
		    !click(io, screen, state.left + state.width / 2, state.top + state.borderTop / 2))
			return FALSE;
		Delay(50);
		return click(io, screen, state.left + 8, state.top + state.borderTop / 2);
	}
	struct WindowState state;
	if (!snapshot(screen, &state))
		return FALSE;
	WORD x = state.left + state.width / 3;
	WORD y = nativeFirstRowY(&state);
	if (!click(io, screen, x, y) || !expectTitle(screen, "iGame - added") ||
	    !click(io, screen, x, y + nativeRowHeight(&state)) || !expectTitle(screen, "iGame - renamed") ||
	    !pressMenuKey(io, 0x25) || !expectTitle(screen, "iGame") ||
	    !click(io, screen, x, y) || !expectTitle(screen, "iGame - edited"))
		return FALSE;
	puts("PASS: reopened list retained edited title, visibility, and addition");
	return exitWorkflow(io, screen);
}

static BOOL exerciseDisplayRestart(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState state;
	if (!expectTitle(screen, "iGame") || !expectPreview("hidden") || !snapshot(screen, &state))
		return FALSE;
	Delay(25);
	if (!click(io, screen, state.left + state.width - 52, nativeFirstRowY(&state)) ||
	    !expectTitle(screen, "iGame - Slave Header Title"))
		return FALSE;
	puts("PASS: after restart the side panel was hidden and the game list used its space");
	return exitWorkflow(io, screen);
}

static BOOL exerciseHiddenParity(struct IOStdReq *io, struct Screen *screen, BOOL mui)
{
	struct WindowState state;
	if (!expectTitle(screen, "iGame") || !snapshot(screen, &state))
		return FALSE;
	Delay(50);
	if (!recordParityWindow(&state) ||
	    !click(io, screen, state.left + state.width / 2, state.top + state.borderTop / 2))
		return FALSE;
	const char *stages[] = { "hidden", "restored" };
	for (unsigned i = 0; i < sizeof(stages) / sizeof(stages[0]); i++)
	{
		if ((mui && !setParityStep(stages[i])) || !pressMenuKey(io, 0x25))
			return FALSE;
		Delay(30);
		if (mui ? !setParityStep("idle") :
		    !recordNativeRows(io, screen, &state, stages[i], 0, 0))
			return FALSE;
	}
	return exitWorkflow(io, screen);
}

static BOOL dismissOfflineRepository(struct IOStdReq *io, struct Screen *screen)
{
	if (!pressMenuKey(io, 0x13))
		return FALSE;
	struct WindowState error;
	for (int attempt = 0; !snapshotWindow(screen, &error, "iGame error"); attempt++)
	{
		if (attempt == 100)
		{
			puts("FAIL: scan did not report the inaccessible saved repository");
			return FALSE;
		}
		Delay(5);
	}
	return click(io, screen, error.left + error.width / 2, error.top + error.height - error.borderBottom - 8) &&
		waitForGameEditClose(screen, "iGame error");
}

static BOOL exerciseSavedRepositories(struct IOStdReq *io, struct Screen *screen)
{
	if (!expectTitle(screen, "iGame") || !dismissOfflineRepository(io, screen) ||
	    !waitForSavedList("Repository Alpha") || !waitForSavedList("Repository Beta"))
		return FALSE;
	puts("PASS: scan reported the missing saved path and saved games from both accessible repositories");
	return exitWorkflow(io, screen);
}

static const char titleStorageSnapshot[] = "IGAMETEST:title-storage.txt";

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
	if (!expectTitle(screen, "iGame") || !dismissOfflineRepository(io, screen) ||
	    !expectRebuiltTitle(ordinary, &identity) ||
	    !selectGameEditFirstRow(io, screen, "iGame - Repository Alpha") ||
	    !saveRebuiltTitle(io, screen, ordinary, custom) || !expectRebuiltTitle(custom, &identity) ||
	    !saveRebuiltTitle(io, screen, custom, ordinary) || !expectRebuiltTitle(ordinary, &identity))
		return FALSE;
	FILE *metadata = fopen("IGAMETEST:First Repository/igame.data", "w");
	if (!metadata)
		return FALSE;
	BOOL wrote = fputs("title=Repository Altered\n", metadata) >= 0;
	if (fclose(metadata) || !wrote || remove(titleStorageSnapshot) != 0 ||
	    !dismissOfflineRepository(io, screen) || !expectRebuiltTitle("Repository Altered", &identity))
		return FALSE;
	puts("PASS: title edit and rescan rebuilt the same game's node after dismissing the offline repository");
	return exitWorkflow(io, screen);
}

static BOOL exerciseRealRepositories(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState state;
	if (!expectTitle(screen, "iGame") || !snapshot(screen, &state))
		return FALSE;
	Delay(50);
	if (!scanRepositories(io, screen, &state) ||
	    !waitForSavedList("IGAMETEST:First Repository/") ||
	    !waitForSavedList("IGAMETEST:Second Repository/"))
	{
		puts("FAIL: real scan did not save games from both repositories");
		return FALSE;
	}
	puts("PASS: scan saved games from both real repositories");
	return exitWorkflow(io, screen);
}

static BOOL exerciseDesktopActions(struct IOStdReq *io, struct Screen *screen)
{
	if (!expectTitle(screen, "iGame") || !selectGameEditFirstRow(io, screen, "iGame - alpha") ||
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
	    !gameEditKey(io, 0x3a, IEQUALIFIER_RCOMMAND | IEQUALIFIER_LSHIFT))
		return FALSE;
	struct WindowState about;
	for (int retry = 0; !snapshotWindow(screen, &about, "About iGame"); retry++)
	{
		if (retry == 50)
		{
			puts("FAIL: About did not open its requester");
			return FALSE;
		}
		Delay(4);
	}
	if (!click(io, screen, about.left + about.width / 2, about.top + about.height - about.borderBottom - 8) ||
	    !waitForGameEditClose(screen, "About iGame"))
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
	if (!expectTitle(screen, "iGame"))
		return FALSE;
	if (digital)
	{
		/* Lowlevel uses the first movements to distinguish a joystick from a mouse. */
		if (!pulseWinUAEPort("JOY2_LEFT") || !pulseWinUAEPort("JOY2_RIGHT") ||
		    !pulseWinUAEPort("JOY2_UP") || !pressMenuKey(io, 0x25))
			return FALSE;
		Delay(15);
		if (!pressMenuKey(io, 0x25) || !expectTitle(screen, "iGame"))
			return FALSE;
		Delay(15);
	}
	const char *events[] = { "JOY2_DOWN", "JOY2_RIGHT", "JOY2_LEFT", "JOY2_DOWN", "JOY2_DOWN", "JOY2_UP" };
	const char *titles[] = { "Alpha", "Beta", "Alpha", "Beta", "Gamma", "Beta" };
	for (int i = 0; i < sizeof(titles) / sizeof(titles[0]); i++)
	{
		char expected[32];
		snprintf(expected, sizeof(expected), "iGame - %s", titles[i]);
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
		FILE *launch = fopen("IGAMETEST:joystick-launch.txt", "r");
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

static BOOL exerciseLocale(struct IOStdReq *io, struct Screen *screen, const char *title)
{
	struct WindowState state;
	if (!expectTitle(screen, "iGame") || !snapshot(screen, &state))
		return FALSE;
	Delay(25);
	if (!click(io, screen, state.left + state.width / 2, state.top + state.borderTop / 2))
		return FALSE;
	Delay(5);
	if (!pressMenuKey(io, 0x17))
		return FALSE;
	for (int attempt = 0; !snapshotWindow(screen, &state, title); attempt++)
	{
		if (attempt == 50)
		{
			printf("FAIL: the missing-selection requester did not appear as '%s'\n", title);
			return FALSE;
		}
		Delay(4);
	}
	if (!click(io, screen, state.left + state.width / 2,
	    state.top + state.height - state.borderBottom - 8))
		return FALSE;
	Delay(10);
	if (snapshotWindow(screen, &state, title))
		return FALSE;
	printf("PASS: the catalog localized the native missing-selection requester as '%s'\n", title);
	return pressMenuKey(io, 0x10);
}

#include "scan-bench-input.h"
#include "ui-perf-input.h"

int main(int argc, char **argv)
{
	const char *mode = argc >= 2 ? argv[1] : "";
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
		BOOL passed;
		if (argc >= 3 && (!strcmp(mode, "native-launch") || !strcmp(mode, "mui-launch") ||
		                 !strcmp(mode, "packaged-launch") ||
		                 !strcmp(mode, "reference-launch")))
			passed = exerciseLaunch(io, screen, mode, argv[2], argc == 4);
		else if (!strcmp(mode, "mui-scan"))
			passed = exerciseMui(io, screen);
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
			passed = exerciseGameEdit(io, screen);
		else if (!strcmp(mode, "hidden-genres"))
			passed = exerciseHiddenGenres(io, screen);
		else if (!strcmp(mode, "skipped-rows"))
			passed = exerciseSkippedRows(io, screen, argc == 3 && !strcmp(argv[2], "save-on-exit"));
		else if (!strcmp(mode, "game-information"))
			passed = exerciseGameInformation(io, screen);
		else if (!strcmp(mode, "real-icon"))
			passed = exerciseRealIcon(io, screen);
		else if (!strcmp(mode, "real-whdload"))
			passed = exerciseRealWHDLoad(io, screen);
		else if (!strcmp(mode, "edit-reopen") || !strcmp(mode, "mui-edit-reopen"))
			passed = exerciseEditedList(io, screen, !strcmp(mode, "mui-edit-reopen"));
		else if (!strcmp(mode, "scan-repositories"))
			passed = exerciseSavedRepositories(io, screen);
		else if (!strcmp(mode, "title-storage"))
			passed = exerciseTitleStorage(io, screen);
		else if (!strcmp(mode, "mui-real-repositories") || !strcmp(mode, "native-real-repositories"))
			passed = exerciseRealRepositories(io, screen);
		else if (!strcmp(mode, "scan-bench"))
			passed = exerciseScanBench(port, io, screen);
		else if (argc == 3 && (!strcmp(mode, "ui-perf") || !strcmp(mode, "ui-perf-raster")))
			passed = exerciseUiPerf(io, screen, strtoul(argv[2], NULL, 10), !strcmp(mode, "ui-perf-raster"));
		else if (!strcmp(mode, "desktop"))
			passed = exerciseDesktopActions(io, screen);
		else if (!strcmp(mode, "preview") || !strcmp(mode, "native-preview") || !strcmp(mode, "mui-preview"))
			passed = exercisePreview(io, screen, !strcmp(mode, "mui-preview"));
		else if (!strcmp(mode, "joystick") || !strcmp(mode, "joystick-autosense"))
			passed = exerciseJoystick(io, screen, !strcmp(mode, "joystick-autosense"));
		else if (!strcmp(mode, "locale"))
			passed = exerciseLocale(io, screen, "Erreur iGame");
		else if (!strcmp(mode, "locale-de"))
			passed = exerciseLocale(io, screen, "iGame-Fehler");
		else if (!strcmp(mode, "mui-live-search") || !strcmp(mode, "native-live-search") ||
		         !strcmp(mode, "mui-enter-search") || !strcmp(mode, "native-enter-search"))
			passed = exerciseSearchParity(io, screen, !strncmp(mode, "mui-", 4), strstr(mode, "-live-") != NULL);
		else if (!strcmp(mode, "mui-hidden-view") || !strcmp(mode, "native-hidden-view"))
			passed = exerciseHiddenParity(io, screen, !strncmp(mode, "mui-", 4));
		else if (!strcmp(mode, "mui-genre") || !strcmp(mode, "native-genre") ||
		         !strcmp(mode, "mui-chipset") || !strcmp(mode, "native-chipset"))
			passed = exerciseParity(io, screen, !strncmp(mode, "mui-", 4), strstr(mode, "chipset") != NULL);
		else
			passed = exerciseWindow(io, screen, mode);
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
