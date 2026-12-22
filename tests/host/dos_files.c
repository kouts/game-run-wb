/* AmigaDOS file calls on POSIX for suites without their own DOS fixture. */
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

#include <proto/dos.h>

BPTR Open(const char *path, LONG mode)
{
	/* AmigaDOS Open fails for drawers, even in read mode. */
	struct stat info;
	if (stat(path, &info) == 0 && S_ISDIR(info.st_mode))
		return 0;
	return (BPTR)fopen(path, mode == MODE_NEWFILE ? "wb" : "rb");
}

BOOL Close(BPTR file)
{
	return fclose((FILE *)file) == 0;
}

BOOL Rename(const char *source, const char *target)
{
	return rename(source, target) == 0;
}

BOOL DeleteFile(const char *path)
{
	return remove(path) == 0;
}

BPTR Lock(const char *path, LONG mode)
{
	(void)mode;
	return (BPTR)fopen(path, "rb");
}

void UnLock(BPTR lock)
{
	fclose((FILE *)lock);
}

LONG IoErr(void)
{
	return errno == ENOENT ? ERROR_OBJECT_NOT_FOUND : ERROR_OBJECT_IN_USE;
}
