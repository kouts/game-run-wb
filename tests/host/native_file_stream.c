/* Line reads through the shipped AmigaDOS file stream. Other suites replace it with stdio. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "file_stream.h"

static struct { const char *data; LONG size, next, failAt; } file;
static ULONG largestAllocation;

void *AllocVec(ULONG size, ULONG flags)
{
	(void)flags;
	return size <= largestAllocation ? malloc(size) : NULL;
}

void FreeVec(void *memory) { free(memory); }
BPTR Open(const char *path, LONG mode) { (void)path; return mode == MODE_OLDFILE; }
BOOL Close(BPTR handle) { return handle == 1; }
LONG SetIoErr(LONG error) { return error; }

LONG Read(BPTR handle, void *buffer, LONG length)
{
	assert(handle == 1);
	if (file.next == file.failAt)
		return -1;
	LONG end = file.failAt > file.next ? file.failAt : file.size;
	if (length > end - file.next)
		length = end - file.next;
	memcpy(buffer, file.data + file.next, length);
	file.next += length;
	return length;
}

/* Only the read paths run here. */
LONG Write(BPTR handle, const void *data, LONG length) { (void)handle; (void)data; (void)length; abort(); }
BPTR OpenFromLock(BPTR lock) { (void)lock; abort(); }
LONG SetFileSize(BPTR handle, LONG size, LONG mode) { (void)handle; (void)size; (void)mode; abort(); }
LONG IoErr(void) { abort(); }
void UnLock(BPTR lock) { (void)lock; abort(); }

/* Read data to its end or to an error at failAt, and compare each line's length, bytes and NUL. */
static void checkLines(const char *data, LONG size, LONG failAt, size_t bufferSize, int capacity, const int *lengths)
{
	char line[600];
	file.data = data;
	file.size = size;
	file.next = 0;
	file.failAt = failAt;
	struct FileStream *stream = openFileStream("file", FILE_STREAM_READ, bufferSize);
	assert(stream);
	const char *expected = data;
	do
	{
		memset(line, '#', sizeof(line));
		assert(readStreamLineLength(stream, line, capacity) == *lengths);
		assert(!memcmp(line, expected, *lengths));
		assert((!*lengths && failAt >= 0) || !line[*lengths]);
		assert(line[capacity] == '#');
		expected += *lengths;
	} while (*lengths++);
	assert(failAt >= 0 || expected == data + size);
	assert(streamFailed(stream) == (failAt >= 0) && streamAtEnd(stream) == (failAt < 0));
	assert(closeFileStream(stream));
}

#define CHECK_TEXT(text, failAt, buffer, capacity, ...) \
	checkLines(text, sizeof(text) - 1, failAt, buffer, capacity, (const int[]){ __VA_ARGS__ })

int main(void)
{
	largestAllocation = 16384;
	/* An eight-byte buffer ends just after, or just before, the first newline. */
	CHECK_TEXT("1234567\nab\n", -1, 8, 32, 8, 3, 0);
	CHECK_TEXT("12345678\nab\n", -1, 8, 32, 9, 3, 0);
	/* Seven bytes fit. A longer line continues in the next read, even when only its newline is left. */
	CHECK_TEXT("123456\nab\n", -1, 32, 8, 7, 3, 0);
	CHECK_TEXT("1234567\nab\n", -1, 32, 8, 7, 1, 3, 0);
	CHECK_TEXT("1234567890123456\n", -1, 5, 8, 7, 7, 3, 0);
	CHECK_TEXT("ab\nlast", -1, 8, 32, 3, 4, 0);
	CHECK_TEXT("\n\n", -1, 8, 32, 1, 1, 0);
	CHECK_TEXT("", -1, 8, 32, 0);
	CHECK_TEXT("a\0b\n\0\n\200\212\377\n", -1, 4, 32, 4, 2, 4, 0);
	/* An error between lines, and one that discards a partial line. */
	CHECK_TEXT("ab\ncd\n", 3, 8, 32, 3, 0);
	CHECK_TEXT("ab\ncd\n", 4, 8, 32, 3, 0);

	/* When the large buffer cannot be allocated, a line spans refills of the 256-byte fallback. */
	char text[600];
	memset(text, 'x', sizeof(text));
	text[255] = text[556] = '\n';
	largestAllocation = 1024;
	checkLines(text, sizeof(text), -1, 8192, 512, (const int[]){ 256, 301, 43, 0 });
	largestAllocation = 0;
	assert(!openFileStream("file", FILE_STREAM_READ, 8192));
	puts("PASS: native line reads across refills, capacities, file ends, raw bytes, read errors and the small buffer");
	return 0;
}
