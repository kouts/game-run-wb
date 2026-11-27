/*
  strfuncs.h
  String functions header for iGame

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

#ifndef GAMELAUNCH_STRFUNCS_H
#define GAMELAUNCH_STRFUNCS_H

#include <exec/types.h>

/* Return the full source length. A positive capacity leaves a NUL terminator. */
int strlcpy(char *destination, const char *source, int capacity);
/* Return the bounded starting length plus the full source length.
 * A destination without a NUL within capacity is left as-is. */
int strlcat(char *destination, const char *source, int capacity);

/* Find the first case-insensitive match. An empty query returns the input pointer. */
char *strcasestr(const char *text, const char *query);
/* Produce a display title from a drawer name within the output capacity. */
void formatDirectoryTitle(const char *drawerName, char *title, int capacity);
/* Every byte present must be an ASCII digit. An empty string is accepted. */
BOOL hasOnlyDecimalDigits(const char *text);

#endif
