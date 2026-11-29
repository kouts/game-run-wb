/* The product's validated format strings use %s, %d, %ld, %lu and %%. */
#include <stddef.h>
#include <stdio.h>

void formatText(char *text, size_t capacity, const char *format, ...);
int formatFile(FILE *file, const char *format, ...);
