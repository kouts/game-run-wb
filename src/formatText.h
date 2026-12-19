/* Amiga RawDoFmt uses 16-bit integers by default. Pass 32-bit numbers with %ld or %lu. */
#include <stddef.h>

void formatText(char *text, size_t capacity, const char *format, ...);
