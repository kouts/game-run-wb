/* Measure sequential IDE reads and writes through the guest filesystem. */
#include <devices/timer.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/timer.h>
#include <stdio.h>

struct Device *TimerBase;

enum { BLOCK_SIZE = 32768, BLOCKS = 512 };

static ULONG stamp(void)
{
	struct EClockVal clock;
	ReadEClock(&clock);
	return clock.ev_lo;
}

static BOOL transfer(UBYTE *buffer, BOOL writing)
{
	const char *path = writing ? "BENCH:throughput-write.bin" : "BENCH:throughput.bin";
	ULONG checksum = 0;
	ULONG start = stamp();
	BPTR file = Open(path, writing ? MODE_NEWFILE : MODE_OLDFILE);
	if (!file)
		return FALSE;
	unsigned int block = 0;
	while (block < BLOCKS)
	{
		LONG bytes = writing ? Write(file, buffer, BLOCK_SIZE) : Read(file, buffer, BLOCK_SIZE);
		if (bytes != BLOCK_SIZE)
			break;
		checksum += buffer[block % 256];
		block++;
	}
	BOOL closed = Close(file);
	ULONG ticks = stamp() - start;
	printf("%s %lu %lu %lu\n", writing ? "write" : "read", (ULONG)block * BLOCK_SIZE, ticks, checksum);
	return closed && block == BLOCKS && checksum == 65280;
}

static void cpuLoop(void)
{
	ULONG value = 0;
	ULONG start = stamp();
	for (ULONG i = 0; i < 1048576; i++)
		value = (value << 5) ^ (value >> 27) ^ i;
	ULONG elapsed = stamp() - start;
	printf("cpu %lu %lu\n", elapsed, value);
}

static BOOL measure(void)
{
	UBYTE *buffer = (UBYTE *)AllocMem(BLOCK_SIZE, MEMF_PUBLIC);
	if (!buffer)
		return FALSE;
	struct EClockVal clock;
	printf("frequency %lu\n", ReadEClock(&clock));
	cpuLoop();
	BOOL success = transfer(buffer, FALSE);
	for (unsigned int i = 0; i < BLOCK_SIZE; i++)
		buffer[i] = i % 256;
	if (success)
		success = transfer(buffer, TRUE);
	FreeMem(buffer, BLOCK_SIZE);
	return success;
}

int main(void)
{
	struct MsgPort *port = CreateMsgPort();
	if (!port)
		return 10;
	struct timerequest *timer = (struct timerequest *)CreateIORequest(port, sizeof(*timer));
	BOOL success = FALSE;
	if (timer)
	{
		if (!OpenDevice(TIMERNAME, UNIT_ECLOCK, (struct IORequest *)timer, 0))
		{
			TimerBase = timer->tr_node.io_Device;
			success = measure();
			CloseDevice((struct IORequest *)timer);
		}
		DeleteIORequest((struct IORequest *)timer);
	}
	DeleteMsgPort(port);
	return success ? 0 : 10;
}
