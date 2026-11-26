#ifndef GAMELAUNCH_BENCHMARK_MEMORY_INPUT_H
#define GAMELAUNCH_BENCHMARK_MEMORY_INPUT_H

#include <exec/memory.h>
#include <proto/exec.h>

struct BenchMemory
{
	ULONG chip, fast, largestChip, largestFast, samples;
};

static void sampleBenchMemory(struct BenchMemory *lowest, ULONG *chipNow, ULONG *fastNow)
{
	const ULONG chip = AvailMem(MEMF_CHIP);
	const ULONG fast = AvailMem(MEMF_FAST);
	const ULONG largestChip = AvailMem(MEMF_CHIP | MEMF_LARGEST);
	const ULONG largestFast = AvailMem(MEMF_FAST | MEMF_LARGEST);
	if (chipNow)
		*chipNow = chip;
	if (fastNow)
		*fastNow = fast;
	if (!lowest->samples || chip < lowest->chip)
		lowest->chip = chip;
	if (!lowest->samples || fast < lowest->fast)
		lowest->fast = fast;
	if (!lowest->samples || largestChip < lowest->largestChip)
		lowest->largestChip = largestChip;
	if (!lowest->samples || largestFast < lowest->largestFast)
		lowest->largestFast = largestFast;
	lowest->samples++;
}

#endif
