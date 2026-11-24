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
#define MINOR_VERS 2
#endif

#ifndef PATCH_VERS
#define PATCH_VERS 1
#endif

#ifndef RELEASE_DATE
#define RELEASE_DATE 2025
#endif

#define COPY_END_YEAR 2026

#ifndef IGAME_TARGET_CPU
#define IGAME_TARGET_CPU 68000
#endif

#define IGAME_STRINGIFY_VALUE(value) #value
#define IGAME_STRINGIFY(value) IGAME_STRINGIFY_VALUE(value)
#define IGAME_VERSION IGAME_STRINGIFY(MAJOR_VERS) "." IGAME_STRINGIFY(MINOR_VERS) "." IGAME_STRINGIFY(PATCH_VERS)

#ifndef VERSION
#define VERSION "$VER: iGame-68K " IGAME_VERSION
#endif
