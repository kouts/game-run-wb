/* AmigaDOS file streams with one caller-sized buffer. */
#include <string.h>

#include <dos/dos.h>
#include <exec/memory.h>
#include <proto/dos.h>
#include <proto/exec.h>

#include "fileStream.h"

struct FileStream
{
	BPTR handle;
	/* Reading: unread bytes. Writing: the next free byte and the end of the buffer. */
	UBYTE *next, *end;
	size_t size;
	BOOL writing, atEnd, failed;
	UBYTE buffer[];
};

enum { FALLBACK_BUFFER_SIZE = 256 };

struct FileStream *openFileStream(const char *path, enum FileStreamMode mode, size_t bufferSize)
{
	/* Like setvbuf, a large buffer that cannot be allocated falls back to a small one. */
	struct FileStream *stream = AllocVec(sizeof(*stream) + bufferSize, MEMF_ANY);
	if (!stream && bufferSize > FALLBACK_BUFFER_SIZE)
	{
		bufferSize = FALLBACK_BUFFER_SIZE;
		stream = AllocVec(sizeof(*stream) + bufferSize, MEMF_ANY);
	}
	if (!stream)
	{
		SetIoErr(ERROR_NO_FREE_STORE);
		return NULL;
	}
	BOOL writing = mode == FILE_STREAM_WRITE;
	stream->handle = Open(path, writing ? MODE_NEWFILE : MODE_OLDFILE);
	if (!stream->handle)
	{
		/* FreeVec leaves IoErr() for the caller. */
		FreeVec(stream);
		return NULL;
	}
	stream->next = stream->buffer;
	stream->end = writing ? stream->buffer + bufferSize : stream->buffer;
	stream->size = bufferSize;
	stream->writing = writing;
	stream->atEnd = FALSE;
	stream->failed = FALSE;
	return stream;
}

static BOOL fill(struct FileStream *stream)
{
	if (stream->atEnd || stream->failed)
		return FALSE;
	LONG length = Read(stream->handle, stream->buffer, stream->size);
	stream->next = stream->buffer;
	stream->end = stream->buffer + (length > 0 ? length : 0);
	if (length < 0)
		stream->failed = TRUE;
	else if (length == 0)
		stream->atEnd = TRUE;
	return length > 0;
}

static BOOL flush(struct FileStream *stream)
{
	LONG length = stream->next - stream->buffer;
	if (length && !stream->failed && Write(stream->handle, stream->buffer, length) != length)
		stream->failed = TRUE;
	stream->next = stream->buffer;
	return !stream->failed;
}

BOOL closeFileStream(struct FileStream *stream)
{
	/* As with fclose, an earlier read error is reported by streamFailed instead. */
	BOOL success = !stream->writing || flush(stream);
	if (!Close(stream->handle))
		success = FALSE;
	FreeVec(stream);
	return success;
}

int readStreamByte(struct FileStream *stream)
{
	if (stream->next == stream->end && !fill(stream))
		return FILE_STREAM_END;
	return *stream->next++;
}

int readStreamLineLength(struct FileStream *stream, char *line, int capacity)
{
	char *out = line;
	size_t room = capacity - 1;
	while (room)
	{
		if (stream->next == stream->end && !fill(stream))
			break;
		size_t count = stream->end - stream->next;
		if (count > room)
			count = room;
		const UBYTE *newline = memchr(stream->next, '\n', count);
		if (newline)
			count = newline + 1 - stream->next;
		memcpy(out, stream->next, count);
		out += count;
		stream->next += count;
		room -= count;
		if (newline)
			break;
	}
	if (stream->failed)
		return 0;
	*out = '\0';
	return out - line;
}

char *readStreamLine(struct FileStream *stream, char *line, int capacity)
{
	return readStreamLineLength(stream, line, capacity) ? line : NULL;
}

BOOL streamAtEnd(const struct FileStream *stream)
{
	return stream->atEnd;
}

BOOL streamFailed(const struct FileStream *stream)
{
	return stream->failed;
}

BOOL writeStream(struct FileStream *stream, const void *data, size_t length)
{
	const UBYTE *bytes = data;
	while (length)
	{
		if (stream->next == stream->end && !flush(stream))
			return FALSE;
		size_t room = stream->end - stream->next;
		if (room > length)
			room = length;
		memcpy(stream->next, bytes, room);
		stream->next += room;
		bytes += room;
		length -= room;
	}
	return !stream->failed;
}
