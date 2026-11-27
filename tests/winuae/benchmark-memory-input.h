#ifndef GAMELAUNCH_BENCHMARK_MEMORY_INPUT_H
#define GAMELAUNCH_BENCHMARK_MEMORY_INPUT_H

#include <exec/memory.h>
#include <proto/exec.h>

struct BenchMemory
{
	ULONG chip, fast, largestChip, largestFast, samples;
};

/* Call with task scheduling excluded so totals and largest blocks describe one checkpoint. */
static struct BenchMemory readBenchMemory(void)
{
	struct BenchMemory sample;
	sample.chip = AvailMem(MEMF_CHIP);
	sample.fast = AvailMem(MEMF_FAST);
	sample.largestChip = AvailMem(MEMF_CHIP | MEMF_LARGEST);
	sample.largestFast = AvailMem(MEMF_FAST | MEMF_LARGEST);
	sample.samples = 1;
	return sample;
}

static void retainBenchMemory(struct BenchMemory *lowest, const struct BenchMemory *sample)
{
	if (!lowest->samples || sample->chip < lowest->chip)
		lowest->chip = sample->chip;
	if (!lowest->samples || sample->fast < lowest->fast)
		lowest->fast = sample->fast;
	if (!lowest->samples || sample->largestChip < lowest->largestChip)
		lowest->largestChip = sample->largestChip;
	if (!lowest->samples || sample->largestFast < lowest->largestFast)
		lowest->largestFast = sample->largestFast;
	lowest->samples++;
}

static void sampleBenchMemory(struct BenchMemory *lowest, ULONG *chipNow, ULONG *fastNow)
{
	Forbid();
	struct BenchMemory sample = readBenchMemory();
	Permit();
	if (chipNow)
		*chipNow = sample.chip;
	if (fastNow)
		*fastNow = sample.fast;
	retainBenchMemory(lowest, &sample);
}

#endif
