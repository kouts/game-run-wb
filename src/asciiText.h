/* C-locale character classes and number parsing without the C library tables. */
#ifndef ASCII_TEXT_H
#define ASCII_TEXT_H

#include <exec/types.h>

static inline BOOL isAsciiSpace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static inline BOOL isAsciiDigit(int c) { return c >= '0' && c <= '9'; }
static inline BOOL isAsciiUpper(int c) { return c >= 'A' && c <= 'Z'; }
static inline BOOL isAsciiLower(int c) { return c >= 'a' && c <= 'z'; }
static inline BOOL isAsciiAlpha(int c) { return isAsciiUpper(c) || isAsciiLower(c); }
static inline BOOL isAsciiAlnum(int c) { return isAsciiAlpha(c) || isAsciiDigit(c); }
static inline BOOL isAsciiHexDigit(int c)
{
	return isAsciiDigit(c) || ((c | 0x20) >= 'a' && (c | 0x20) <= 'f');
}
static inline int asciiLower(int c) { return isAsciiUpper(c) ? c + ('a' - 'A') : c; }
static inline int asciiUpper(int c) { return isAsciiLower(c) ? c - ('a' - 'A') : c; }

/* strcmp for loops that compare many strings: inlined, it avoids a library call each time. */
static inline int textOrder(const char *a, const char *b)
{
	const unsigned char *left = (const unsigned char *)a, *right = (const unsigned char *)b;
	while (*left && *left == *right)
	{
		left++;
		right++;
	}
	return (int)*left - *right;
}

/* strtol(text, end, 10): leading white space, an optional sign and at least one
 * digit. FALSE when no digits were found or the value does not fit a long. */
BOOL parseDecimal(const char *text, const char **end, long *value);
/* Hex digits as the VBCC build's strtoul(text, end, 16) read them: an explicit
 * base takes no 0x prefix, so 0x2A stops at the x. FALSE when the value does
 * not fit an unsigned long. */
BOOL parseHex(const char *text, const char **end, unsigned long *value);
/* atoi with strtol's saturation on overflow. */
int parseInteger(const char *text);

#endif
