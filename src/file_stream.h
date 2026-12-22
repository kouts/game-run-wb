/* Buffered sequential file access for saved lists and preferences. */
#ifndef FILE_STREAM_H
#define FILE_STREAM_H

#include <stddef.h>
#include <exec/types.h>
#include <dos/dos.h>

struct FileStream;

enum FileStreamMode { FILE_STREAM_READ, FILE_STREAM_WRITE };
enum { FILE_STREAM_END = -1 };

/* Write mode creates or truncates the file and holds an exclusive lock until close.
 * A NULL result leaves the reason in IoErr(), ERROR_NO_FREE_STORE for no memory. */
struct FileStream *openFileStream(const char *path, enum FileStreamMode mode, size_t bufferSize);
/* Write mode on an exclusive lock on a file: open the locked file without a second
 * path lookup and empty it. The stream owns the lock; a NULL result releases it. */
struct FileStream *openLockedFileStream(BPTR lock, size_t bufferSize);
/* Report FALSE when a write, the final flush or the DOS close failed.
 * A read error stays visible through streamFailed() until the stream closes. */
BOOL closeFileStream(struct FileStream *stream);

/* Read up to capacity - 1 bytes, stopping after a newline. Return NULL at the end
 * of the file with nothing read, or after a read error. */
char *readStreamLine(struct FileStream *stream, char *line, int capacity);
/* Return the number of bytes read so callers can reject embedded NULs. */
int readStreamLineLength(struct FileStream *stream, char *line, int capacity);
/* Return the next byte, or FILE_STREAM_END at the end of the file or after an error. */
int readStreamByte(struct FileStream *stream);
/* Read exactly length bytes, or return FALSE after a short read or failure. */
BOOL readStreamBytes(struct FileStream *stream, void *target, size_t length);

/* Discard the rest of an overlong line, including its newline. */
static inline void skipStreamLine(struct FileStream *stream)
{
	int byte;
	do {
		byte = readStreamByte(stream);
	} while (byte != '\n' && byte != FILE_STREAM_END);
}

/* A read reached the end of the file. */
BOOL streamAtEnd(const struct FileStream *stream);
/* A read or write failed. */
BOOL streamFailed(const struct FileStream *stream);

BOOL writeStream(struct FileStream *stream, const void *data, size_t length);

#endif
