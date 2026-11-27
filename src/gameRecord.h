/*
  Shared declarations derived from iGame

  Copyright (c) 2019, Emmanuel Vasilakis and contributors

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

#ifndef GAMELAUNCH_GAME_RECORD_H
#define GAMELAUNCH_GAME_RECORD_H

#define MAX_SLAVE_TITLE_SIZE 128
#define MAX_GENRE_NAME_SIZE 32
#define MAX_PATH_SIZE 256
#define MAX_CHIPSET_SIZE 16

typedef struct slavesList
{
	char title[MAX_SLAVE_TITLE_SIZE];
	char user_title[MAX_SLAVE_TITLE_SIZE];
	char path[MAX_PATH_SIZE];
	char genre[MAX_GENRE_NAME_SIZE];
	char chipset[MAX_CHIPSET_SIZE];

	int instance;
	int times_played;

	int favourite;// TODO: IDEA - This could be a tag

	int last_played; //indicates whether this one was the last game played

	int hidden; // game is hidden from normal operation
				// TODO: This could be a tag

	int deleted; // indicates this entry should be deleted when the list is saved

	int year; // Year of release
	int players; // Maximum number of players

	struct slavesList *next;
} slavesList;

#endif
