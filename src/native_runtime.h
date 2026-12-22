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

/* Keep the NDK register calls in one place. The non-LTO startup must
 * still be able to open DOS and reject a wrong CPU on a bare 68000. */
#if defined(__m68k__) && !defined(APP_REQUIRES_68020)
#include <proto/dos.h>
#include <proto/exec.h>

/* GCC folds identical local wrappers at LTO. Leave per-row calls inline. */
#define SHARED_CALL static __attribute__((noinline, unused))
SHARED_CALL LONG nativeIoErr(void) { return IoErr(); }
SHARED_CALL void nativeUnLock(BPTR lock) { UnLock(lock); }
SHARED_CALL LONG nativeSetIoErr(LONG n) { return SetIoErr(n); }
SHARED_CALL BPTR nativeLock(CONST_STRPTR path, LONG mode) { return Lock(path, mode); }
SHARED_CALL LONG nativeClose(BPTR file) { return Close(file); }
SHARED_CALL BPTR nativeOpen(CONST_STRPTR path, LONG mode) { return Open(path, mode); }
SHARED_CALL LONG nativeDeleteFile(CONST_STRPTR path) { return DeleteFile(path); }
SHARED_CALL BOOL nativeAddPart(STRPTR path, CONST_STRPTR leaf, ULONG size) { return AddPart(path, leaf, size); }
SHARED_CALL BPTR nativeCurrentDir(BPTR lock) { return CurrentDir(lock); }
SHARED_CALL STRPTR nativeFilePart(CONST_STRPTR path) { return FilePart(path); }
SHARED_CALL LONG nativeExamine(BPTR lock, struct FileInfoBlock *info) { return Examine(lock, info); }
SHARED_CALL struct Library *nativeOpenLibrary(CONST_STRPTR name, ULONG version) { return OpenLibrary(name, version); }
SHARED_CALL void nativeCloseLibrary(struct Library *library) { CloseLibrary(library); }
SHARED_CALL struct Task *nativeFindTask(CONST_STRPTR name) { return FindTask(name); }
SHARED_CALL void nativeFreeVec(APTR memory) { FreeVec(memory); }
SHARED_CALL APTR nativeAllocDosObject(ULONG type, const struct TagItem *tags) { return AllocDosObject(type, tags); }
SHARED_CALL void nativeFreeDosObject(ULONG type, APTR object) { FreeDosObject(type, object); }
SHARED_CALL LONG nativeNameFromLock(BPTR lock, char *path, LONG size) { return NameFromLock(lock, (STRPTR)path, size); }
#undef SHARED_CALL

#undef AllocDosObject
#define AllocDosObject nativeAllocDosObject
#undef FreeDosObject
#define FreeDosObject nativeFreeDosObject
#undef NameFromLock
#define NameFromLock nativeNameFromLock

#undef IoErr
#define IoErr nativeIoErr
#undef UnLock
#define UnLock nativeUnLock
#undef SetIoErr
#define SetIoErr nativeSetIoErr
#undef Lock
#define Lock nativeLock
#undef Close
#define Close nativeClose
#undef Open
#define Open nativeOpen
#undef DeleteFile
#define DeleteFile nativeDeleteFile
#undef AddPart
#define AddPart nativeAddPart
#undef CurrentDir
#define CurrentDir nativeCurrentDir
#undef FilePart
#define FilePart nativeFilePart
#undef Examine
#define Examine nativeExamine
#undef OpenLibrary
#define OpenLibrary nativeOpenLibrary
#undef CloseLibrary
#define CloseLibrary nativeCloseLibrary
#undef FindTask
#define FindTask nativeFindTask
#undef FreeVec
#define FreeVec nativeFreeVec
#endif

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
