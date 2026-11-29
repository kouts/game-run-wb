/* The launcher requires AmigaOS 3.2.2. Its Exec provides the pool functions
 * VCLib's allocator uses through its pre-V39 compatibility entry points. */
#include <proto/exec.h>
#include <clib/alib_protos.h>

APTR LibCreatePool(ULONG memoryFlags, ULONG puddleSize, ULONG threshold)
{
	return CreatePool(memoryFlags, puddleSize, threshold);
}

void LibDeletePool(APTR pool)
{
	DeletePool(pool);
}

APTR LibAllocPooled(APTR pool, ULONG size)
{
	return AllocPooled(pool, size);
}

void LibFreePooled(APTR pool, APTR memory, ULONG size)
{
	FreePooled(pool, memory, size);
}
