#include <string.h>

#include <exec/types.h>
#include "strfuncs.h"

/* The Amiga string module also depends on locale.library and generated catalogs. */
BOOL isStringEmpty(const char *text)
{
	return !text || !text[0];
}

int strlcpy(char *dst, const char *src, int size)
{
	size_t length = strlen(src);
	if (size > 0)
	{
		size_t count = length < (size_t)size ? length : (size_t)size - 1;
		memcpy(dst, src, count);
		dst[count] = '\0';
	}
	return (int)length;
}
