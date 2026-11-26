#ifndef TEST_PROTO_ICON_H
#define TEST_PROTO_ICON_H

#include <workbench/workbench.h>

extern struct Library *IconBase;
struct DiskObject *GetDiskObject(const char *);
void FreeDiskObject(struct DiskObject *);
STRPTR FindToolType(STRPTR *, const char *);
BOOL MatchToolValue(const char *, const char *);

#endif
