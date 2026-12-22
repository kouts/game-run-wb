/* The C allocation functions on one Exec memory pool, released at exit. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <exec/memory.h>
#include <proto/exec.h>
#if defined(__m68k__) && !defined(__mc68020__)
#include <proto/utility.h>
#endif

#include "library_games.h"
#include "native_startup.h"
#include "native_runtime.h"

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

/* Exec pool blocks and the payload after the ULONG header are even.
 * Clear ten longs at a time, then the
 * last 0..39 bytes. Leave the allocator's padding untouched. */
static __attribute__((noinline, noclone)) void *clearBlock(void *memory, size_t size)
{
	if (!memory)
		return NULL;
#if defined(__GNUC__) && defined(__m68k__)
	UBYTE *next = memory;
	__asm volatile(
		"moveq #40,d1\n\t"
		"moveq #0,d2\n\t"
		"moveq #0,d3\n\t"
		"moveq #0,d4\n\t"
		"moveq #0,d5\n\t"
		"moveq #0,d6\n\t"
		"moveq #0,d7\n\t"
		"move.l d2,a1\n\t"
		"move.l d2,a2\n\t"
		"move.l d2,a3\n\t"
		"move.l d2,a6\n\t"
		"bra.s 2f\n"
		"1: movem.l d2-d7/a1-a3/a6,(%0)\n\t"
		"lea 40(%0),%0\n"
		"2: sub.l d1,%1\n\t"
		"bcc.s 1b\n\t"
		"add.l d1,%1\n\t"
		"bra.s 4f\n"
		"3: move.b d2,(%0)+\n"
		"4: dbra %1,3b"
		: "+a"(next), "+d"(size)
		:
		: "d1", "d2", "d3", "d4", "d5", "d6", "d7", "a1", "a2", "a3", "a6", "memory", "cc");
#else
	memset(memory, 0, size);
#endif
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
	/* Avoid the compiler's long multiplication overflow sequence on the
	 * 68000. Its startup already opens utility.library for GCC's math. */
#if defined(__m68k__) && !defined(__mc68020__)
	if (size && count > UDivMod32(SIZE_MAX, size))
		return NULL;
	size_t bytes = UMult32(count, size);
#else
	if (size && count > SIZE_MAX / size)
		return NULL;
	size_t bytes = count * size;
#endif
	return clearBlock(allocate(bytes), bytes);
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

/* With -nostartfiles libnix never initializes its allocator. Route SDK ABI
 * calls (including fopen in guest observers) through the same Exec pool. */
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
