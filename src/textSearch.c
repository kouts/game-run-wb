/*
  textSearch.c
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

/* Portable text helpers for search and directory titles. */

#include <ctype.h>
#include <stddef.h>
#include <string.h>
#include <exec/types.h>

#include "strfuncs.h"

/*
 * strcasestr() implementation for AmigaOS
 *
 * This function finds the first occurrence of the substring needle in the
 * string haystack, ignoring the case of both arguments. The terminating
 * null bytes ('\0') are not compared.
 *
 * Cribbed from https://stackoverflow.com/a/45109082/5697 and renamed from
 * stristr() to strcasestr() to match GCC function of same name
 */
char *strcasestr(const char *haystack, const char *needle)
{
	int c = tolower((unsigned char)*needle);
	if (c == '\0')
		return (char *)haystack;

	for (; *haystack; haystack++) {
		if (tolower((unsigned char)*haystack) == c) {
			for (int i = 0;;) {
				if (needle[++i] == '\0')
					return (char *)haystack;
				if (tolower((unsigned char)haystack[i]) != tolower((unsigned char)needle[i]))
					break;
			}
		}
	}

	return NULL;
}

/* Format directory titles such as "A10TankKiller2Disk". */
void add_spaces_to_string(const char *input, char *result, int resultSize)
{
	if (resultSize <= 0)
		return;
	if (!*input || resultSize == 1)
	{
		*result = '\0';
		return;
	}

	/* Whitespace after the first character preserves the entire original title. */
	const unsigned char *name = (const unsigned char *)input;
	char *end = result + resultSize - 1;
	for (const unsigned char *byte = name + 1; *byte; byte++)
		if (isspace(*byte))
		{
			strncpy(result, input, resultSize - 1);
			*end = '\0';
			return;
		}

	enum CharacterGroup { OTHER, DIGIT, CAPITAL } previous = OTHER;
	*result++ = *input;
	for (size_t i = 1; name[i] && result < end; i++)
	{
		unsigned char byte = name[i];
		enum CharacterGroup group = isdigit(byte) ? DIGIT : isupper(byte) ? CAPITAL : OTHER;
		if (i > 1 && group != OTHER && group != previous)
		{
			*result++ = ' ';
			if (result == end)
				break;
		}
		*result++ = input[i];
		previous = group;
	}
	*result = '\0';
}
