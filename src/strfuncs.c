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
