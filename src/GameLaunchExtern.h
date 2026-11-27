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

typedef struct repos
{
	char repo[256];
	struct repos* next;
} repos_list;

#endif
