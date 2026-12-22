#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "file_stream_host.h"
#include "file_replacement.h"

#undef fflush
#undef fclose
int fflush(FILE *);
int fclose(FILE *);

static const struct ReplacementPaths paths = { "current", "previous", "staged" };
enum Failure { NO_FAILURE, WRITE_FAILURE, FLUSH_FAILURE, CLOSE_FAILURE, PROMOTION_FAILURE, ROLLBACK_FAILURE };
static enum Failure fault;
static const char *failInspect;
static BOOL loseBackupOnDiscard;
static FILE *stageStream;

int replacementTestFlush(FILE *file)
{
	int result = fflush(file);
	if (file == stageStream && fault == FLUSH_FAILURE)
	{
		assert(result == EOF && ferror(file));
		return 0;
	}
	return result;
}

int replacementTestClose(FILE *file)
{
	BOOL staged = file == stageStream;
	if (staged)
		stageStream = NULL;
	int result = fclose(file);
	if (staged && fault == FLUSH_FAILURE)
		return 0;
	if (staged && fault == CLOSE_FAILURE)
	{
		assert(result == 0);
		return EOF;
	}
	return result;
}

static enum ReplacementStatus errorStatus(void)
{
	return errno == ENOENT ? REPLACEMENT_MISSING : REPLACEMENT_ERROR;
}

static enum ReplacementStatus inspectPath(const char *path)
{
	if (failInspect && !strcmp(path, failInspect))
		return REPLACEMENT_ERROR;
	struct stat info;
	return stat(path, &info) == 0 ? REPLACEMENT_OK : errorStatus();
}

static enum ReplacementStatus movePath(const char *source, const char *target)
{
	if (fault >= PROMOTION_FAILURE && !strcmp(source, paths.staged))
		return REPLACEMENT_ERROR;
	if (fault == ROLLBACK_FAILURE && !strcmp(source, paths.previous))
		return REPLACEMENT_ERROR;
	return rename(source, target) == 0 ? REPLACEMENT_OK : errorStatus();
}

static enum ReplacementStatus discardPath(const char *path)
{
	if (loseBackupOnDiscard && !strcmp(path, paths.previous))
		assert(remove(path) == 0);
	return remove(path) == 0 ? REPLACEMENT_OK : errorStatus();
}

static const struct ReplacementFiles files = { inspectPath, movePath, discardPath };

static void writeFixture(const char *path, const char *text)
{
	FILE *file = fopen(path, "wb");
	assert(file);
	assert(fputs(text, file) >= 0);
	assert(fclose(file) == 0);
}

static void checkFixture(const char *path, const char *contents)
{
	char buffer[32];
	FILE *file = fopen(path, "rb");
	assert(file);
	size_t count = fread(buffer, 1, sizeof(buffer) - 1, file);
	assert(feof(file) && fclose(file) == 0);
	buffer[count] = '\0';
	assert(!strcmp(buffer, contents));
}

static BOOL writeStage(struct FileStream *stream, const void *data)
{
	FILE *file = fileStreamFile(stream);
	stageStream = file;
	assert(fputs(data, file) >= 0);
	/* Make the pending buffered write fail at the next flush. */
	if (fault == FLUSH_FAILURE)
		assert(close(fileno(file)) == 0);
	return fault != WRITE_FAILURE;
}

static void checkInterruptedStates(void)
{
	BOOL present;
	assert(recoverFileReplacement(&paths, &files, FALSE, &present) && !present);
	writeFixture(paths.previous, "backup");
	writeFixture(paths.staged, "unfinished");
	assert(recoverFileReplacement(&paths, &files, FALSE, &present) && present);
	checkFixture(paths.current, "backup");
	checkFixture(paths.staged, "unfinished");
	assert(inspectPath(paths.previous) == REPLACEMENT_MISSING);

	writeFixture(paths.previous, "obsolete");
	assert(recoverFileReplacement(&paths, &files, FALSE, NULL));
	checkFixture(paths.current, "backup");
	assert(inspectPath(paths.previous) == REPLACEMENT_MISSING);

	failInspect = paths.current;
	assert(!recoverFileReplacement(&paths, &files, FALSE, &present));
	failInspect = paths.previous;
	assert(!recoverFileReplacement(&paths, &files, FALSE, &present));
	failInspect = NULL;
	loseBackupOnDiscard = TRUE;
	writeFixture(paths.previous, "obsolete");
	assert(!recoverFileReplacement(&paths, &files, FALSE, NULL));
	writeFixture(paths.previous, "obsolete");
	assert(recoverFileReplacement(&paths, &files, TRUE, NULL));
	loseBackupOnDiscard = FALSE;
}

static void checkSave(void)
{
	for (fault = WRITE_FAILURE; fault <= ROLLBACK_FAILURE; fault++)
	{
		struct ReplacementResult result = replaceFileContents(&paths, &files,
			REPLACEMENT_BACKUP_IF_PRESENT, 64, writeStage, "new contents");
		assert(result.opened && !result.replaced);
		assert(inspectPath(paths.staged) == REPLACEMENT_MISSING);
		if (fault == ROLLBACK_FAILURE)
		{
			assert(inspectPath(paths.current) == REPLACEMENT_MISSING);
			checkFixture(paths.previous, "backup");
			break;
		}
		checkFixture(paths.current, "backup");
		assert(inspectPath(paths.previous) == REPLACEMENT_MISSING);
	}

	fault = NO_FAILURE;
	assert(recoverFileReplacement(&paths, &files, FALSE, NULL));
	checkFixture(paths.current, "backup");
	assert(mkdir(paths.staged, 0700) == 0);
	assert(!replaceFileContents(&paths, &files, REPLACEMENT_BACKUP_REQUIRED,
		64, writeStage, "new contents").opened);
	checkFixture(paths.current, "backup");
	assert(rmdir(paths.staged) == 0);

	assert(replaceFileContents(&paths, &files, REPLACEMENT_BACKUP_REQUIRED,
		64, writeStage, "new contents").replaced);
	checkFixture(paths.current, "new contents");
	assert(inspectPath(paths.previous) == REPLACEMENT_MISSING);
	assert(inspectPath(paths.staged) == REPLACEMENT_MISSING);
	assert(remove(paths.current) == 0);
	assert(replaceFileContents(&paths, &files, REPLACEMENT_NO_BACKUP,
		64, writeStage, "first contents").replaced);
	checkFixture(paths.current, "first contents");
	assert(remove(paths.current) == 0);
	assert(replaceFileContents(&paths, &files, REPLACEMENT_BACKUP_IF_PRESENT,
		64, writeStage, "first with optional backup").replaced);
	checkFixture(paths.current, "first with optional backup");
}

int main(void)
{
	checkInterruptedStates();
	checkSave();
	puts("PASS: replacement recovery, stage open, write, flush and close failures, and promotion rollback");
	return 0;
}
