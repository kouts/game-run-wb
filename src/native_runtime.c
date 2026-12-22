#include <proto/exec.h>
#include "ascii_text.h"
#include "native_runtime.h"

size_t nativeLength(const char *text)
{
	const char *end = text;
	while (*end)
		end++;
	return end - text;
}

int nativeCompare(const char *a, const char *b)
{
	return textOrder(a, b);
}

int nativeComparePrefix(const char *a, const char *b, size_t limit)
{
	while (limit--)
	{
		unsigned char x = *a++, y = *b++;
		if (x != y || !x)
			return (int)x - y;
	}
	return 0;
}

char *nativeCopyString(char *dest, const char *src)
{
	char *next = dest;
	while ((*next++ = *src++))
		;
	return dest;
}

char *nativeFindByte(const char *text, int byte)
{
	while ((unsigned char)*text != (unsigned char)byte)
		if (!*text++)
			return NULL;
	return (char *)text;
}

char *nativeLastByte(const char *text, int byte)
{
	const char *found = NULL;
	do {
		if ((unsigned char)*text == (unsigned char)byte)
			found = text;
	} while (*text++);
	return (char *)found;
}

size_t nativeSpan(const char *text, const char *stop)
{
	const char *end = text;
	while (*end && !nativeFindByte(stop, (unsigned char)*end))
		end++;
	return end - text;
}

char *nativeFindAny(const char *text, const char *stop)
{
	const char *end = text + nativeSpan(text, stop);
	return *end ? (char *)end : NULL;
}

void *nativeCopyMemory(void *to, const void *from, size_t size)
{
	CopyMem((void *)from, to, size);
	return to;
}
