/* text helper declarations. */

#ifndef TEXT_UTILITIES_H
#define TEXT_UTILITIES_H

#include <exec/types.h>

/* Return the full source length. A positive capacity leaves a NUL terminator. */
int copyText(char *destination, const char *source, int capacity);
/* Return the bounded starting length plus the full source length.
 * A destination without a NUL within capacity is left as-is. */
int appendText(char *destination, const char *source, int capacity);

/* Compare complete strings using ASCII case folding. */
BOOL equalTextIgnoringCase(const char *left, const char *right);
/* Find the first case-insensitive match. An empty query returns the input pointer. */
const char *findTextIgnoringCase(const char *text, const char *query);
/* Produce a display title from a drawer name within the output capacity. */
void formatDirectoryTitle(char *title, int capacity, const char *drawerName);
/* Every byte present must be an ASCII digit. An empty string is accepted. */
BOOL hasOnlyDecimalDigits(const char *text);

#endif
