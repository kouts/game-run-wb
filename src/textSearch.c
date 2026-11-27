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

#include "strfuncs.h"

/*
 * Cribbed from https://stackoverflow.com/a/45109082/5697 and renamed from
 * stristr() to strcasestr() to match GCC function of same name
 */
char *strcasestr(const char *haystack, const char *needle)
{
	const unsigned char *start = (const unsigned char *)haystack;
	const unsigned char *pattern = (const unsigned char *)needle;
	unsigned char first = *pattern++;
	if (first == '\0')
		return (char *)haystack;

	int foldedFirst = tolower(first);
	unsigned char head;
	for (; (head = *start) != '\0'; ++start)
	{
		if (head != first && tolower(head) != foldedFirst)
			continue;

		const unsigned char *candidate = start + 1;
		const unsigned char *query = pattern;
		for (;;)
		{
			unsigned char expected = *query++;
			if (expected == '\0')
				return (char *)start;

			unsigned char byte = *candidate++;
			/* At the end of the haystack, any later start has even fewer bytes. */
			if (byte == '\0')
				return NULL;
			if (byte != expected && tolower(byte) != tolower(expected))
				break;
		}
	}
	return NULL;
}

/* Format directory titles such as "A10TankKiller2Disk". */
void formatDirectoryTitle(const char *input, char *result, int resultSize)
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
