/*
  slavesList.c
  slaves list functions source for iGame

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

#include <exec/types.h>

#include "iGameExtern.h"
#include "slavesList.h"
#include "strfuncs.h"

slavesList *slavesListHead = NULL;
slavesList *slavesListTail = NULL;
slavesList *slavesListBuffer = NULL;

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

int slavesListReadCSV(FILE *file, BOOL *skippedRows)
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

BOOL slavesListWriteCSV(FILE *file)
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

static int isListEmpty(const void *head)
{
	return head == NULL;
}

void slavesListAddHead(slavesList *node)
{
	if (node != NULL)
	{
		node->next = NULL;

		if (isListEmpty(slavesListHead))
		{
			slavesListHead = node;
		}
		else
		{
			node->next = slavesListHead;
			slavesListHead = node;
		}
	}
}

void slavesListAddTail(slavesList *node)
{
	if (node != NULL)
	{
		node->next = NULL;

		if (isListEmpty(slavesListHead))
		{
			slavesListHead = node;
			slavesListTail = node;
		}
		else
		{
			slavesListTail->next = node;
			slavesListTail = node;
		}
	}
}

static BOOL slavesListRemoveHead(void) {

	if (isListEmpty(slavesListHead)) {
		return FALSE;
	}

	slavesList *nextPtr = slavesListHead->next;
	free(slavesListHead);
	slavesListHead = nextPtr;
	return TRUE;
}

void slavesListPrint(void)
{
	int cnt = 0;
	slavesList *currPtr = slavesListHead;
	while (currPtr != NULL)
	{
		printf("----> %d\t%s\t%s\n", currPtr->instance, currPtr->title, currPtr->genre);
		printf("----> %s\t%d\t%d\n", currPtr->path, currPtr->favourite, currPtr->times_played);
		printf("----> %d\t%d\t%s\n\n", currPtr->last_played, currPtr->hidden, currPtr->user_title);
		currPtr = currPtr->next;
		cnt++;
	}
	printf("END OF LIST: %d items\n", cnt);
}

/*
*	Search the slavesList by item path.
*	If found returns the node pointer, otherwise returns NULL
*
*	TODO: When we have the list sorted make this binary search, if possible
*/
slavesList *slavesListSearchByPath(char *path, unsigned int pathSize)
{
	if (isListEmpty(slavesListHead))
	{
		return NULL;
	}

	slavesList *currPtr = slavesListHead;
	while (currPtr != NULL && strncmp(currPtr->path, path, pathSize))
	{
		currPtr = currPtr->next;
	}

	return currPtr;
}

slavesList *slavesListSearchByTitle(char *title, unsigned int titleSize)
{
	if (isListEmpty(slavesListHead))
	{
		return NULL;
	}

	slavesList *currPtr = slavesListHead;
	while (
		currPtr != NULL &&
		strncmp(currPtr->user_title, title, titleSize) &&
		strncmp(currPtr->title, title, titleSize)
	) {
		currPtr = currPtr->next;
	}

	return currPtr;
}

void slavesListCountInstancesByTitle(slavesList *node)
{
	if (isListEmpty(slavesListHead))
	{
		return;
	}

	slavesList *currPtr = slavesListHead;
	node->instance = 0;
	while (currPtr != NULL)
	{
		if(
			currPtr->title[0] == node->title[0] &&
			!strncmp(currPtr->title, node->title, sizeof(currPtr->title)) &&
			strncmp(currPtr->path, node->path, sizeof(currPtr->path))
		) {
			node->instance++;
		}
		currPtr = currPtr->next;
	}
}

slavesList *getSlavesListHead(void)
{
	return slavesListHead;
}

void setSlavesListBuffer(slavesList *node)
{
	slavesListBuffer = node;
}

slavesList *getSlavesListBuffer(void)
{
	return slavesListBuffer;
}

void emptySlavesList(void)
{
	while(slavesListRemoveHead())
	{}
}

int slavesListNodeCount(int cnt)
{
	static int nodeCount = 0;

	if (cnt == -1)
	{
		return nodeCount;
	}

	nodeCount = cnt;
	return nodeCount;
}
