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

#include <stdlib.h>
#include <string.h>

#include "GameLaunchExtern.h"
#include "slavesList.h"

static slavesList *head;
static slavesList **appendLink = &head;

slavesList *getSlavesListHead(void)
{
	return head;
}

void slavesListAddTail(slavesList *record)
{
	if (!record)
		return;

	record->next = NULL;
	*appendLink = record;
	appendLink = &record->next;
}

void emptySlavesList(void)
{
	slavesList *record = head;
	head = NULL;
	appendLink = &head;
	while (record)
	{
		slavesList *next = record->next;
		free(record);
		record = next;
	}
}

slavesList *slavesListSearchByPath(char *path, unsigned int limit)
{
	for (slavesList *record = head; record; record = record->next)
	{
		if (strncmp(record->path, path, limit) == 0)
			return record;
	}
	return NULL;
}

void slavesListCountInstancesByTitle(slavesList *candidate)
{
	if (!head)
		return;

	int matches = 0;
	for (const slavesList *record = head; record; record = record->next)
	{
		if (record->title[0] != candidate->title[0])
			continue;
		if (strncmp(record->title, candidate->title, MAX_SLAVE_TITLE_SIZE) == 0 &&
		    strncmp(record->path, candidate->path, MAX_PATH_SIZE) != 0)
			matches++;
	}
	candidate->instance = matches;
}
