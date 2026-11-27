/*
  GameLaunch CSV codec derived from the iGame game list code

  Copyright (c) 2018-2022, Emmanuel Vasilakis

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

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "GameLaunchExtern.h"
#include "libraryCodec.h"
#include "slavesList.h"
#include "strfuncs.h"

/* Five text fields, eight 32-bit integers, delimiters, quotes and line ending. */
enum { CSV_LINE_SIZE = 700 };

/* The writer encloses text fields in quotes and separates fields with semicolons. */
static char *csv_field(char **next)
{
	char *field = *next;
	if (!field)
		return NULL;

	char *end = field;
	if (*field == '"')
	{
		field++;
		end = field;
		while (*end && !(*end == '"' && (end[1] == ';' || end[1] == '\0')))
			end++;
		*next = (*end && end[1] == ';') ? end + 2 : NULL;
	}
	else
	{
		end = field + strcspn(field, ";");
		*next = *end ? end + 1 : NULL;
	}
	*end = '\0';
	return field;
}

int readLibraryRecords(FILE *file, BOOL *skippedRows)
{
	char *line = malloc(CSV_LINE_SIZE);
	if (!line)
		return ENOMEM;

	int error = 0;
	while (fgets(line, CSV_LINE_SIZE, file))
	{
		size_t length = strlen(line);
		if (length == CSV_LINE_SIZE - 1 && line[length - 1] != '\n')
		{
			int ch;
			do {
				ch = fgetc(file);
			} while (ch != '\n' && ch != EOF);
			if (skippedRows)
				*skippedRows = TRUE;
			continue;
		}
		while (length && (line[length - 1] == '\n' || line[length - 1] == '\r'))
			line[--length] = '\0';
		if (!length)
			continue;

		char *next = line;
		char *fields[13];
		for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++)
			fields[i] = csv_field(&next);
		if (!fields[8])
		{
			if (skippedRows)
				*skippedRows = TRUE;
			continue;
		}

		slavesList *node = calloc(1, sizeof(*node));
		if (!node)
		{
			error = ENOMEM;
			break;
		}
		node->instance = atoi(fields[0]);
		strlcpy(node->title, fields[1], sizeof(node->title));
		strlcpy(node->genre, fields[2][0] ? fields[2] : "Unknown", sizeof(node->genre));
		strlcpy(node->path, fields[3], sizeof(node->path));
		node->favourite = atoi(fields[4]);
		node->times_played = atoi(fields[5]);
		node->last_played = atoi(fields[6]);
		node->hidden = atoi(fields[7]);
		node->deleted = atoi(fields[8]);
		if (fields[9])
			strlcpy(node->user_title, fields[9], sizeof(node->user_title));
		if (fields[10])
			node->year = atoi(fields[10]);
		if (fields[11])
			node->players = atoi(fields[11]);
		if (fields[12])
			strlcpy(node->chipset, fields[12], sizeof(node->chipset));
		slavesListAddTail(node);
	}

	free(line);
	return error ? error : (ferror(file) ? EIO : 0);
}

/* Write a decimal integer into buf without format-string parsing overhead */
static char *csv_append_int(char *p, int val)
{
	char tmp[12];
	int len = 0;
	unsigned int magnitude = val;
	if (val < 0) { *p++ = '-'; magnitude = 0U - magnitude; }
	do {
		tmp[len++] = '0' + (magnitude % 10);
		magnitude /= 10;
	} while (magnitude);
	while (len > 0) *p++ = tmp[--len];
	return p;
}

/* Copy a string into buf without format-string parsing overhead */
static char *csv_append_str(char *p, const char *s)
{
	while (*s) *p++ = *s++;
	return p;
}

BOOL writeLibraryRecords(FILE *file)
{
	char line[CSV_LINE_SIZE];
	slavesList *currPtr = getSlavesListHead();
	while (currPtr != NULL)
	{
		char *p = line;
		p = csv_append_int(p, currPtr->instance);                           *p++ = ';';
		*p++ = '"'; p = csv_append_str(p, currPtr->title);      *p++ = '"'; *p++ = ';';
		*p++ = '"'; p = csv_append_str(p, currPtr->genre);      *p++ = '"'; *p++ = ';';
		*p++ = '"'; p = csv_append_str(p, currPtr->path);       *p++ = '"'; *p++ = ';';
		p = csv_append_int(p, currPtr->favourite);                          *p++ = ';';
		p = csv_append_int(p, currPtr->times_played);                       *p++ = ';';
		p = csv_append_int(p, currPtr->last_played);                        *p++ = ';';
		p = csv_append_int(p, currPtr->hidden);                             *p++ = ';';
		p = csv_append_int(p, currPtr->deleted);                            *p++ = ';';
		*p++ = '"'; p = csv_append_str(p, currPtr->user_title); *p++ = '"'; *p++ = ';';
		p = csv_append_int(p, currPtr->year);                               *p++ = ';';
		p = csv_append_int(p, currPtr->players);                            *p++ = ';';
		*p++ = '"'; p = csv_append_str(p, currPtr->chipset);    *p++ = '"'; *p++ = ';';
		*p++ = '\n';
		size_t length = p - line;
		if (fwrite(line, 1, length, file) != length)
			return FALSE;
		currPtr = currPtr->next;
	}

	return TRUE;
}
