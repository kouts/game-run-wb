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

static char *csvNumber(char *out, int value)
{
	unsigned int magnitude = (unsigned int)value;
	if (value < 0)
	{
		*out++ = '-';
		magnitude = 0u - magnitude;
	}

	if (magnitude < 10u)
	{
		*out++ = '0' + magnitude;
		*out++ = ';';
		return out;
	}

	char *first = out;
	do {
		unsigned int quotient = magnitude / 10u;
		*out++ = '0' + (magnitude - quotient * 10u);
		magnitude = quotient;
	} while (magnitude >= 10u);
	*out++ = '0' + magnitude;

	for (char *left = first, *right = out - 1; left < right; left++, right--)
	{
		char digit = *left;
		*left = *right;
		*right = digit;
	}

	*out++ = ';';
	return out;
}

static char *csvText(char *out, const char *text)
{
	*out++ = '"';
	while (*text)
		*out++ = *text++;
	*out++ = '"';
	*out++ = ';';
	return out;
}

BOOL writeLibraryRecords(FILE *file)
{
	char line[CSV_LINE_SIZE];
	for (const slavesList *record = getSlavesListHead(); record; record = slavesListNext(record))
	{
		char *p = line;
		p = csvNumber(p, record->instance);
		p = csvText(p, record->title);
		p = csvText(p, record->genre);
		p = csvText(p, record->path);
		p = csvNumber(p, record->favourite);
		p = csvNumber(p, record->times_played);
		p = csvNumber(p, record->last_played);
		p = csvNumber(p, record->hidden);
		p = csvNumber(p, record->deleted);
		p = csvText(p, record->user_title);
		p = csvNumber(p, record->year);
		p = csvNumber(p, record->players);
		p = csvText(p, record->chipset);
		*p++ = '\n';
		size_t length = p - line;
		if (fwrite(line, 1, length, file) != length)
			return FALSE;
	}
	return TRUE;
}
