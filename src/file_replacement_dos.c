/* AmigaDOS operations used by saved lists and repository preferences. */

#include <proto/dos.h>

#include "file_replacement.h"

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

/* Any file that cannot be opened for reading counts as missing. */
static enum ReplacementStatus inspectPreference(const char *path)
{
	BPTR file = Open(path, MODE_OLDFILE);
	if (!file)
		return REPLACEMENT_MISSING;
	Close(file);
	return REPLACEMENT_OK;
}

const struct ReplacementFiles preferenceFiles = {
	.inspect = inspectPreference,
	.move = movePath,
	.discard = discardPath
};
