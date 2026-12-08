/* Library entry points called through a caller-supplied base. */
#ifndef LIBRARY_VECTORS_H
#define LIBRARY_VECTORS_H

#include <exec/libraries.h>
#include <intuition/classes.h>

#if defined(__GNUC__) && defined(__m68k__)
/* Each ReAction class library used here exports its primary GetClass at vector -30. */
static inline Class *libraryClass(struct Library *base)
{
	register Class *result __asm("d0");
	register struct Library *a6 __asm("a6") = base;
	__asm volatile("jsr -30(a6)" : "=r"(result) : "r"(a6) : "d1", "a0", "a1", "cc", "memory");
	return result;
}

#else
/* Host checks and the clangd database use these prototypes only. */
Class *libraryClass(struct Library *base);
#endif

#endif
