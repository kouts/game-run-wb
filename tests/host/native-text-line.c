#include <assert.h>
#include <stdarg.h>
#include <stdio.h>

#include <exec/types.h>

/* Stand-ins for the native tag IDs. Only the constructor's arguments are tested. */
enum { TAG_DONE, GA_ReadOnly, GA_Underscore, GA_Text, BUTTON_BevelStyle,
	BUTTON_Transparent, BUTTON_Justification, BUTTON_SoftStyle };
enum { BVS_NONE, BCJ_LEFT, BCJ_CENTER };

#include "nativeTextLine.h"

static void checkRegularText(const char *text, int alignment, ...)
{
	va_list tags;
	va_start(tags, alignment);
	assert(va_arg(tags, int) == GA_ReadOnly && va_arg(tags, int) == TRUE);
	assert(va_arg(tags, int) == GA_Underscore && va_arg(tags, int) == 0);
	assert(va_arg(tags, int) == GA_Text && va_arg(tags, const char *) == text);
	assert(va_arg(tags, int) == BUTTON_BevelStyle && va_arg(tags, int) == BVS_NONE);
	assert(va_arg(tags, int) == BUTTON_Transparent && va_arg(tags, int) == TRUE);
	assert(va_arg(tags, int) == BUTTON_Justification && va_arg(tags, int) == alignment);
	assert(va_arg(tags, int) == TAG_DONE);
	va_end(tags);
}

int main(void)
{
	const char *label = "Find Titles:";
	const char *prompt = "Select a game to see its details.";
	checkRegularText(label, BCJ_LEFT, NATIVE_TEXT_LINE_TAGS(label, NATIVE_TEXT_LEFT));
	checkRegularText(prompt, BCJ_CENTER, NATIVE_TEXT_LINE_TAGS(prompt, NATIVE_TEXT_CENTER));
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
