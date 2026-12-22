#ifndef TEST_DOS_DOSEXTENS_H
#define TEST_DOS_DOSEXTENS_H

#include <exec/types.h>

struct Process { APTR pr_WindowPtr; };
struct DosList { int unused; };

enum { LDF_READ = 1, LDF_ASSIGNS = 16 };

/* Host locks carry no handler port; ReadLink receives the lock itself. */
struct MsgPort;
struct FileLock { struct MsgPort *fl_Task; };
#define BADDR(bptr) ((void)(bptr), (struct FileLock *)&testFileLock)
extern struct FileLock testFileLock;

#endif
