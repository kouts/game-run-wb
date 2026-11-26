/*
  strfuncs.c
  String functions source for iGame

  Copyright (c) 2018, Emmanuel Vasilakis

  This file is part of iGame.

  iGame is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 3 of the License, or
  (at your option) any later version.

  iGame is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with iGame. If not, see <http://www.gnu.org/licenses/>.
*/

#include <string.h>

#define GameLaunch_NUMBERS
#define GameLaunch_ARRAY
#include "GameLaunch_strings.h"

#include "strfuncs.h"

// extern struct LocaleBase *LocaleBase;
#ifndef __amigaos4__
	extern struct Library		*LocaleBase;
#else
	extern struct LocaleIFace	*ILocale;
#endif
extern struct Catalog *Catalog;

STRPTR GetMBString(ULONG refId)
{
	CONST_STRPTR fallback = GameLaunch_Array[refId];

	#ifndef __amigaos4__
	return LocaleBase ? GetCatalogStr(Catalog, refId, fallback) : (STRPTR)fallback;
	#else
	return GetCatalogStr(Catalog, refId, fallback);
	#endif
}

BOOL isStringEmpty(const char *string)
{
	if (string == NULL)
		return TRUE;

	return string[0] == '\0';
}

BOOL isNumeric(const char *string)
{
	while(*string)
	{
		if(*string < '0' || *string > '9')
			return FALSE;
		++string;
	}
	return TRUE;
}

// strlcpy implementation
int strlcpy(char *dst, const char *src, int dstsize)
{
	const char *s = src;
	int n = dstsize;

	// Copy as many bytes as will fit
	if (n != 0) {
		while (--n != 0) {
			if ((*dst++ = *src++) == '\0') {
				break;
			}
		}
	}

	// Not enough room in dst; add NUL
	if (n == 0) {
		if (dstsize != 0) {
			*dst = '\0'; // NULL-terminate
		}
		while (*src++){}  // Traverse remaining source characters
	}

	return src - s - 1; // Return strlen(src)
}

// strlcat implementation
int strlcat(char *dst, const char *src, int dstsize)
{
	const char *s = src;
	char *d = dst;
	int n = dstsize;
	int dlen;

	// Find the end of dst and adjust bytes left but don't go past end
	while (n-- != 0 && *d != '\0') {
		d++;
	}

	dlen = d - dst;
	n = dstsize - dlen;

	if (n == 0) {
		return dlen + strlen(src);
	}

	while (*src != '\0') {
		if (n != 1) {
			*d++ = *src;
			n--;
		}
		src++;
	}

	*d = '\0'; // Null-terminate

	return dlen + (src - s); // Total length of string tried to create
}
