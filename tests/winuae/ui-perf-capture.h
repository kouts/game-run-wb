/* Included after NativeWindow in the instrumented native main source. */
#include <exec/memory.h>
#include "ui-perf-phases.h"
#include "benchmark-rows-capture.h"
#include "library-record-dump.h"
#ifndef UI_PERF_NO_MEMORY_SAMPLING
#include "benchmark-memory-input.h"
#endif

struct Device *TimerBase;
BOOL uiPerfActive;
struct UiPerfCount uiPerfCounters[UI_PHASES];
UWORD uiPerfPicture;
BOOL uiPerfFallbackDrawn;
BOOL uiPerfGamePreviewDrawn;

static struct MsgPort *uiPerfPort, *uiPerfTimerPort;
static struct timerequest *uiPerfTimer;
static ULONG uiPerfFrequency;
static ULONG uiPerfStage, uiPerfStarted;
#ifndef UI_PERF_NO_MEMORY_SAMPLING
static struct BenchMemory uiPerfMemory[UI_STAGES];
#endif
static struct {
	BOOL recorded;
	ULONG chipBefore, chipAfter, fastBefore, fastAfter;
	struct UiPerfCount counters[UI_PHASES];
} uiPerfSamples[UI_STAGES];

#ifndef UI_PERF_NO_MEMORY_SAMPLING
void uiPerfObserveMemory(void)
{
	sampleBenchMemory(&uiPerfMemory[uiPerfStage], NULL, NULL);
}
#endif

static BOOL uiPerfBegin(ULONG stage)
{
	if (uiPerfActive || stage >= UI_STAGES || uiPerfSamples[stage].recorded)
		return FALSE;
	uiPerfStage = stage;
	memset(uiPerfCounters, 0, sizeof(uiPerfCounters));
#ifdef UI_PERF_NO_MEMORY_SAMPLING
	uiPerfSamples[stage].chipBefore = AvailMem(MEMF_CHIP);
	uiPerfSamples[stage].fastBefore = AvailMem(MEMF_FAST);
#else
	uiPerfObserveMemory();
	uiPerfSamples[stage].chipBefore = uiPerfMemory[stage].chip;
	uiPerfSamples[stage].fastBefore = uiPerfMemory[stage].fast;
#endif
	uiPerfActive = TRUE;
	return TRUE;
}

static BOOL uiPerfEnd(ULONG stage)
{
	if (!uiPerfActive || stage != uiPerfStage)
		return FALSE;
	uiPerfActive = FALSE;
#ifdef UI_PERF_NO_MEMORY_SAMPLING
	uiPerfSamples[stage].chipAfter = AvailMem(MEMF_CHIP);
	uiPerfSamples[stage].fastAfter = AvailMem(MEMF_FAST);
#else
	sampleBenchMemory(&uiPerfMemory[stage], &uiPerfSamples[stage].chipAfter,
		&uiPerfSamples[stage].fastAfter);
#endif
	memcpy(uiPerfSamples[stage].counters, uiPerfCounters, sizeof(uiPerfCounters));
	uiPerfSamples[stage].recorded = TRUE;
	return TRUE;
}

static BOOL uiPerfOpen(void)
{
	uiPerfTimerPort = CreateMsgPort();
	uiPerfPort = CreateMsgPort();
	if (uiPerfTimerPort)
		uiPerfTimer = (struct timerequest *)CreateIORequest(uiPerfTimerPort, sizeof(*uiPerfTimer));
	if (!uiPerfPort || !uiPerfTimer ||
	    OpenDevice(TIMERNAME, UNIT_ECLOCK, (struct IORequest *)uiPerfTimer, 0))
		return FALSE;
	TimerBase = uiPerfTimer->tr_node.io_Device;
	struct EClockVal time;
	uiPerfFrequency = ReadEClock(&time);
	uiPerfPort->mp_Node.ln_Name = (STRPTR)UI_PERF_PORT;
	AddPort(uiPerfPort);
	if (!uiPerfFrequency || !uiPerfBegin(UI_STARTUP))
		return FALSE;
	uiPerfStarted = uiPerfStamp();
	return TRUE;
}

static UWORD uiPerfRowId(const ProbeGameRecord *game)
{
	if (!game)
		return 0;
	const size_t offset = sizeof(UI_PERF_PATH) - 1;
	if (strncmp(game->path, UI_PERF_PATH, offset))
		return 0;
	const char *path = game->path + offset;
	UWORD value = 0;
	for (unsigned int i = 0; i < 4; i++)
	{
		if (path[i] < '0' || path[i] > '9')
			return 0;
		value = value * 10 + path[i] - '0';
	}
	return value <= UI_PERF_MAX_ROWS && !strcmp(path + 4, "/Run.slave") ? value : 0;
}

/* The product's bounded copy changed names across revisions. */
static void uiPerfCopy(char *target, const char *source, size_t size)
{
	size_t length = 0;
	while (length + 1 < size && source[length])
	{
		target[length] = source[length];
		length++;
	}
	target[length] = '\0';
}

static BOOL uiPerfSnapshot(const struct NativeWindow *ui, struct UiPerfMessage *request)
{
	ULONG selected = (ULONG)-1;
	GetAttr(LISTBROWSER_TotalNodes, ui->list.games, &request->rowCount);
	GetAttr(LISTBROWSER_Selected, ui->list.games, &selected);
	request->group = ui->list.groupIndex;
	request->selectedIndex = (LONG)selected;
	request->selectedId = uiPerfRowId(nativeListSelection(&ui->list));
	request->picture = uiPerfPicture;
	uiPerfCopy(request->query, ui->list.state.query, sizeof(request->query));
	ULONG pending = 0;
	GetAttr(STRINGA_TextVal, ui->list.search, &pending);
	uiPerfCopy(request->pending, pending ? (const char *)pending : "", sizeof(request->pending));
	request->windowW = ui->window->Width;
	request->windowH = ui->window->Height;
	const struct Gadget *search = (const struct Gadget *)ui->list.search;
	request->searchX = ui->window->LeftEdge + search->LeftEdge + search->Width / 2;
	request->searchY = ui->window->TopEdge + search->TopEdge + search->Height / 2;
	request->compact = ui->list.group != NULL;
	const struct Gadget *group = (const struct Gadget *)(ui->list.group ? ui->list.group : ui->list.library);
	request->groupX = ui->window->LeftEdge + group->LeftEdge + group->Width / 2;
	request->groupY = ui->window->TopEdge + group->TopEdge + (ui->list.group ? group->Height / 2 : 0);
	if (request->command == UI_PERF_LIST_BOX)
	{
		const struct Gadget *games = (const struct Gadget *)ui->list.games;
		request->listX = ui->window->LeftEdge + games->LeftEdge;
		request->listY = ui->window->TopEdge + games->TopEdge;
		request->listW = games->Width;
		request->listH = games->Height;
		return GetAttr(LISTBROWSER_Top, ui->list.games, &request->listTop) != 0;
	}
	if (request->command != UI_PERF_ROWS)
		return TRUE;
	ULONG count = 0;
	for (struct Node *row = ui->list.rows.lh_Head; row->ln_Succ; row = row->ln_Succ)
	{
		if (count == UI_PERF_MAX_ROWS)
			return FALSE;
		ULONG data = 0;
		GetListBrowserNodeAttrs(row, LBNA_UserData, &data, TAG_DONE);
		request->rows[count++] = uiPerfRowId((const ProbeGameRecord *)data);
	}
	return count == request->rowCount;
}

static BOOL uiPerfCaptureRows(const struct NativeWindow *ui, struct UiPerfMessage *request)
{
	static const char *const captures[] = {
		"LauncherTest:startup-rows.bin", "LauncherTest:launch-ui-favourites.bin",
		"LauncherTest:launch-ui-search.bin", "LauncherTest:launch-ui-restored.bin",
	};
	return !uiPerfActive && uiPerfSamples[UI_STARTUP].recorded &&
		request->stage < sizeof(captures) / sizeof(captures[0]) &&
		captureBenchmarkRows(ui->list.games, captures[request->stage],
			UI_STARTUP_MAX_ROWS, &request->rowCount);
}

static BOOL uiPerfDumpLiveRecords(void)
{
	if (uiPerfActive || !uiPerfSamples[UI_STARTUP].recorded)
		return FALSE;
	FILE *out = fopen("LauncherTest:startup-live.records", "wb");
	if (!out)
		return FALSE;
	BOOL wrote = dumpLibraryRecords(out);
	return fclose(out) == 0 && wrote;
}

static BOOL uiPerfCaptureLaunchPreview(const struct NativeWindow *ui, BOOL gamePreview)
{
	ULONG selected = ~0UL;
	BOOL drawn = gamePreview ? uiPerfGamePreviewDrawn && uiPerfPicture == UI_GAME_PICTURE :
		uiPerfFallbackDrawn && uiPerfPicture == UI_DEFAULT_PICTURE;
	if (uiPerfActive || !uiPerfSamples[UI_STARTUP].recorded || !drawn ||
	    !GetAttr(LISTBROWSER_Selected, ui->list.games, &selected) || selected != 0)
		return FALSE;
	const ProbeGameRecord *game = nativeListSelection(&ui->list);
	if (!game)
		return FALSE;
	FILE *out = fopen("LauncherTest:launch-ui-selection.path", "wb");
	if (!out)
		return FALSE;
	BOOL wrote = fputs(game->path, out) >= 0;
	return fclose(out) == 0 && wrote;
}

/* Intuition applies the new box later and reports it as IDCMP_NEWSIZE to the normal event loop. */
static BOOL uiPerfResize(const struct NativeWindow *ui, struct UiPerfMessage *request)
{
	struct Window *window = ui->window;
	const struct Screen *screen = window->WScreen;
	LONG width = request->windowW ? request->windowW : window->MinWidth;
	LONG height = request->windowH ? request->windowH : window->Height;
	if (height < window->MinHeight)
		height = window->MinHeight;
	if (width < window->MinWidth || window->LeftEdge + width > screen->Width ||
	    window->TopEdge + height > screen->Height)
		return FALSE;
	request->windowW = width;
	request->windowH = height;
	ChangeWindowBox(window, window->LeftEdge, window->TopEdge, width, height);
	return TRUE;
}

static void uiPerfCommands(const struct NativeWindow *ui)
{
	struct UiPerfMessage *request;
	while ((request = (struct UiPerfMessage *)GetMsg(uiPerfPort)))
	{
		if (request->message.mn_Length == sizeof(*request))
		{
			switch (request->command)
			{
				case UI_PERF_STATE:
				case UI_PERF_ROWS:
				case UI_PERF_LIST_BOX:
					request->ok = uiPerfSnapshot(ui, request);
					break;
				case UI_PERF_ATTACHED_ROWS:
					request->ok = uiPerfCaptureRows(ui, request);
					break;
				case UI_PERF_LAUNCH_PREVIEW:
					request->ok = uiPerfCaptureLaunchPreview(ui, request->stage != 0);
					break;
				case UI_PERF_LIVE_RECORDS:
					request->ok = uiPerfDumpLiveRecords();
					break;
				case UI_PERF_RESIZE:
					request->ok = uiPerfResize(ui, request);
					break;
				case UI_PERF_BEGIN:
					request->ok = uiPerfBegin(request->stage);
					break;
				case UI_PERF_END:
					request->ok = uiPerfEnd(request->stage);
					break;
				default:
					request->ok = FALSE;
					break;
			}
		}
		ReplyMsg(&request->message);
	}
}

static void uiPerfClose(void)
{
	uiPerfActive = FALSE;
	if (TimerBase && uiPerfPort && uiPerfPort->mp_Node.ln_Name)
	{
		RemPort(uiPerfPort);
		static const char *const stages[] = { "startup", "search-1", "search-2", "groups", "navigation",
			"first-preview", "layout" };
		static const char *const phases[] = { "list", "detach-free", "visit-alloc", "attach-sort",
			"selection", "choices", "row-alloc", "move", "preview", "default-load", "game-load",
			"default-decode", "game-decode", "icon-attempt", "render",
			"csv-load", "window-open", "startup-ready", "preview-layout", "layout-mode" };
		FILE *out = fopen("LauncherTest:ui-perf.txt", "w");
		if (out)
		{
			fprintf(out, "frequency %lu\n", uiPerfFrequency);
			for (ULONG stage = 0; stage < UI_STAGES; stage++)
			{
				if (!uiPerfSamples[stage].recorded)
					continue;
				fprintf(out, "memory %s %lu %lu %lu %lu\n", stages[stage],
					uiPerfSamples[stage].chipBefore, uiPerfSamples[stage].chipAfter,
					uiPerfSamples[stage].fastBefore, uiPerfSamples[stage].fastAfter);
#ifndef UI_PERF_NO_MEMORY_SAMPLING
				fprintf(out, "low-memory %s %lu %lu %lu %lu %lu\n", stages[stage],
					uiPerfMemory[stage].chip, uiPerfMemory[stage].fast,
					uiPerfMemory[stage].largestChip, uiPerfMemory[stage].largestFast,
					uiPerfMemory[stage].samples);
#endif
				for (ULONG phase = 0; phase < UI_PHASES; phase++)
				{
					const struct UiPerfCount *count = &uiPerfSamples[stage].counters[phase];
					fprintf(out, "phase %s %s %lu %lu\n", stages[stage], phases[phase], count->ticks, count->calls);
				}
			}
			fclose(out);
		}
	}
	if (TimerBase)
		CloseDevice((struct IORequest *)uiPerfTimer);
	if (uiPerfTimer)
		DeleteIORequest((struct IORequest *)uiPerfTimer);
	if (uiPerfTimerPort)
		DeleteMsgPort(uiPerfTimerPort);
	if (uiPerfPort)
		DeleteMsgPort(uiPerfPort);
}
