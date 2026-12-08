/* Timing and counters for copies of the native UI source used by the benchmark. */
#ifndef UI_PERF_PHASES_H
#define UI_PERF_PHASES_H

#include <devices/timer.h>
#include <proto/timer.h>
#include "ui-perf-wire-input.h"

enum UiPerfPhase {
	UI_LIST_TOTAL, UI_LIST_CLEAR, UI_LIST_VISIT, UI_LIST_ATTACH_SORT,
	UI_LIST_SELECTION, UI_CHOICES, UI_ROW_ALLOC, UI_MOVE, UI_PREVIEW,
	UI_DEFAULT_LOAD, UI_GAME_LOAD, UI_DEFAULT_DECODE, UI_GAME_DECODE,
	UI_ICON_ATTEMPT, UI_RENDER, UI_CSV_LOAD, UI_WINDOW_OPEN, UI_STARTUP_READY,
	UI_PREVIEW_LAYOUT, UI_LAYOUT_MODE, UI_PHASES
};
struct UiPerfCount { ULONG ticks, calls; };
extern BOOL uiPerfActive;
extern struct UiPerfCount uiPerfCounters[UI_PHASES];
extern UWORD uiPerfPicture;
extern BOOL uiPerfFallbackDrawn;
extern BOOL uiPerfGamePreviewDrawn;
#ifndef UI_PERF_NO_MEMORY_SAMPLING
void uiPerfObserveMemory(void);
#endif

static ULONG uiPerfStamp(void)
{
	struct EClockVal time;
	if (!uiPerfActive)
		return 0;
	ReadEClock(&time);
	return time.ev_lo;
}

static void uiPerfRecord(enum UiPerfPhase phase, ULONG start)
{
	if (uiPerfActive)
	{
		uiPerfCounters[phase].ticks += uiPerfStamp() - start;
		uiPerfCounters[phase].calls++;
#ifndef UI_PERF_NO_MEMORY_SAMPLING
		if (phase == UI_CSV_LOAD || phase == UI_LIST_VISIT || phase == UI_LIST_ATTACH_SORT ||
		    phase == UI_PREVIEW || phase == UI_CHOICES)
			uiPerfObserveMemory();
#endif
	}
}

static void uiPerfHit(enum UiPerfPhase phase)
{
	if (uiPerfActive)
		uiPerfCounters[phase].calls++;
}
#endif
