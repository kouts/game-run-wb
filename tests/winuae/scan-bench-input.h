#include <devices/timer.h>
#include <proto/timer.h>
#include "benchmark-memory-input.h"

struct Device *TimerBase;

static const char scanBenchList[] = "SYS:ScanBench/gameslist.csv";

static BOOL waitForScanBenchWindow(struct Screen *screen, struct WindowState *state)
{
	for (int attempt = 0; attempt < 600; attempt++)
	{
		if (snapshot(screen, state) && !strcmp(state->title, "GameLaunch") && !state->requesting)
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
	puts("FAIL: GameLaunch window did not become ready");
	return FALSE;
}

static BOOL captureScanBenchList(void)
{
	FILE *source = fopen(scanBenchList, "rb");
	if (!source)
		return FALSE;
	FILE *snapshot = fopen("GameLaunchTest:at-marker.csv", "wb");
	BOOL success = snapshot != NULL;
	if (snapshot)
	{
		char block[2048];
		size_t bytes;
		while (success && (bytes = fread(block, 1, sizeof(block), source)))
			success = fwrite(block, 1, bytes, snapshot) == bytes;
		success = fclose(snapshot) == 0 && success;
	}
	success = !ferror(source) && success;
	return fclose(source) == 0 && success;
}

static BOOL measureInitialScan(struct IOStdReq *io, struct Screen *screen)
{
	enum { POLL_VBLANKS = 3, DEADLINE_SECONDS = 1800 };
	struct WindowState state;
	if (!waitForScanBenchWindow(screen, &state))
		return FALSE;
	/* The window can appear before the native startup requester is installed. */
	Delay(50);
	if (!waitForScanBenchWindow(screen, &state) ||
	    !click(io, screen, state.left + state.width / 2, state.top + state.borderTop / 2))
		return FALSE;
	Delay(5);
	BPTR saved = Lock(scanBenchList, SHARED_LOCK);
	if (saved)
	{
		UnLock(saved);
		puts("FAIL: initial scan started with an existing CSV");
		return FALSE;
	}
	if (IoErr() != ERROR_OBJECT_NOT_FOUND)
		return FALSE;

	struct BenchMemory lowest = {0};
	sampleBenchMemory(&lowest, NULL, NULL);
	const ULONG chipBefore = lowest.chip;
	const ULONG fastBefore = lowest.fast;
	struct EClockVal start, now;
	const ULONG frequency = ReadEClock(&start);
	if (!frequency || !pressMenuKey(io, KEY_SCAN))
		return FALSE;
	do
	{
		Delay(POLL_VBLANKS);
		saved = Lock(scanBenchList, SHARED_LOCK);
		ReadEClock(&now);
		if (saved)
			break;
		sampleBenchMemory(&lowest, NULL, NULL);
	} while (now.ev_lo - start.ev_lo < frequency * DEADLINE_SECONDS);
	if (!saved)
	{
		puts("FAIL: scan did not produce a readable CSV");
		return FALSE;
	}
	ULONG chipAfter, fastAfter;
	sampleBenchMemory(&lowest, &chipAfter, &fastAfter);
	BOOL captured = captureScanBenchList();
	UnLock(saved);
	if (!captured)
	{
		puts("FAIL: could not capture the CSV at first shared access");
		return FALSE;
	}
	printf("SCAN_MARKER %lu %lu %lu %lu %lu %u %lu %lu %lu %lu\n", frequency, start.ev_hi,
		start.ev_lo, now.ev_hi, now.ev_lo, POLL_VBLANKS, chipBefore, fastBefore, chipAfter, fastAfter);
	printf("SCAN_MEMORY %lu %lu %lu %lu %lu\n", lowest.chip, lowest.fast,
		lowest.largestChip, lowest.largestFast, lowest.samples);
	fflush(stdout);

	/* The list may still be refreshing when the save completes. */
	for (int attempt = 0; attempt < 60; attempt++)
	{
		if (!snapshot(screen, &state))
			return TRUE;
		if (!pressMenuKey(io, KEY_QUIT))
			return FALSE;
		Delay(50);
	}
	puts("FAIL: GameLaunch did not close after saving");
	return FALSE;
}

static BOOL exerciseScanBench(struct MsgPort *port, struct IOStdReq *input, struct Screen *screen)
{
	struct timerequest *timer = (struct timerequest *)CreateIORequest(port, sizeof(*timer));
	if (!timer)
		return FALSE;
	BOOL success = FALSE;
	if (!OpenDevice(TIMERNAME, UNIT_ECLOCK, (struct IORequest *)timer, 0))
	{
		TimerBase = timer->tr_node.io_Device;
		success = measureInitialScan(input, screen);
		CloseDevice((struct IORequest *)timer);
	}
	DeleteIORequest((struct IORequest *)timer);
	return success;
}
