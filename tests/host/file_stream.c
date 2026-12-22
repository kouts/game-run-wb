/*
 * stdio backend for src/file_stream.h in host checks. A suite's -D stdio fault
 * hooks apply here too, so the product code meets the same injected failures.
 */
#include <stdio.h>
#include <stdlib.h>

#include "file_stream_host.h"

/* The wrapper itself must not consume a suite's injected allocation failures. */
#undef calloc
#undef free
void *calloc(size_t, size_t);
void free(void *);

struct FileStream
{
	FILE *file;
	BOOL writing, owned;
};

static struct FileStream *wrap(FILE *file, enum FileStreamMode mode, BOOL owned)
{
	struct FileStream *stream = calloc(1, sizeof(*stream));
	if (!stream)
		abort();
	stream->file = file;
	stream->writing = mode == FILE_STREAM_WRITE;
	stream->owned = owned;
	return stream;
}

struct FileStream *openFileStream(const char *path, enum FileStreamMode mode, size_t bufferSize)
{
	FILE *file = fopen(path, mode == FILE_STREAM_WRITE ? "wb" : "rb");
	if (!file)
		return NULL;
	/* The stream falls back to its default buffer, as the product does. */
	(void)setvbuf(file, NULL, _IOFBF, bufferSize);
	return wrap(file, mode, TRUE);
}

struct FileStream *fileStreamFromFile(FILE *file, enum FileStreamMode mode)
{
	return wrap(file, mode, FALSE);
}

struct FileStream *fileStreamOwningFile(FILE *file, enum FileStreamMode mode)
{
	return wrap(file, mode, TRUE);
}

FILE *fileStreamFile(struct FileStream *stream)
{
	return stream->file;
}

void releaseFileStream(struct FileStream *stream)
{
	free(stream);
}

BOOL closeFileStream(struct FileStream *stream)
{
	BOOL success = TRUE;
	/* Some stdio flushes report success while setting the stream error flag. */
	if (stream->writing && (fflush(stream->file) != 0 || ferror(stream->file)))
		success = FALSE;
	if (stream->owned && fclose(stream->file) != 0)
		success = FALSE;
	free(stream);
	return success;
}

char *readStreamLine(struct FileStream *stream, char *line, int capacity)
{
	return fgets(line, capacity, stream->file);
}

int readStreamLineLength(struct FileStream *stream, char *line, int capacity)
{
	int length = 0;
	while (length < capacity - 1)
	{
		int byte = readStreamByte(stream);
		if (byte == FILE_STREAM_END)
			break;
		line[length++] = (char)byte;
		if (byte == '\n')
			break;
	}
	line[length] = '\0';
	return length;
}

int readStreamByte(struct FileStream *stream)
{
	int byte = fgetc(stream->file);
	return byte == EOF ? FILE_STREAM_END : byte;
}

BOOL readStreamBytes(struct FileStream *stream, void *target, size_t length)
{
	return fread(target, 1, length, stream->file) == length;
}

BOOL streamAtEnd(const struct FileStream *stream)
{
	return feof(stream->file) != 0;
}

BOOL streamFailed(const struct FileStream *stream)
{
	return ferror(stream->file) != 0;
}

BOOL writeStream(struct FileStream *stream, const void *data, size_t length)
{
	const unsigned char *bytes = data;
	for (size_t i = 0; i < length; i++)
		if (fputc(bytes[i], stream->file) == EOF)
			return FALSE;
	return !ferror(stream->file);
}
