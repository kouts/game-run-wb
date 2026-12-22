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

/* Send a message to an object through the dispatcher of one of its classes. */
static inline ULONG callDispatcher(struct IClass *dispatched, Object *object, Msg message)
{
	register ULONG result __asm("d0");
	register struct Hook *a0 __asm("a0") = &dispatched->cl_Dispatcher;
	register Msg a1 __asm("a1") = message;
	register Object *a2 __asm("a2") = object;
	__asm volatile("jsr (%[entry])" : "=r"(result), "+r"(a0), "+r"(a1)
		: "r"(a2), [entry] "a"(a0->h_Entry) : "d1", "cc", "memory");
	return result;
}

#else
/* Host checks and the clangd database use these prototypes only. */
Class *libraryClass(struct Library *base);
ULONG callDispatcher(struct IClass *dispatched, Object *object, Msg message);
#endif

#endif
