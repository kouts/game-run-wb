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

typedef struct repos
{
	char repo[256];
	struct repos* next;
} repos_list;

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
