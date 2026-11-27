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

#ifndef GAMELAUNCH_EXTERN_H
#define GAMELAUNCH_EXTERN_H

#define PROGDIR "PROGDIR:"
#define DEFAULT_GAMESLIST_FILE "PROGDIR:gameslist"
#define DEFAULT_REPOS_FILE "PROGDIR:repos.prefs"
#define DEFAULT_GENRES_FILE "PROGDIR:genres"
#define GAME_SCREENSHOT_FILE "GameLaunch.iff"
#define DEFAULT_SCREENSHOT_FILE "PROGDIR:" GAME_SCREENSHOT_FILE
#define GAME_METADATA_FILE "gamelaunch.data"
#define DEFAULT_LEMONAMIGA_URL "https://www.lemonamiga.com/games/details.php?id=%s"
#define DEFAULT_HOL_URL "https://amiga.abime.net/games/view/game/id/%s"
#define DEFAULT_POUET_URL "https://www.pouet.net/prod.php?which=%s"

#define MENU_SCANREPOS_HOTKEY "R"
#define MENU_ADDNONWHDLOADGAME_HOTKEY "A"
#define MENU_ABOUT_HOTKEY "?"
#define MENU_QUIT_HOTKEY "Q"
#define MENU_PROPERTIES_HOTKEY "P"
#define MENU_INFORMATION_HOTKEY "I"
#define MENU_DELETE_HOTKEY "D"

#define MAX_SLAVE_TITLE_SIZE 128
#define MAX_GENRE_NAME_SIZE 32
#define MAX_PATH_SIZE 256
#define MAX_CHIPSET_SIZE 16

typedef struct genresList
{
	char title[MAX_GENRE_NAME_SIZE];
	struct genresList *next;
} genresList;

typedef struct chipsetList
{
	char title[MAX_CHIPSET_SIZE];
	struct chipsetList *next;
} chipsetList;

typedef struct repos
{
	char repo[256];
	struct repos* next;
} repos_list;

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

enum {
	MENU_ACTIONS=1,
	MENU_SCAN,
	MENU_ADDGAME,
	MENU_SHOWHIDDEN,
	MENU_ABOUT,
	MENU_QUIT,
	MENU_GAME,
	MENU_GAMEPROPERTIES,
	MENU_ITEMINFO,
	MENU_GAMEFOLDER,
	MENU_PREFERENCES,
	MENU_SETTINGS,
	MENU_REPOSITORIES,
	MENU_MUISETTINGS,
	MENU_LAST
};

#endif
