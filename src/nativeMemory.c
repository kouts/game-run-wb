/* The C allocation functions on one Exec memory pool, released at exit. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <exec/memory.h>
#include <proto/exec.h>

#include "libraryGames.h"
#include "nativeStartup.h"
#include "nativeRuntime.h"

#undef malloc
#undef calloc
#undef realloc
#undef free

/* Game records and list rows come from the pool's puddles. Larger blocks get their own. */
enum { PUDDLE_SIZE = 16384, PUDDLE_THRESHOLD = 4096 };

static APTR pool;

static void *allocateBlock(ULONG size)
{
	if (!pool && !(pool = CreatePool(MEMF_ANY, PUDDLE_SIZE, PUDDLE_THRESHOLD)))
		return NULL;
	return AllocPooled(pool, size);
}

/* Keep a single variable-length clear so the 68000 uses the optimized libc routine. */
static __attribute__((noinline, noclone)) void *clearBlock(void *memory, size_t size)
{
	if (memory)
		memset(memory, 0, size);
	return memory;
}

struct GameRecord *newGameRecord(void)
{
	return clearBlock(allocateBlock(sizeof(struct GameRecord)), sizeof(struct GameRecord));
}

void freeGameRecord(struct GameRecord *game)
{
	nativeFree(game->metadata);
	FreePooled(pool, game, sizeof(*game));
}

/* Allocate from the pool directly, including when a cleared block is requested. */
static void *allocate(size_t size)
{
	if (size > UINT32_MAX - sizeof(ULONG))
		return NULL;
	ULONG *block = allocateBlock(size + sizeof(ULONG));
	if (!block)
		return NULL;
	*block = size + sizeof(ULONG);
	return block + 1;
}

void *nativeMalloc(size_t size)
{
	return allocate(size);
}

void nativeFree(void *memory)
{
	if (memory)
	{
		ULONG *block = (ULONG *)memory - 1;
		FreePooled(pool, block, *block);
	}
}

void *nativeCalloc(size_t count, size_t size)
{
	if (size && count > SIZE_MAX / size)
		return NULL;
	return clearBlock(allocate(count * size), count * size);
}

void *nativeRealloc(void *memory, size_t size)
{
	if (!memory)
		return nativeMalloc(size);
	size_t current = ((ULONG *)memory)[-1] - sizeof(ULONG);
	if (size <= current)
		return memory;
	void *moved = allocate(size);
	if (moved)
	{
		memcpy(moved, memory, current);
		nativeFree(memory);
	}
	return moved;
}

/* Compiler-generated calls and any linked C library code use the SDK ABI. */
void *malloc(size_t size) { return nativeMalloc(size); }
void *calloc(size_t count, size_t size) { return nativeCalloc(count, size); }
void *realloc(void *ptr, size_t size) { return nativeRealloc(ptr, size); }
void free(void *ptr) { nativeFree(ptr); }

void releaseMemoryPool(void)
{
	if (pool)
		DeletePool(pool);
	pool = NULL;
}
