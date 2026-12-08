#ifndef TEST_SCAN_PHASES_H
#define TEST_SCAN_PHASES_H

#include <devices/timer.h>
#include <proto/timer.h>

enum ScanPhase { SCAN_TOTAL, SCAN_PATH, SCAN_TITLE, SCAN_LOCK, SCAN_UNLOCK,
	SCAN_EXAMINE, SCAN_EXNEXT, SCAN_NAME_FROM_LOCK,
	SCAN_HEADER, SCAN_SAVE, SCAN_TITLE_INDEX,
	SCAN_CHILD_LOCK, SCAN_CURRENT_DIR, SCAN_PHASES };

extern ULONG scanPhaseTicks[SCAN_PHASES];
extern ULONG scanPhaseCalls[SCAN_PHASES];

static ULONG scanPhaseStamp(void)
{
	struct EClockVal clock;
	if (!TimerBase)
		return 0;
	ReadEClock(&clock);
	return clock.ev_lo;
}

static void scanPhaseRecord(enum ScanPhase phase, ULONG start)
{
	scanPhaseTicks[phase] += scanPhaseStamp() - start;
	scanPhaseCalls[phase]++;
}

#endif
