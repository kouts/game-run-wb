/* Check the compact constructor arguments independently of the NDK. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <exec/types.h>

typedef unsigned char UBYTE;
typedef ULONG Object;
struct Library;
#include "nativeTags.h"

static struct Library *LayoutBase;
static Object child;
static unsigned calls;

Object *nativeWidget(struct Library *base, const UBYTE *fields, ...)
{
	const UBYTE expected[] = { Value_GA_ID, Fixed_GA_RelVerify, Value_Runtime, Value_GA_Text, NativeTagEnd };
	assert(base == LayoutBase);
	assert(!memcmp(fields, expected, sizeof(expected)));
	va_list args;
	va_start(args, fields);
	assert(va_arg(args, ULONG) == 42);
	assert(va_arg(args, ULONG) == 7);
	assert(va_arg(args, ULONG) == ~0UL);
	assert(va_arg(args, ULONG) == 123);
	va_end(args);
	calls++;
	return &child;
}

Object *ownedLayout(const UBYTE *fields, ...)
{
	const UBYTE expected[] = {
		Fixed_Vertical, Fixed_OuterSpace, Fixed_InnerSpace, Value_Child, Fixed_NoDispose,
		Fixed_NaturalHeight, Value_MinWidth, NativeTagEnd
	};
	assert(!memcmp(fields, expected, sizeof(expected)));
	va_list args;
	va_start(args, fields);
	assert(va_arg(args, ULONG) == (ULONG)&child);
	assert(va_arg(args, ULONG) == 240);
	va_end(args);
	return &child;
}

int main(void)
{
	unsigned id = 41;
	Object *result = OwnedLayout(OuterLayoutFields,
		LayoutOwnedChild(NativeWidget(LayoutBase, ValueTag(GA_ID, ++id), FixedTag(GA_RelVerify),
			RuntimeTag(7, -1), ValueTag(GA_Text, 123))),
		FixedTag(NaturalHeight), LayoutMinWidth(240));
	assert(result == &child && calls == 1 && id == 42);
	puts("PASS: nested ReAction constructors preserve tag order and evaluate arguments once");
	return 0;
}
