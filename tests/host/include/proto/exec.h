#ifndef TEST_PROTO_EXEC_H
#define TEST_PROTO_EXEC_H

#include <exec/types.h>

struct Task;
struct Task *FindTask(const char *);

struct Library;
struct Library *OpenLibrary(const char *, ULONG);
void CloseLibrary(struct Library *);
void *AllocVec(ULONG size, ULONG flags);
void FreeVec(void *memory);
void CopyMem(const void *from, void *to, ULONG size);

#endif
