#ifndef NATIVE_STARTUP_H
#define NATIVE_STARTUP_H

#include <exec/types.h>

/* Return all remaining pool storage after the program exits. */
void releaseMemoryPool(void);

/* Run the program on a stack of at least the given size. Return -1 when no stack is available. */
int runWithStack(ULONG size, int (*program)(void));

#endif
