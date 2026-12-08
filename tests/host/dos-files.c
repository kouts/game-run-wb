/* AmigaDOS file calls on POSIX for suites without their own DOS fixture. */
#include <stdio.h>

#include <proto/dos.h>

BPTR Open(const char *path, LONG mode)
{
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
