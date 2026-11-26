#ifndef GAMELAUNCH_TEST_SCAN_PHASES_H
#define GAMELAUNCH_TEST_SCAN_PHASES_H

#include <devices/timer.h>
#include <proto/timer.h>

enum ScanPhase { SCAN_TOTAL, SCAN_PATH, SCAN_TITLE, SCAN_LOCK, SCAN_UNLOCK,
	SCAN_EXAMINE, SCAN_EXNEXT, SCAN_NAME_FROM_LOCK, SCAN_METADATA_LOCK,
	SCAN_HEADER, SCAN_METADATA, SCAN_SAVE, SCAN_TITLE_INDEX, SCAN_INFO,
	SCAN_INFO_DOS1, SCAN_INFO_DOS3, SCAN_INFO_DOS7, SCAN_INFO_OTHER, SCAN_INFO_FAILED,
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
