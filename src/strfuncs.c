/* GameLaunch bounded string operations and decimal input checking. See HISTORICAL-NOTICES for the original notice. */

#include <string.h>

#include "strfuncs.h"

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

int strlcpy(char *dst, const char *src, int capacity)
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

int strlcat(char *dst, const char *src, int capacity)
{
	char *end = dst;
	for (int remaining = capacity; remaining > 0; --remaining, ++end)
	{
		if (*end == '\0')
			return (int)(end - dst) + strlcpy(end, src, remaining);
	}

	return capacity + (int)strlen(src);
}
