#ifndef TEST_PROTO_DOS_H
#define TEST_PROTO_DOS_H

#include <dos/dos.h>

enum {
	SHARED_LOCK = -2,
	EXCLUSIVE_LOCK = -1,
	DOS_FIB = 2,
	MODE_OLDFILE = 1005,
	MODE_NEWFILE = 1006,
	RETURN_WARN = 5,
	ST_USERDIR = 2,
	ST_LINKDIR = 4,
	ST_FILE = -3,
	ERROR_NO_FREE_STORE = 103,
	ERROR_OBJECT_IN_USE = 202,
	ERROR_OBJECT_EXISTS = 203,
	ERROR_DIR_NOT_FOUND = 204,
	ERROR_OBJECT_NOT_FOUND = 205,
	ERROR_INVALID_COMPONENT_NAME = 210,
	ERROR_LINE_TOO_LONG = 120,
	ERROR_OBJECT_WRONG_TYPE = 212,
	ERROR_NO_MORE_ENTRIES = 232,
	ID_FFS_DISK = 0x444F5301,
	ID_INTER_FFS_DISK = 0x444F5303,
	ID_LONG_FFS_DISK = 0x444F5307,
	OFFSET_BEGINNING = -1,
	OFFSET_CURRENT = 0,
	OFFSET_END = 1,
	LOCK_DIFFERENT = -1,
	LOCK_SAME = 0,
};

struct InfoData { LONG id_DiskType; };

struct FileInfoBlock {
	char fib_FileName[108];
	LONG fib_DirEntryType;
	unsigned int next;
};

BPTR Lock(const char *, LONG);
BPTR CreateDir(const char *);
void UnLock(BPTR);
LONG IoErr(void);
LONG SetIoErr(LONG);
BOOL Info(BPTR, struct InfoData *);
void *AllocDosObject(ULONG, void *);
void FreeDosObject(ULONG, void *);
BOOL Examine(BPTR, struct FileInfoBlock *);
BOOL ExNext(BPTR, struct FileInfoBlock *);
BOOL NameFromLock(BPTR, char *, LONG);
BOOL AddPart(char *, const char *, LONG);
const char *FilePart(const char *);
BPTR GetProgramDir(void);
LONG SameLock(BPTR, BPTR);
struct MsgPort;
LONG ReadLink(struct MsgPort *, BPTR, STRPTR, STRPTR, ULONG);
struct TagItem;
BPTR ParentDir(BPTR);
BPTR CurrentDir(BPTR);
BPTR Input(void);
BPTR Output(void);
BPTR Open(const char *, LONG);
BOOL Close(BPTR);
BOOL Rename(const char *, const char *);
BOOL DeleteFile(const char *);
LONG Seek(BPTR, LONG, LONG);
LONG Read(BPTR, void *, LONG);
LONG Write(BPTR, const void *, LONG);
BPTR OpenFromLock(BPTR);
LONG SetFileSize(BPTR, LONG, LONG);
struct DosList;
struct DosList *LockDosList(ULONG);
struct DosList *FindDosEntry(const struct DosList *, const char *, ULONG);
void UnLockDosList(ULONG);
LONG SystemTagList(const char *, const struct TagItem *);
BOOL Execute(const char *, BPTR, BPTR);

#endif
