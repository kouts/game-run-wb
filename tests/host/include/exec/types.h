#ifndef TEST_EXEC_TYPES_H
#define TEST_EXEC_TYPES_H

/* The NDK uses a 16-bit BOOL. Three stream flags precede the DMA buffer. */
typedef short BOOL;
typedef long LONG;
typedef unsigned long ULONG;
typedef unsigned char UBYTE;
typedef char *STRPTR;
typedef void *APTR;

#define FALSE 0
#define TRUE 1

#endif
