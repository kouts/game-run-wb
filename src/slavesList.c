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

#include <string.h>
#include <stdlib.h>

#include <exec/types.h>

#include "GameLaunchExtern.h"
#include "slavesList.h"

static slavesList *slavesListHead = NULL;
static slavesList *slavesListTail = NULL;

static int isListEmpty(const void *head)
{
	return head == NULL;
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

void emptySlavesList(void)
{
	while(slavesListRemoveHead())
	{}
}
