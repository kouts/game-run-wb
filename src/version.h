/*
  version.h
  Version manipulation header for iGame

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

#ifndef MAJOR_VERS
#define MAJOR_VERS 1
#endif

#ifndef MINOR_VERS
#define MINOR_VERS 0
#endif

#ifndef PATCH_VERS
#define PATCH_VERS 0
#endif

#ifndef RELEASE_DATE
#define RELEASE_DATE 2025
#endif

#ifndef SOURCE_REVISION
#define SOURCE_REVISION unrecorded
#endif

#ifndef GAMELAUNCH_TARGET_CPU
#define GAMELAUNCH_TARGET_CPU 68000
#endif

#define GAMELAUNCH_STRINGIFY_VALUE(value) #value
#define GAMELAUNCH_STRINGIFY(value) GAMELAUNCH_STRINGIFY_VALUE(value)
#define GAMELAUNCH_VERSION GAMELAUNCH_STRINGIFY(MAJOR_VERS) "." GAMELAUNCH_STRINGIFY(MINOR_VERS) "." GAMELAUNCH_STRINGIFY(PATCH_VERS)

#ifndef VERSION
#define VERSION "$VER: GameLaunch " GAMELAUNCH_VERSION
#endif
