/* Included in the benchmark copy of GameLaunchNative.c. */
#include "scan-phases.h"

struct Device *TimerBase;
ULONG scanPhaseTicks[SCAN_PHASES];
ULONG scanPhaseCalls[SCAN_PHASES];
static struct MsgPort *scanPhasePort;
static struct timerequest *scanPhaseTimer;
static ULONG scanPhaseFrequency;

static void scanPhaseOpen(void)
{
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
