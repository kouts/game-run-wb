#ifndef NATIVE_RUNTIME_H
#define NATIVE_RUNTIME_H

/* Amiga libc declarations use the stack ABI. The product calls its own
 * small operations in registers. Include the SDK first so its ABI stays intact. */
#include <stdlib.h>
#include <string.h>

size_t nativeLength(const char *text);
int nativeCompare(const char *left, const char *right);
int nativeComparePrefix(const char *left, const char *right, size_t limit);
char *nativeCopyString(char *destination, const char *source);
char *nativeFindByte(const char *text, int byte);
char *nativeLastByte(const char *text, int byte);
size_t nativeSpan(const char *text, const char *stop);
char *nativeFindAny(const char *text, const char *stop);
void *nativeCopyMemory(void *to, const void *from, size_t size);
void *nativeMalloc(size_t size);
void *nativeCalloc(size_t count, size_t size);
void *nativeRealloc(void *ptr, size_t size);
void nativeFree(void *ptr);

#ifdef __m68k__
#define strlen nativeLength
#define strcmp nativeCompare
#define strncmp nativeComparePrefix
#define strcpy nativeCopyString
#define strchr nativeFindByte
#define strrchr nativeLastByte
#define strcspn nativeSpan
#define strpbrk nativeFindAny
#define memcpy nativeCopyMemory
#define malloc nativeMalloc
#define calloc nativeCalloc
#define realloc nativeRealloc
#define free nativeFree
#endif

#endif
