/* bounded string operations and number parsing. */

#include <limits.h>
#include <string.h>

#include "ascii_text.h"
#include "text_utilities.h"

BOOL hasOnlyDecimalDigits(const char *string)
{
	unsigned char byte;
	while ((byte = (unsigned char)*string++) != '\0')
	{
		if (byte < '0' || byte > '9')
			return FALSE;
	}
	return TRUE;
}

int copyText(char *dst, const char *src, int capacity)
{
	const char *start = src;
	if (capacity > 0)
	{
		while (--capacity > 0)
		{
			char byte = *src++;
			*dst++ = byte;
			if (byte == '\0')
				return (int)(src - start - 1);
		}
		*dst = '\0';
	}

	return (int)((src - start) + strlen(src));
}

int appendText(char *dst, const char *src, int capacity)
{
	char *end = dst;
	for (int remaining = capacity; remaining > 0; --remaining, ++end)
	{
		if (*end == '\0')
			return (int)(end - dst) + copyText(end, src, remaining);
	}

	return capacity + (int)strlen(src);
}

BOOL parseDecimal(const char *text, const char **end, long *value)
{
	const char *next = text;
	while (isAsciiSpace((unsigned char)*next))
		next++;
	BOOL negative = *next == '-';
	if (*next == '-' || *next == '+')
		next++;
	*value = 0;
	if (!isAsciiDigit((unsigned char)*next))
	{
		*end = text;
		return FALSE;
	}

	/* Constant bounds: the 68000 has no 32-bit divide, so a division per digit is slow. */
	unsigned long limit = (unsigned long)LONG_MAX + negative;
	unsigned int lastDigit = LONG_MAX % 10 + negative;
	unsigned long magnitude = 0;
	BOOL overflow = FALSE;
	for (; isAsciiDigit((unsigned char)*next); next++)
	{
		unsigned int digit = *next - '0';
		if (magnitude > LONG_MAX / 10 || (magnitude == LONG_MAX / 10 && digit > lastDigit))
			overflow = TRUE;
		else
			magnitude = magnitude * 10 + digit;
	}
	*end = next;
	if (overflow)
		magnitude = limit;
	*value = negative ? (long)(0UL - magnitude) : (long)magnitude;
	return !overflow;
}

BOOL parseHex(const char *text, const char **end, unsigned long *value)
{
	const char *next = text;
	unsigned long result = 0;
	BOOL overflow = FALSE;
	for (; isAsciiHexDigit((unsigned char)*next); next++)
	{
		int byte = (unsigned char)*next;
		unsigned int digit = isAsciiDigit(byte) ? byte - '0' : (byte | 0x20) - 'a' + 10;
		if (result > (ULONG_MAX - digit) / 16)
			overflow = TRUE;
		else
			result = result * 16 + digit;
	}
	*end = next;
	*value = overflow ? ULONG_MAX : result;
	return !overflow;
}

int parseInteger(const char *text)
{
	const char *end;
	long value;
	parseDecimal(text, &end, &value);
	return (int)value;
}

BOOL equalTextIgnoringCase(const char *left, const char *right)
{
	for (;; left++, right++)
	{
		unsigned char a = *left, b = *right;
		if (a != b && asciiLower(a) != asciiLower(b))
			return FALSE;
		if (!a)
			return TRUE;
	}
}
