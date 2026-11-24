/* Exercise the benchmark through input.device and check state through a private probe port. */
#include "ui-perf-wire-input.h"

static struct UiPerfMessage uiPerfRequest;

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
		    uiPerfRequest.rowCount == rows && uiPerfRequest.selectedId == selection &&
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
	if (!waitUiState(reply, query, group, rows, 0, UI_DEFAULT_PICTURE) ||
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
	return requestUiPerf(reply, UI_PERF_STATE, 0) &&
		choosePopup(io, screen, uiPerfRequest.groupX, uiPerfRequest.groupY,
			window->fontHeight + 3, previous, next);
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
		UI_GAME_PICTURE, UI_ICON_PICTURE, UI_DEFAULT_PICTURE,
		UI_ICON_PICTURE, UI_GAME_PICTURE, UI_DEFAULT_PICTURE
	};
	for (unsigned int i = 0; i < sizeof(sequence) / sizeof(sequence[0]); i++)
	{
		char title[40];
		snprintf(title, sizeof(title), "iGame - Alpha %04u", (unsigned int)sequence[i]);
		if (!sendUiKey(io, i < 3 ? 0x4d : 0x4c) ||
		    !waitUiState(reply, "", GROUP_ALL, total, sequence[i], pictures[i]) ||
		    !expectTitle(screen, title))
			return FALSE;
	}
	return TRUE;
}

static BOOL selectUiFirstRow(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *window, struct MsgPort *reply, ULONG total)
{
	if (!requestUiPerf(reply, UI_PERF_LIST_BOX, 0))
		return FALSE;
	const WORD x = uiPerfRequest.listX + uiPerfRequest.listW / 4;
	/* One column header and half a row below the list border. */
	const WORD y = uiPerfRequest.listY + 2 + (window->fontHeight + 3) * 3 / 2;
	return click(io, screen, x, y) &&
		waitUiState(reply, "", GROUP_ALL, total, 1, UI_DEFAULT_PICTURE);
}

#include "ui-list-raster-input.h"

static BOOL exerciseUiPerf(struct IOStdReq *io, struct Screen *screen, ULONG total, BOOL raster)
{
	struct WindowState window;
	if ((total != 1000 && total != 3000) || !waitForScanBenchWindow(screen, &window))
		return FALSE;
	struct MsgPort *reply = CreateMsgPort();
	if (!reply)
		return FALSE;
	BOOL passed = FALSE;
	if (!checkUiRows(reply, "", GROUP_ALL, total) ||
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
	if (!requestUiPerf(reply, UI_PERF_END, UI_NAVIGATION))
		goto done;
	if (raster && !checkUiListRaster(io, screen, &window, reply, total))
	{
		puts("FAIL: list raster check");
		goto done;
	}
	printf("UI_VERIFIED %lu exact row IDs, empty selection after rebuilds, 12 timed moves\n", total);
	passed = exitWorkflow(io, screen);
done:
	DeleteMsgPort(reply);
	return passed;
}
