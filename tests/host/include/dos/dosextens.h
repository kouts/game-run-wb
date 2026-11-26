#ifndef TEST_DOS_DOSEXTENS_H
#define TEST_DOS_DOSEXTENS_H

typedef void *APTR;

struct Process { APTR pr_WindowPtr; };
struct DosList { int unused; };

enum { LDF_READ = 1, LDF_ASSIGNS = 16 };

#endif
