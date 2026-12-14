#include <devices/timer.h>
#include <proto/timer.h>
#include "benchmark-memory-input.h"
#include "scan-phases-status-input.h"

struct Device *TimerBase;

enum { SCAN_POLL_VBLANKS = 3, SCAN_REPLY_POLLS = 100 };

static struct ScanBenchStatus scanBenchStatus(void)
{
	struct ScanBenchStatus status = {0};
	Forbid();
	struct ScanBenchPort *port = (struct ScanBenchPort *)FindPort(SCAN_BENCH_PORT);
	if (port)
		status = port->status;
	Permit();
	return status;
}

static BOOL requestScanBench(enum ScanBenchState state, enum ScanBenchCommand command)
{
	Forbid();
	struct ScanBenchPort *port = (struct ScanBenchPort *)FindPort(SCAN_BENCH_PORT);
	BOOL sent = port && port->status.state == state && port->command == SCAN_BENCH_IDLE;
	if (sent)
	{
		port->command = command;
		Signal(port->port.mp_SigTask, 1UL << port->port.mp_SigBit);
	}
	Permit();
	return sent;
}

static BOOL confirmScanBenchFocus(void)
{
	if (requestScanBench(SCAN_BENCH_STARTUP, SCAN_BENCH_FOCUS))
	{
		for (int attempt = 0; attempt < SCAN_REPLY_POLLS; attempt++)
		{
			struct ScanBenchStatus status = scanBenchStatus();
			if (status.focusReplied)
			{
				if (status.state == SCAN_BENCH_ARMED && status.focus == SCAN_FOCUS_OK)
				{
					printf("SCAN_FOCUS %lu\n", status.focus);
					fflush(stdout);
					return TRUE;
				}
				printf("FAIL: scan focus reply: active %d, requester clear %d, scan menu enabled %d\n",
					!!(status.focus & SCAN_FOCUS_ACTIVE), !!(status.focus & SCAN_FOCUS_NO_REQUESTER),
					!!(status.focus & SCAN_FOCUS_MENU));
				if (status.focus == SCAN_FOCUS_OK)
					puts("FAIL: scan probe could not open the E-clock timer");
				return FALSE;
			}
			if (status.state == SCAN_BENCH_ABSENT)
				break;
			Delay(SCAN_POLL_VBLANKS);
		}
	}
	puts("FAIL: scan focus was not acknowledged by the launcher event loop");
	return FALSE;
}

static BOOL captureScanBenchRows(void)
{
	if (requestScanBench(SCAN_BENCH_READY, SCAN_BENCH_CAPTURE))
	{
		for (int attempt = 0; attempt < SCAN_REPLY_POLLS; attempt++)
		{
			struct ScanBenchStatus status = scanBenchStatus();
			if (status.captureReplied)
			{
				if (status.captured)
				{
					printf("SCAN_ROWS %lu -1\n", status.rows);
					return TRUE;
				}
				puts("FAIL: could not capture the refreshed attached rows with empty selection");
				return FALSE;
			}
			if (status.state == SCAN_BENCH_ABSENT)
				break;
			Delay(SCAN_POLL_VBLANKS);
		}
	}
	puts("FAIL: scan row capture did not receive a reply from launcher");
	return FALSE;
}

static BOOL waitForScanBenchStartup(ULONG expectedRows)
{
	for (int attempt = 0; attempt < 600; attempt++)
	{
		struct ScanBenchStatus status = scanBenchStatus();
		if (status.state == SCAN_BENCH_STARTUP)
		{
			if (status.startupRows == expectedRows)
			{
				printf("Scan probe published %lu visible startup rows\n", status.startupRows);
				fflush(stdout);
				return TRUE;
			}
			printf("FAIL: expected %lu visible startup rows, got %lu\n", expectedRows, status.startupRows);
			return FALSE;
		}
		Delay(5);
	}
	puts("FAIL: scan probe did not report startup readiness");
	return FALSE;
}

static BOOL waitForScanBenchWindow(struct Screen *screen, struct WindowState *state)
{
	for (int attempt = 0; attempt < 600; attempt++)
	{
		if (snapshot(screen, state) && !strcmp(state->title, APP_DISPLAY_NAME) && !state->requesting)
			return TRUE;
		Delay(5);
	}
	/* Copy window titles while Intuition owns the list, then log them unlocked. */
	char titles[8][80];
	unsigned int count = 0;
	ULONG lock = LockIBase(0);
	for (struct Window *window = screen->FirstWindow; window && count < 8; window = window->NextWindow)
	{
		strncpy(titles[count], window->Title ? window->Title : "(no title)", sizeof(titles[0]) - 1);
		titles[count++][sizeof(titles[0]) - 1] = '\0';
	}
	UnlockIBase(lock);
	for (unsigned int i = 0; i < count; i++)
		printf("Window: %s\n", titles[i]);
	puts("FAIL: launcher window did not become ready");
	return FALSE;
}

/* Open the exact file locked at the timing marker. OpenFromLock consumes it on success. */
static BOOL captureScanBenchList(BPTR saved, const char *snapshotPath)
{
	BPTR source = OpenFromLock(saved);
	if (!source)
	{
		UnLock(saved);
		return FALSE;
	}
	FILE *snapshot = fopen(snapshotPath, "wb");
	BOOL success = snapshot != NULL;
	if (snapshot)
	{
		char block[2048];
		LONG bytes = 0;
		while (success && (bytes = Read(source, block, sizeof(block))) > 0)
			success = fwrite(block, 1, bytes, snapshot) == (size_t)bytes;
		success = fclose(snapshot) == 0 && bytes == 0 && success;
	}
	return Close(source) && success;
}

static LONG scanBenchFileKey(BPTR file)
{
	return ((const struct FileLock *)BADDR(file))->fl_Key;
}

static BOOL scanBenchEmptySnapshot(const char *path)
{
	static const char expected[] = "@locations\nPBENCH:Games\nD\n@\n";
	char bytes[sizeof(expected)];
	BPTR input = Open(path, MODE_OLDFILE);
	if (!input)
		return FALSE;
	LONG length = Read(input, bytes, sizeof(bytes));
	Close(input);
	return length == sizeof(expected) - 1 && !memcmp(bytes, expected, length);
}

static BOOL scanBenchInitialFile(const char *path, BOOL rescan, LONG *originalKey)
{
	BPTR file = Lock(path, SHARED_LOCK);
	if (!file)
	{
		if (!rescan && IoErr() == ERROR_OBJECT_NOT_FOUND)
			return TRUE;
		puts("FAIL: could not verify the starting saved list");
		return FALSE;
	}
	if (rescan)
	{
		/* OFS/FFS keys identify the file header block. The replacement is
		   staged while the original still exists, so its key must differ. */
		struct InfoData *info = AllocMem(sizeof(*info), MEMF_ANY);
		if (info)
		{
			if (Info(file, info) && info->id_DiskType >= ID_DOS_DISK && info->id_DiskType <= ID_COMPLONG_FFS_DISK)
				*originalKey = scanBenchFileKey(file);
			FreeMem(info, sizeof(*info));
		}
	}
	UnLock(file);
	if (*originalKey)
		return TRUE;
	if (!rescan && scanBenchEmptySnapshot(path))
		return TRUE;
	puts(rescan ? "FAIL: rescan requires a saved list with an AmigaDOS OFS/FFS file key" :
		"FAIL: initial scan started with a nonempty or unexpected saved list");
	return FALSE;
}

struct ScanMemoryObservation
{
	struct EClockVal at;
	struct BenchMemory memory;
};

static void observeScanMemory(struct ScanMemoryObservation *observation, struct BenchMemory *lowest)
{
	Forbid();
	ReadEClock(&observation->at);
	observation->memory = readBenchMemory();
	Permit();
	retainBenchMemory(lowest, &observation->memory);
}

static void reportScanMemory(const char *point, const struct ScanMemoryObservation *observation)
{
	const struct BenchMemory *memory = &observation->memory;
	printf("SCAN_OBSERVED %s %lu %lu %lu %lu %lu %lu\n", point,
		observation->at.ev_hi, observation->at.ev_lo, memory->chip, memory->fast,
		memory->largestChip, memory->largestFast);
}

static BOOL measureScan(struct IOStdReq *io, struct Screen *screen, ULONG rows, BOOL rescan, BOOL sampleMemory,
	const char *path, const char *snapshotPath)
{
	struct WindowState state;
	if (rows && !waitForScanBenchStartup(rescan ? rows : 0))
		return FALSE;
	if (!waitForScanBenchWindow(screen, &state))
		return FALSE;
	if (!rows)
		Delay(50); /* The legacy window can appear before its startup requester. */
	if (!waitForScanBenchWindow(screen, &state) ||
	    !click(io, screen, state.left + state.width / 2, state.top + state.borderTop / 2))
	{
		puts("FAIL: could not focus the launcher window");
		return FALSE;
	}

	LONG originalKey = 0;
	if (!scanBenchInitialFile(path, rescan, &originalKey))
		return FALSE;
	if (rows)
	{
		if (!confirmScanBenchFocus())
			return FALSE;
	}
	else
		Delay(5);

	/* Encoded candidates have an older menu and scan directly from the shortcut. */
	BOOL dialog = scanMenuReady(screen);
	if (dialog && (!pressMenuKey(io, KEY_SCAN) || !waitForScanDialog(screen)))
		return FALSE;
	/* Measure free memory at submission, after the location dialog is ready. */
	struct BenchMemory lowest = {0};
	struct ScanMemoryObservation before = {0}, afterSave = {0}, afterReady = {0};
	if (sampleMemory)
		observeScanMemory(&before, &lowest);
	else
	{
		Forbid();
		before.memory.chip = AvailMem(MEMF_CHIP);
		before.memory.fast = AvailMem(MEMF_FAST);
		Permit();
	}
	struct EClockVal start, now, savedAt = {0};
	const ULONG frequency = ReadEClock(&start);
	if (!frequency || !(dialog ? pressScanDefault(io) : pressMenuKey(io, KEY_SCAN)))
	{
		puts("FAIL: could not submit the native scan shortcut");
		return FALSE;
	}

	BPTR saved = 0;
	BOOL ready = FALSE;
	struct ScanBenchStatus status = {0};
	do
	{
		Delay(SCAN_POLL_VBLANKS);
		ReadEClock(&now);
		if (rows && !ready)
		{
			status = scanBenchStatus();
			if (status.state == SCAN_BENCH_ARMED && now.ev_lo - start.ev_lo < frequency * SCAN_DISPATCH_SECONDS)
			{
				if (sampleMemory)
					sampleBenchMemory(&lowest, NULL, NULL);
				continue;
			}
			BOOL dispatched = status.state == SCAN_BENCH_STARTED ||
				status.state == SCAN_BENCH_SAVE_COMMITTED || status.state == SCAN_BENCH_READY;
			if (status.state == SCAN_BENCH_ARMED ||
			    (dispatched && status.started.ev_lo - start.ev_lo > frequency * SCAN_DISPATCH_SECONDS))
			{
				printf("FAIL: scan did not start within %u seconds; "
					"raw key events %lu (last %lu), menu picks %lu (last %lu)\n",
					SCAN_DISPATCH_SECONDS, status.rawKeys, status.lastRawKey,
					status.menuPicks, status.lastMenuPick);
				goto failed;
			}
			if (!dispatched)
			{
				puts("FAIL: dispatched scan did not complete successfully");
				goto failed;
			}
			if (status.state == SCAN_BENCH_READY)
			{
				if (status.frequency != frequency || status.rows != rows)
				{
					printf("FAIL: scan refresh returned %lu rows, expected %lu; E-clock %lu\n",
						status.rows, rows, status.frequency);
					goto failed;
				}
				if (sampleMemory)
					observeScanMemory(&afterReady, &lowest);
				ready = TRUE;
			}
		}
		/* Extended runs may only lock the saved list once save and backup cleanup succeeded. */
		if (!saved && (!rows || status.state == SCAN_BENCH_SAVE_COMMITTED || status.state == SCAN_BENCH_READY))
		{
			saved = Lock(path, SHARED_LOCK);
			if (saved)
			{
				ReadEClock(&savedAt);
				if (sampleMemory)
					observeScanMemory(&afterSave, &lowest);
			}
		}
		if (saved && (!rows || ready))
			break;
		if (sampleMemory)
			sampleBenchMemory(&lowest, NULL, NULL);
		ReadEClock(&now);
	} while (now.ev_lo - start.ev_lo < frequency * SCAN_DEADLINE_SECONDS);
	if (!saved || (rows && !ready))
	{
		puts(saved ? "FAIL: scan timed out waiting for list refresh" :
			"FAIL: scan timed out waiting for the first readable saved list");
		goto failed;
	}

	printf("SCAN_MARKER %lu %lu %lu %lu %lu %u %lu %lu %lu %lu\n", frequency, start.ev_hi,
		start.ev_lo, savedAt.ev_hi, savedAt.ev_lo, SCAN_POLL_VBLANKS, before.memory.chip,
		before.memory.fast, afterSave.memory.chip, afterSave.memory.fast);
	if (rows)
	{
		printf("SCAN_STARTED %lu %lu\n", status.started.ev_hi, status.started.ev_lo);
		printf("SCAN_SAVE_COMMITTED %lu %lu\n", status.committed.ev_hi, status.committed.ev_lo);
		printf("SCAN_READY %lu %lu %lu %lu\n", status.finished.ev_hi, status.finished.ev_lo,
			status.startupRows, status.rows);
		if (sampleMemory)
		{
			reportScanMemory("before", &before);
			reportScanMemory("saved", &afterSave);
			reportScanMemory("ready", &afterReady);
		}
	}
	if (sampleMemory)
		printf("SCAN_MEMORY %lu %lu %lu %lu %lu\n", lowest.chip, lowest.fast,
			lowest.largestChip, lowest.largestFast, lowest.samples);
	if (rescan)
		printf("SCAN_RESCAN_FILE %ld %ld\n", originalKey, scanBenchFileKey(saved));
	fflush(stdout);

	if (!captureScanBenchList(saved, snapshotPath))
	{
		puts("FAIL: could not copy the saved list locked at first shared access");
		return FALSE;
	}
	/* The EasyRequest blocks the app's runWindow loop used by row capture.
	 * Timing and saved-list evidence are already recorded above. */
	if (dialog && !dismissScanSuccess(io, screen, FALSE, 20))
		return FALSE;
	if (rows && !captureScanBenchRows())
		return FALSE;

	for (int attempt = 0; attempt < 60; attempt++)
	{
		if (!snapshot(screen, &state))
			return TRUE;
		/* The legacy list may still be refreshing when the save completes. */
		if ((!rows || !attempt) && !pressMenuKey(io, KEY_QUIT))
			return FALSE;
		Delay(50);
	}
	puts("FAIL: launcher did not close after saving");
	return FALSE;

failed:
	if (saved)
		UnLock(saved);
	return FALSE;
}

static BOOL exerciseScanBench(struct MsgPort *port, struct IOStdReq *input, struct Screen *screen,
	int argc, char **argv)
{
	ULONG rows = 0;
	BOOL rescan = FALSE, sampleMemory = TRUE;
	const char *filename = CSV_LIST_NAME;
	if (argc == 3)
		filename = argv[2];
	if (argc > 3)
	{
		if ((argc != 5 && argc != 6) || (strcmp(argv[2], "ready") && strcmp(argv[2], "rescan")) ||
		    (strcmp(argv[4], "memory") && strcmp(argv[4], "timing")))
			return FALSE;
		char *end;
		rows = strtoul(argv[3], &end, 10);
		if (*argv[3] < '1' || *argv[3] > '9' || !rows || *end)
			return FALSE;
		rescan = !strcmp(argv[2], "rescan");
		sampleMemory = !strcmp(argv[4], "memory");
		if (argc == 6)
			filename = argv[5];
	}
	char path[SAVED_LIST_PATH_SIZE];
	if (!savedListPath(path, filename))
	{
		puts("FAIL: invalid saved-list filename");
		return FALSE;
	}
	const char *snapshotPath = !strcmp(filename, CSV_LIST_NAME) ?
		"LauncherTest:at-marker.csv" : "LauncherTest:at-marker.raw";
	struct timerequest *timer = (struct timerequest *)CreateIORequest(port, sizeof(*timer));
	BOOL success = FALSE;
	if (timer && !OpenDevice(TIMERNAME, UNIT_ECLOCK, (struct IORequest *)timer, 0))
	{
		TimerBase = timer->tr_node.io_Device;
		success = measureScan(input, screen, rows, rescan, sampleMemory, path, snapshotPath);
		CloseDevice((struct IORequest *)timer);
	}
	if (timer)
		DeleteIORequest((struct IORequest *)timer);
	return success;
}
