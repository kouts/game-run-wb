/* Included in the benchmark copy of the native main source. */
#include "benchmark-rows-capture.h"
#include "scan-phases.h"
#include "scan-phases-status-input.h"

struct Device *TimerBase;
ULONG scanPhaseTicks[SCAN_PHASES];
ULONG scanPhaseCalls[SCAN_PHASES];
static struct MsgPort *scanPhasePort;
static struct timerequest *scanPhaseTimer;
static ULONG scanPhaseFrequency;
static struct ScanBenchPort scanBenchPort;

static void scanBenchPublish(ULONG startupRows)
{
	BPTR enabled = Lock(SCAN_BENCH_ENABLE, SHARED_LOCK);
	if (!enabled)
		return;
	UnLock(enabled);
	LONG signal = AllocSignal(-1);
	if (signal < 0)
		return;
	scanBenchPort.status.startupRows = startupRows;
	scanBenchPort.status.state = SCAN_BENCH_STARTUP;
	scanBenchPort.port.mp_Node.ln_Name = (STRPTR)SCAN_BENCH_PORT;
	scanBenchPort.port.mp_Node.ln_Type = NT_MSGPORT;
	scanBenchPort.port.mp_Flags = PA_SIGNAL;
	scanBenchPort.port.mp_SigBit = signal;
	scanBenchPort.port.mp_SigTask = FindTask(NULL);
	NewList(&scanBenchPort.port.mp_MsgList);
	AddPort(&scanBenchPort.port);
}

static ULONG scanBenchSignal(void)
{
	return scanBenchPort.status.state == SCAN_BENCH_ABSENT ? 0 : 1UL << scanBenchPort.port.mp_SigBit;
}

static void scanPhaseOpen(void)
{
	if (scanPhasePort)
		return;
	scanPhasePort = CreateMsgPort();
	if (scanPhasePort)
		scanPhaseTimer = (struct timerequest *)CreateIORequest(scanPhasePort, sizeof(*scanPhaseTimer));
	if (scanPhaseTimer && !OpenDevice(TIMERNAME, UNIT_ECLOCK, (struct IORequest *)scanPhaseTimer, 0))
	{
		TimerBase = scanPhaseTimer->tr_node.io_Device;
		struct EClockVal clock;
		scanPhaseFrequency = ReadEClock(&clock);
		memset(scanPhaseTicks, 0, sizeof(scanPhaseTicks));
		memset(scanPhaseCalls, 0, sizeof(scanPhaseCalls));
	}
}

static BOOL scanBenchMenuEnabled(const struct Window *window)
{
	if (!(window->IDCMPFlags & IDCMP_MENUPICK))
		return FALSE;
	for (const struct Menu *menu = window->MenuStrip; menu; menu = menu->NextMenu)
	{
		if (!(menu->Flags & MENUENABLED))
			continue;
		for (struct MenuItem *item = menu->FirstItem; item; item = item->NextItem)
			if (GTMENUITEM_USERDATA(item) == (APTR)SCAN_MENU_USER_DATA)
				return (item->Flags & (ITEMENABLED | COMMSEQ)) == (ITEMENABLED | COMMSEQ);
	}
	return FALSE;
}

static void scanBenchCommands(const struct NativeWindow *ui)
{
	Forbid();
	enum ScanBenchCommand command = scanBenchPort.command;
	scanBenchPort.command = SCAN_BENCH_IDLE;
	Permit();
	if (command == SCAN_BENCH_FOCUS && scanBenchPort.status.state == SCAN_BENCH_STARTUP)
	{
		scanPhaseOpen();
		ULONG lock = LockIBase(0);
		const struct Window *window = ui->window;
		ULONG focus = (window->Flags & WFLG_WINDOWACTIVE ? SCAN_FOCUS_ACTIVE : 0) |
			(!window->FirstRequest ? SCAN_FOCUS_NO_REQUESTER : 0) |
			(scanBenchMenuEnabled(window) ? SCAN_FOCUS_MENU : 0);
		UnlockIBase(lock);
		Forbid();
		scanBenchPort.status.focus = focus;
		scanBenchPort.status.focusReplied = TRUE;
		scanBenchPort.status.state = focus == SCAN_FOCUS_OK && scanPhaseFrequency ?
			SCAN_BENCH_ARMED : SCAN_BENCH_FAILED;
		Permit();
	}
	else if (command == SCAN_BENCH_CAPTURE && scanBenchPort.status.state == SCAN_BENCH_READY)
	{
		ULONG rows = 0;
		BOOL captured = captureBenchmarkRows(ui->list.games, SCAN_BENCH_ROWS,
			scanBenchPort.status.rows, &rows);
		Forbid();
		scanBenchPort.status.captured = captured && rows == scanBenchPort.status.rows;
		scanBenchPort.status.captureReplied = TRUE;
		Permit();
	}
}

static void scanBenchTrace(ULONG eventClass, ULONG action)
{
	if (scanBenchPort.status.state != SCAN_BENCH_ARMED)
		return;
	Forbid();
	if (eventClass == WMHI_RAWKEY)
	{
		scanBenchPort.status.rawKeys++;
		scanBenchPort.status.lastRawKey = action;
	}
	else
	{
		scanBenchPort.status.menuPicks++;
		scanBenchPort.status.lastMenuPick = action;
	}
	Permit();
}

static void scanBenchStart(void)
{
	if (scanBenchPort.status.state != SCAN_BENCH_ARMED)
		return;
	struct EClockVal started;
	ULONG frequency = ReadEClock(&started);
	Forbid();
	scanBenchPort.status.started = started;
	scanBenchPort.status.frequency = frequency;
	scanBenchPort.status.state = frequency ? SCAN_BENCH_STARTED : SCAN_BENCH_FAILED;
	Permit();
}

static void scanBenchSaveCommitted(void)
{
	if (scanBenchPort.status.state != SCAN_BENCH_STARTED)
		return;
	Forbid();
	ULONG frequency = ReadEClock(&scanBenchPort.status.committed);
	scanBenchPort.status.state = frequency == scanBenchPort.status.frequency ?
		SCAN_BENCH_SAVE_COMMITTED : SCAN_BENCH_FAILED;
	Permit();
}

static void scanBenchFinish(ULONG rows)
{
	enum ScanBenchState state = scanBenchPort.status.state;
	if (state != SCAN_BENCH_STARTED && state != SCAN_BENCH_SAVE_COMMITTED)
		return;
	Forbid();
	ULONG frequency = ReadEClock(&scanBenchPort.status.finished);
	scanBenchPort.status.rows = rows;
	scanBenchPort.status.state = frequency == scanBenchPort.status.frequency &&
		state == SCAN_BENCH_SAVE_COMMITTED && rows ?
		SCAN_BENCH_READY : SCAN_BENCH_FAILED;
	Permit();
}

static void scanPhaseReport(void)
{
	if (TimerBase)
	{
		CloseDevice((struct IORequest *)scanPhaseTimer);
		TimerBase = NULL;
		static const char *const names[] = { "scan", "path", "title", "lock", "unlock", "examine",
			"exnext", "name-from-lock", "metadata-lock", "header", "metadata", "save", "title-index",
			"info", "info-id-444f5301", "info-id-444f5303", "info-id-444f5307", "info-id-other", "info-failed",
			"child-lock", "current-dir" };
		FILE *file = fopen("GameLaunchTest:scan-phases.txt", "w");
		if (file)
		{
			fprintf(file, "frequency %lu\n", scanPhaseFrequency);
			for (unsigned int i = 0; i < SCAN_PHASES; i++)
				fprintf(file, "%s %lu %lu\n", names[i], scanPhaseTicks[i], scanPhaseCalls[i]);
			fclose(file);
		}
	}
	if (scanPhaseTimer)
		DeleteIORequest((struct IORequest *)scanPhaseTimer);
	if (scanPhasePort)
		DeleteMsgPort(scanPhasePort);
	scanPhaseTimer = NULL;
	scanPhasePort = NULL;
}

static void scanBenchClose(void)
{
	if (scanBenchPort.status.state == SCAN_BENCH_ABSENT)
		return;
	RemPort(&scanBenchPort.port);
	FreeSignal(scanBenchPort.port.mp_SigBit);
	/* Write the phase report after the driver has observed and sampled the refreshed list. */
	scanPhaseReport();
}
