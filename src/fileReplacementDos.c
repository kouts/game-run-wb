/* AmigaDOS operations used by saved lists and repository preferences. */

#include <proto/dos.h>

#include "fileReplacement.h"

__attribute__((noinline))
static enum ReplacementStatus statusFromIoError(void)
{
	LONG error = IoErr();
	return error == ERROR_OBJECT_NOT_FOUND || error == ERROR_DIR_NOT_FOUND ?
		REPLACEMENT_MISSING : REPLACEMENT_ERROR;
}

static enum ReplacementStatus inspectPath(const char *path)
{
	BPTR lock = Lock(path, SHARED_LOCK);
	if (!lock)
		return statusFromIoError();
	UnLock(lock);
	return REPLACEMENT_OK;
}

static enum ReplacementStatus movePath(const char *source, const char *target)
{
	return Rename(source, target) ? REPLACEMENT_OK : statusFromIoError();
}

static enum ReplacementStatus discardPath(const char *path)
{
	return DeleteFile(path) ? REPLACEMENT_OK : statusFromIoError();
}

const struct ReplacementFiles dosReplacementFiles = {
	.inspect = inspectPath,
	.move = movePath,
	.discard = discardPath
};
