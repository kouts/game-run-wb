#include <stdarg.h>

#include "format_text.h"

#if defined(__GNUC__) && defined(__m68k__)
#include <proto/exec.h>

struct TextOutput
{
	char *next;
	size_t room;
};
_Static_assert(offsetof(struct TextOutput, room) == 4, "RawDoFmt callback layout");

/* RawDoFmt supplies the byte in D0 and leaves A3 as the output context. */
void putFormatByte(void);
__asm__(
	"\t.text\n"
	"\t.even\n"
	"_putFormatByte:\n"
	"\ttst.l\t4(a3)\n"
	"\tbeq.s\t1f\n"
	"\tmove.l\ta0,-(sp)\n"
	"\tmove.l\t(a3),a0\n"
	"\tmove.b\td0,(a0)+\n"
	"\tmove.l\ta0,(a3)\n"
	"\tsubq.l\t#1,4(a3)\n"
	"\tmove.l\t(sp)+,a0\n"
	"1:\trts\n");

void formatText(char *text, size_t capacity, const char *format, ...)
{
	if (!capacity)
		return;
	struct TextOutput out = { text, capacity - 1 };
	va_list args;
	va_start(args, format);
	RawDoFmt((CONST_STRPTR)format, (APTR)args, putFormatByte, &out);
	va_end(args);
	*out.next = '\0';
}

#else
#include <stdio.h>

void formatText(char *text, size_t capacity, const char *format, ...)
{
	if (!capacity)
		return;
	va_list args;
	va_start(args, format);
	vsnprintf(text, capacity, format, args);
	va_end(args);
}
#endif
