#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <exec/types.h>

typedef unsigned char UBYTE;
typedef ULONG Object;
struct Library;
#include "native_tags.h"
#include "native_text_line.h"

enum { BCJ_LEFT, BCJ_CENTER };

static void checkRegularText(const char *text, ULONG alignment, const UBYTE *fields, ...)
{
	const UBYTE expected[] = {
		Fixed_GA_ReadOnly, Fixed_GA_Underscore, Value_GA_Text, Fixed_BUTTON_BevelStyle,
		Fixed_BUTTON_Transparent, Value_BUTTON_Justification, NativeTagEnd
	};
	assert(!memcmp(fields, expected, sizeof(expected)));
	va_list values;
	va_start(values, fields);
	assert(va_arg(values, ULONG) == (ULONG)text);
	assert(va_arg(values, ULONG) == alignment);
	va_end(values);
}

int main(void)
{
	const char *label = "Search:";
	const char *prompt = "Select a game to see its details.";
	checkRegularText(label, BCJ_LEFT, NativeFields(NATIVE_TEXT_LINE_TAGS(label, NATIVE_TEXT_LEFT)));
	checkRegularText(prompt, BCJ_CENTER, NativeFields(NATIVE_TEXT_LINE_TAGS(prompt, NATIVE_TEXT_CENTER)));
	assert(nativeTextFitWidth(64, 0, 0) == 64);
	assert(nativeTextFitWidth(64, 2, 0) == 62);
	assert(nativeTextFitWidth(64, 2, NATIVE_TITLE_OVERSTRIKE) == 61);
	assert(nativeTextFitWidth(4, 2, NATIVE_TITLE_OVERSTRIKE) == 1);
	assert(nativeTextFitWidth(3, 2, NATIVE_TITLE_OVERSTRIKE) == 0);
	assert(nativeTextFitWidth(1, 2, NATIVE_TITLE_OVERSTRIKE) == 0);
	puts("PASS: native text lines inherit the font without applying a soft style");
	puts("PASS: heading measurement reserves space for the bold overstrike");
	return 0;
}
