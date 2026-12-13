#ifndef NATIVE_TEXT_LINE_H
#define NATIVE_TEXT_LINE_H

enum NativeTextStyle { NATIVE_TEXT_LEFT, NATIVE_TEXT_CENTER };

/* Inherit the normal font for ReAction labels. */
#define NATIVE_TEXT_LINE_TAGS(text, style) \
	FixedTag(GA_ReadOnly), FixedTag(GA_Underscore), ValueTag(GA_Text, text), \
	FixedTag(BUTTON_BevelStyle), FixedTag(BUTTON_Transparent), \
	ValueTag(BUTTON_Justification, (style) == NATIVE_TEXT_CENTER ? BCJ_CENTER : BCJ_LEFT)

enum { NATIVE_TITLE_OVERSTRIKE = 1 };

/* Leave room for the second pass before passing a width to graphics.library. */
static inline int nativeTextFitWidth(int width, int inset, int overstrike)
{
	int available = width - inset - overstrike;
	return available > 0 ? available : 0;
}

#endif
