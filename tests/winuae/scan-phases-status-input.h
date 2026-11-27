#ifndef GAMELAUNCH_SCAN_BENCH_STATUS_INPUT_H
#define GAMELAUNCH_SCAN_BENCH_STATUS_INPUT_H

#include <devices/timer.h>
#include <exec/ports.h>

#define SCAN_BENCH_PORT "GameLaunch/scan-bench-v3"
#define SCAN_BENCH_ENABLE "GameLaunchTest:scan-ready-mode"
#define SCAN_BENCH_ROWS "GameLaunchTest:scan-rows.bin"

enum ScanBenchState {
	SCAN_BENCH_ABSENT, SCAN_BENCH_STARTUP, SCAN_BENCH_ARMED, SCAN_BENCH_STARTED,
	SCAN_BENCH_SAVE_COMMITTED, SCAN_BENCH_READY, SCAN_BENCH_FAILED
};
enum ScanBenchCommand { SCAN_BENCH_IDLE, SCAN_BENCH_FOCUS, SCAN_BENCH_CAPTURE };
enum { SCAN_FOCUS_ACTIVE = 1, SCAN_FOCUS_NO_REQUESTER = 2, SCAN_FOCUS_MENU = 4,
	SCAN_FOCUS_OK = SCAN_FOCUS_ACTIVE | SCAN_FOCUS_NO_REQUESTER | SCAN_FOCUS_MENU };
enum { SCAN_DISPATCH_SECONDS = 5, SCAN_DEADLINE_SECONDS = 1800 };

struct ScanBenchStatus
{
	enum ScanBenchState state;
	ULONG startupRows, rows, frequency, focus;
	ULONG rawKeys, menuPicks, lastRawKey, lastMenuPick;
	struct EClockVal started, committed, finished;
	BOOL focusReplied, captureReplied, captured;
};

/* One app-owned mailbox. The driver signals the app and polls its reply under
   Forbid/Permit, so a timeout leaves no message or reply port owned by the driver. */
struct ScanBenchPort
{
	struct MsgPort port;
	enum ScanBenchCommand command;
	struct ScanBenchStatus status;
};

#endif
