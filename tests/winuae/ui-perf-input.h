/* Exercise the benchmark through input.device and check state through a private probe port. */
#include "ui-perf-wire-input.h"

static struct UiPerfMessage uiPerfRequest;
static BOOL uiGamePreviews;

static void readUiPreviewMode(void)
{
	BPTR lock = Lock("LauncherTest:ui-game-previews", SHARED_LOCK);
	uiGamePreviews = lock != 0;
	if (lock)
		UnLock(lock);
}

static ULONG uiFirstPicture(void)
{
	return uiGamePreviews ? UI_GAME_PICTURE : UI_DEFAULT_PICTURE;
}

static ULONG uiMissingPicture(void)
{
	return uiGamePreviews ? UI_NO_PICTURE : UI_DEFAULT_PICTURE;
}

static BOOL requestUiPerf(struct MsgPort *reply, ULONG command, ULONG stage)
{
	uiPerfRequest.message.mn_Length = sizeof(uiPerfRequest);
	uiPerfRequest.message.mn_ReplyPort = reply;
	uiPerfRequest.command = command;
	uiPerfRequest.stage = stage;
	uiPerfRequest.ok = FALSE;
	Forbid();
	struct MsgPort *probe = FindPort(UI_PERF_PORT);
	if (probe)
		PutMsg(probe, &uiPerfRequest.message);
	Permit();
	if (!probe)
		return FALSE;
	WaitPort(reply);
	return GetMsg(reply) == &uiPerfRequest.message && uiPerfRequest.ok;
}

static BOOL sendUiKey(struct IOStdReq *io, UWORD code)
{
	return press(io, IECLASS_RAWKEY, code, FALSE) && press(io, IECLASS_RAWKEY, code, TRUE);
}

static BOOL waitUiState(struct MsgPort *reply, const char *query, ULONG group, ULONG rows,
	UWORD selection, ULONG picture)
{
	for (unsigned int attempt = 0; attempt < 120; attempt++)
	{
		if (requestUiPerf(reply, UI_PERF_STATE, 0) &&
		    !strcmp(uiPerfRequest.query, query) && uiPerfRequest.group == group &&
		    (rows == ~0UL || uiPerfRequest.rowCount == rows) && uiPerfRequest.selectedId == selection &&
		    uiPerfRequest.selectedIndex == (selection ? (LONG)selection - 1 : -1) &&
		    uiPerfRequest.picture == picture)
			return TRUE;
		Delay(4);
	}
	printf("FAIL: expected query '%s', group %lu, rows %lu, selection %u, picture %lu; "
	       "got '%s' %lu %lu %u %u (index %ld)\n",
	       query, group, rows, (unsigned int)selection, picture, uiPerfRequest.query,
	       uiPerfRequest.group, uiPerfRequest.rowCount, (unsigned int)uiPerfRequest.selectedId,
	       (unsigned int)uiPerfRequest.picture, uiPerfRequest.selectedIndex);
	return FALSE;
}

static BOOL checkUiRows(struct MsgPort *reply, const char *query, ULONG group, ULONG rows)
{
	/* An empty selection shows text only. Startup loads no preview. */
	if (!waitUiState(reply, query, group, rows, 0, UI_NO_PICTURE) ||
	    !requestUiPerf(reply, UI_PERF_ROWS, 0) || uiPerfRequest.rowCount != rows)
		return FALSE;
	ULONG step = group == GROUP_FAVOURITES ? 4 : 1;
	for (ULONG i = 0; i < rows; i++)
	{
		ULONG expected = (i + 1) * step;
		if (uiPerfRequest.rows[i] != expected)
		{
			printf("FAIL: query '%s' group %lu row %lu was %u, expected %lu\n",
			       query, group, i, (unsigned int)uiPerfRequest.rows[i], expected);
			return FALSE;
		}
	}
	return TRUE;
}

static BOOL exerciseUiSearch(struct IOStdReq *io, struct Screen *screen, struct MsgPort *reply, ULONG total)
{
	if (!requestUiPerf(reply, UI_PERF_STATE, 0) ||
	    !click(io, screen, uiPerfRequest.searchX, uiPerfRequest.searchY))
		return FALSE;
	Delay(4);
	/* Live search applies on Intuition ticks. Wait for each accepted query before the next key. */
	if (!sendUiKey(io, 0x20) || !sendUiKey(io, 0x28) || !sendUiKey(io, 0x19) || /* alp */
	    !checkUiRows(reply, "alp", GROUP_ALL, total / 2) ||
	    !sendUiKey(io, 0x25) || !checkUiRows(reply, "alph", GROUP_ALL, total / 4) ||
	    !sendUiKey(io, 0x32) || !checkUiRows(reply, "alphx", GROUP_ALL, 0) ||
	    !sendUiKey(io, 0x41) || !checkUiRows(reply, "alph", GROUP_ALL, total / 4) ||
	    !sendUiKey(io, 0x41) || !checkUiRows(reply, "alp", GROUP_ALL, total / 2))
		return FALSE;
	return sendUiKey(io, 0x41) && sendUiKey(io, 0x41) && sendUiKey(io, 0x41) &&
		checkUiRows(reply, "", GROUP_ALL, total);
}

static BOOL chooseUiGroup(struct IOStdReq *io, struct Screen *screen, const struct WindowState *window,
	struct MsgPort *reply, enum GroupIndex previous, enum GroupIndex next)
{
	if (!requestUiPerf(reply, UI_PERF_STATE, 0))
		return FALSE;
	const WORD rowHeight = window->fontHeight + 3;
	if (uiPerfRequest.compact)
		return choosePopup(io, screen, uiPerfRequest.groupX, uiPerfRequest.groupY, rowHeight, previous, next);
	/* Wide windows list the groups in order below the Library column title, one font height apart.
	   With Topaz 8 the row centres are 20, 28, 36, 44 and 52 pixels below the gadget top. */
	return click(io, screen, uiPerfRequest.groupX,
		uiPerfRequest.groupY + 2 * window->fontHeight + 4 + window->fontHeight * next);
}

static BOOL exerciseUiGroups(struct IOStdReq *io, struct Screen *screen, const struct WindowState *window,
	struct MsgPort *reply, ULONG total)
{
	for (unsigned int i = 0; i < 2; i++)
		if (!chooseUiGroup(io, screen, window, reply, GROUP_ALL, GROUP_FAVOURITES) ||
		    !checkUiRows(reply, "", GROUP_FAVOURITES, total / 4) ||
		    !chooseUiGroup(io, screen, window, reply, GROUP_FAVOURITES, GROUP_ALL) ||
		    !checkUiRows(reply, "", GROUP_ALL, total))
			return FALSE;
	return TRUE;
}

static BOOL exerciseUiMoves(struct IOStdReq *io, struct Screen *screen, struct MsgPort *reply, ULONG total)
{
	const UWORD sequence[] = { 2, 3, 4, 3, 2, 1 };
	const ULONG pictures[] = {
		UI_GAME_PICTURE, UI_ICON_PICTURE, uiMissingPicture(),
		UI_ICON_PICTURE, UI_GAME_PICTURE, uiFirstPicture()
	};
	for (unsigned int i = 0; i < sizeof(sequence) / sizeof(sequence[0]); i++)
	{
		char title[40];
		snprintf(title, sizeof(title), APP_DISPLAY_NAME " - Alpha %04u", (unsigned int)sequence[i]);
		if (!sendUiKey(io, i < 3 ? 0x4d : 0x4c) ||
		    !waitUiState(reply, "", GROUP_ALL, total, sequence[i], pictures[i]) ||
		    !expectTitle(screen, title))
			return FALSE;
	}
	return TRUE;
}

static BOOL clickUiFirstRow(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *window, struct MsgPort *reply)
{
	if (!requestUiPerf(reply, UI_PERF_LIST_BOX, 0))
		return FALSE;
	const WORD x = uiPerfRequest.listX + uiPerfRequest.listW / 4;
	/* One column header and half a row below the list border. */
	const WORD y = uiPerfRequest.listY + 2 + (window->fontHeight + 3) * 3 / 2;
	return click(io, screen, x, y);
}

static BOOL selectUiFirstRow(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *window, struct MsgPort *reply, ULONG total)
{
	return clickUiFirstRow(io, screen, window, reply) &&
		waitUiState(reply, "", GROUP_ALL, total, 1, uiFirstPicture());
}

static struct UiPerfMessage uiLayoutBefore;

static BOOL sameUiLayoutState(void)
{
	const struct UiPerfMessage *a = &uiLayoutBefore, *b = &uiPerfRequest;
	return !strcmp(a->query, b->query) && !strcmp(a->pending, b->pending) && a->group == b->group &&
		a->rowCount == b->rowCount && a->selectedIndex == b->selectedIndex &&
		a->selectedId == b->selectedId && a->picture == b->picture &&
		!memcmp(a->rows, b->rows, a->rowCount * sizeof(a->rows[0]));
}

/* Wait for the requested layout, then require the rows, selection, preview and both queries unchanged. */
static BOOL crossUiLayout(struct MsgPort *reply, UWORD compact, WORD width, WORD height)
{
	uiPerfRequest.windowW = width;
	uiPerfRequest.windowH = height;
	if (!requestUiPerf(reply, UI_PERF_RESIZE, 0))
	{
		printf("FAIL: could not resize the window to %d x %d\n", width, height);
		return FALSE;
	}
	width = uiPerfRequest.windowW;
	height = uiPerfRequest.windowH;
	for (unsigned int attempt = 0; attempt < 120; attempt++)
	{
		Delay(4);
		if (requestUiPerf(reply, UI_PERF_ROWS, 0) && uiPerfRequest.compact == compact &&
		    (!width || uiPerfRequest.windowW == width) && (!height || uiPerfRequest.windowH == height))
		{
			/* Let the event loop finish the relayout before comparing. */
			Delay(10);
			if (!requestUiPerf(reply, UI_PERF_ROWS, 0) || uiPerfRequest.compact != compact)
				break;
			if (sameUiLayoutState())
				return TRUE;
			printf("FAIL: %s layout changed the state: '%s'/'%s' group %lu rows %lu selection %u (index %ld) "
			       "picture %u, expected '%s'/'%s' %lu %lu %u (%ld) %u\n", compact ? "compact" : "wide",
			       uiPerfRequest.query, uiPerfRequest.pending, uiPerfRequest.group, uiPerfRequest.rowCount,
			       (unsigned int)uiPerfRequest.selectedId, uiPerfRequest.selectedIndex,
			       (unsigned int)uiPerfRequest.picture, uiLayoutBefore.query, uiLayoutBefore.pending,
			       uiLayoutBefore.group, uiLayoutBefore.rowCount, (unsigned int)uiLayoutBefore.selectedId,
			       uiLayoutBefore.selectedIndex, (unsigned int)uiLayoutBefore.picture);
			return FALSE;
		}
	}
	printf("FAIL: the window did not reach the %s layout (got compact %u at %d x %d)\n",
	       compact ? "compact" : "wide", (unsigned int)uiPerfRequest.compact,
	       uiPerfRequest.windowW, uiPerfRequest.windowH);
	return FALSE;
}

static BOOL waitUiPending(struct MsgPort *reply, const char *pending)
{
	for (unsigned int attempt = 0; attempt < 60; attempt++)
	{
		if (requestUiPerf(reply, UI_PERF_STATE, 0) && !strcmp(uiPerfRequest.pending, pending))
			return TRUE;
		Delay(4);
	}
	return FALSE;
}

/* Resize with search focus and a selection. Current builds also apply the two-letter query. */
static BOOL exerciseUiLayout(struct IOStdReq *io, struct Screen *screen, const struct WindowState *window,
	struct MsgPort *reply, ULONG total)
{
	if (!requestUiPerf(reply, UI_PERF_STATE, 0) || (!uiGamePreviews && uiPerfRequest.compact))
	{
		puts("FAIL: the layout stage must start in the wide layout");
		return FALSE;
	}
	const WORD wideW = uiPerfRequest.windowW, wideH = uiPerfRequest.windowH;
	const UWORD wideMode = uiPerfRequest.compact;
	if (!click(io, screen, uiPerfRequest.searchX, uiPerfRequest.searchY))
		return FALSE;
	Delay(4);
	if (!sendUiKey(io, 0x20) || !sendUiKey(io, 0x28) || !waitUiPending(reply, "al"))
	{
		puts("FAIL: the search field did not keep the pending query 'al'");
		return FALSE;
	}
	Delay(10);
	const char *query = uiGamePreviews ? "al" : "";
	const ULONG rows = uiGamePreviews ? total / 2 : total;
	if (uiGamePreviews && (!checkUiRows(reply, query, GROUP_ALL, rows) ||
	    !clickUiFirstRow(io, screen, window, reply) ||
	    !waitUiState(reply, query, GROUP_ALL, rows, 1, uiFirstPicture()) ||
	    !click(io, screen, uiPerfRequest.searchX, uiPerfRequest.searchY)))
		return FALSE;
	if (!waitUiState(reply, query, GROUP_ALL, rows, 1, uiFirstPicture()) ||
	    !requestUiPerf(reply, UI_PERF_ROWS, 0))
		return FALSE;
	uiLayoutBefore = uiPerfRequest;
	if (!requestUiPerf(reply, UI_PERF_BEGIN, UI_LAYOUT) ||
	    !crossUiLayout(reply, TRUE, 0, 0) ||
	    !crossUiLayout(reply, wideMode, wideW, wideH) ||
	    !requestUiPerf(reply, UI_PERF_END, UI_LAYOUT))
		return FALSE;
	/* Backspace reaches the search only if the crossings kept its keyboard focus. */
	BOOL focused = sendUiKey(io, 0x41) && sendUiKey(io, 0x41) && waitUiPending(reply, "");
	printf("UI_LAYOUT_FOCUS %s\n", focused ? "kept" : "lost");
	if (!focused)
	{
		if (!requestUiPerf(reply, UI_PERF_STATE, 0) ||
		    !click(io, screen, uiPerfRequest.searchX, uiPerfRequest.searchY))
			return FALSE;
		Delay(4);
		if (!sendUiKey(io, 0x41) || !sendUiKey(io, 0x41) || !waitUiPending(reply, ""))
			return FALSE;
	}
	return uiGamePreviews ? checkUiRows(reply, "", GROUP_ALL, total) :
		waitUiState(reply, "", GROUP_ALL, total, 1, uiFirstPicture());
}

#include "ui-list-raster-input.h"

static BOOL checkUiStartupPath(const char *path, BOOL expected)
{
	BPTR lock = Lock(path, SHARED_LOCK);
	LONG error = lock ? 0 : IoErr();
	if (lock)
		UnLock(lock);
	if (expected ? lock != 0 : error == ERROR_OBJECT_NOT_FOUND)
		return TRUE;
	printf("FAIL: expected %s to be %s (DOS error %ld)\n", path,
	       expected ? "present" : "absent", error);
	return FALSE;
}

static BOOL checkUiStartupFiles(const char *library, const char *filename)
{
	static const char *const absent[] = {
		"ENVARC:" APP_PREFERENCES_FILE ".previous",
		"ENVARC:" APP_PREFERENCES_FILE ".pending", "ENVARC:" APP_PREFERENCES_FILE ".lock",
		"SYS:ScanBench/" APP_PREFERENCES_FILE, "SYS:ScanBench/" APP_PREFERENCES_FILE ".previous",
		"SYS:ScanBench/" APP_PREFERENCES_FILE ".pending", "SYS:ScanBench/" APP_PREFERENCES_FILE ".lock",
		"SYS:ScanBench/repos.prefs", "SYS:ScanBench/.gameslist-save",
	};
	char path[SAVED_LIST_PATH_SIZE];
	BOOL launchCsv = !strcmp(library, "launch-csv");
	BOOL launch = launchCsv || !strcmp(library, "launch-present");
	BOOL present = launch || !strcmp(library, "csv") || !strcmp(library, "present");
	if ((!present && strcmp(library, "empty")) || !savedListPath(path, filename) ||
	    (launch && (launchCsv != !strcmp(filename, CSV_LIST_NAME))))
		return FALSE;
	if (!checkUiStartupPath("ENVARC:" APP_PREFERENCES_FILE, launch))
		return FALSE;
	for (unsigned int i = 0; i < sizeof(absent) / sizeof(absent[0]); i++)
		if (!checkUiStartupPath(absent[i], FALSE))
			return FALSE;
	if (!checkUiStartupPath(path, present))
		return FALSE;
	printf("UI_STARTUP_FILES_VERIFIED %s\n", library);
	return TRUE;
}

static BOOL captureUiLaunchRows(struct MsgPort *reply, const char *query, ULONG group, ULONG total,
	enum UiPerfRowCapture capture)
{
	if (waitUiState(reply, query, group, total, 0, UI_NO_PICTURE) &&
	    !strcmp(uiPerfRequest.pending, query) && requestUiPerf(reply, UI_PERF_ATTACHED_ROWS, capture))
		return TRUE;
	printf("FAIL: could not capture attached launch library rows for group %lu and query '%s'\n", group, query);
	return FALSE;
}

static BOOL exerciseUiLaunchLibrary(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *window, struct MsgPort *reply, ULONG total)
{
	const UWORD search[] = { 0x21, 0x14, 0x20 }; /* sta */
	const UWORD clear[] = { 0x41, 0x41, 0x41 };  /* Backspace */
	/* The host verifies every captured pair against the ordered control records. */
	if (!chooseUiGroup(io, screen, window, reply, GROUP_ALL, GROUP_FAVOURITES) ||
	    !captureUiLaunchRows(reply, "", GROUP_FAVOURITES, ~0UL, UI_CAPTURE_FAVOURITES) ||
	    !chooseUiGroup(io, screen, window, reply, GROUP_FAVOURITES, GROUP_ALL) ||
	    !waitUiState(reply, "", GROUP_ALL, total, 0, UI_NO_PICTURE) ||
	    !typeSearchKeys(io, screen, uiPerfRequest.searchX, uiPerfRequest.searchY, search, sizeof(search) / sizeof(*search)) ||
	    !captureUiLaunchRows(reply, "sta", GROUP_ALL, ~0UL, UI_CAPTURE_SEARCH))
		return FALSE;
	if (!uiPerfRequest.rowCount || !clickUiFirstRow(io, screen, window, reply) ||
	    !expectTitle(screen, realLaunchWindowTitle) || !requestUiPerf(reply, UI_PERF_LAUNCH_PREVIEW, uiGamePreviews))
	{
		puts("FAIL: selecting the dispatch row did not draw the expected preview");
		return FALSE;
	}
	puts(uiGamePreviews ? "UI_LAUNCH_GAME_PREVIEW_RENDERED" : "UI_LAUNCH_FALLBACK_RENDERED");
	if (!requestUiPerf(reply, UI_PERF_STATE, 0) ||
	    !typeSearchKeys(io, screen, uiPerfRequest.searchX, uiPerfRequest.searchY, clear, sizeof(clear) / sizeof(*clear)) ||
	    !captureUiLaunchRows(reply, "", GROUP_ALL, total, UI_CAPTURE_RESTORED) ||
	    !expectTitle(screen, APP_DISPLAY_NAME))
		return FALSE;
	printf("UI_LAUNCH_VERIFIED favourites, live search, %s and restored list\n",
		uiGamePreviews ? "game preview" : "fallback");
	return TRUE;
}

static BOOL exerciseUiStartup(struct IOStdReq *io, struct Screen *screen, ULONG total, BOOL launch, BOOL records)
{
	struct WindowState window;
	if (!waitForScanBenchWindow(screen, &window))
		return FALSE;
	if (launch)
		readUiPreviewMode();
	struct MsgPort *reply = CreateMsgPort();
	if (!reply)
		return FALSE;
	BOOL passed = waitUiState(reply, "", GROUP_ALL, total, 0, UI_NO_PICTURE) &&
		requestUiPerf(reply, UI_PERF_ATTACHED_ROWS, UI_CAPTURE_STARTUP) && uiPerfRequest.rowCount == total;
	if (passed)
	{
		printf("UI_STARTUP_VERIFIED %lu rows, empty selection\n", total);
		if (records)
		{
			passed = requestUiPerf(reply, UI_PERF_LIVE_RECORDS, 0);
			puts(passed ? "UI_STARTUP_RECORDS_CAPTURED" : "FAIL: could not dump live startup records");
		}
		if (launch)
			passed = exerciseUiLaunchLibrary(io, screen, &window, reply, total);
	}
	else
		puts("FAIL: startup did not reach a complete list with empty selection");
	DeleteMsgPort(reply);
	return passed && exitWorkflow(io, screen);
}

static BOOL exerciseUiPerf(struct IOStdReq *io, struct Screen *screen, ULONG total, BOOL raster)
{
	struct WindowState window;
	if ((total != 1000 && total != 3000) || !waitForScanBenchWindow(screen, &window))
		return FALSE;
	readUiPreviewMode();
	struct MsgPort *reply = CreateMsgPort();
	if (!reply)
		return FALSE;
	BOOL passed = FALSE;
	/* The first selection loads the fallback that startup no longer loads. */
	if (!checkUiRows(reply, "", GROUP_ALL, total) ||
	    !requestUiPerf(reply, UI_PERF_BEGIN, UI_FIRST_PREVIEW) ||
	    !selectUiFirstRow(io, screen, &window, reply, total) ||
	    !requestUiPerf(reply, UI_PERF_END, UI_FIRST_PREVIEW) ||
	    !exerciseUiSearch(io, screen, reply, total) ||
	    !selectUiFirstRow(io, screen, &window, reply, total) ||
	    !exerciseUiMoves(io, screen, reply, total))
		goto done;
	puts("UI_WARMUP verified");
	for (ULONG stage = UI_SEARCH_1; stage <= UI_SEARCH_2; stage++)
		if (!requestUiPerf(reply, UI_PERF_BEGIN, stage) ||
		    !exerciseUiSearch(io, screen, reply, total) ||
		    !requestUiPerf(reply, UI_PERF_END, stage))
			goto done;
	if (!requestUiPerf(reply, UI_PERF_BEGIN, UI_GROUPS) ||
	    !exerciseUiGroups(io, screen, &window, reply, total) ||
	    !requestUiPerf(reply, UI_PERF_END, UI_GROUPS) ||
	    !selectUiFirstRow(io, screen, &window, reply, total) ||
	    !requestUiPerf(reply, UI_PERF_BEGIN, UI_NAVIGATION))
		goto done;
	for (unsigned int i = 0; i < 2; i++)
		if (!exerciseUiMoves(io, screen, reply, total))
			goto done;
	if (!requestUiPerf(reply, UI_PERF_END, UI_NAVIGATION) ||
	    !exerciseUiLayout(io, screen, &window, reply, total))
		goto done;
	if (raster && !checkUiListRaster(io, screen, &window, reply, total))
	{
		puts("FAIL: list raster check");
		goto done;
	}
	printf("UI_VERIFIED %lu exact row IDs, empty selection after rebuilds, 12 timed moves, stable %s\n",
		total, uiGamePreviews ? "resize" : "compact crossing");
	passed = exitWorkflow(io, screen);
done:
	DeleteMsgPort(reply);
	return passed;
}
