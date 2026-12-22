/* Host checks can run the codecs on stdio streams they own. */
#ifndef FILE_STREAM_HOST_H
#define FILE_STREAM_HOST_H

#include <stdio.h>

#include "file_stream.h"

/* Borrow an open stdio stream. releaseFileStream leaves it open. */
struct FileStream *fileStreamFromFile(FILE *file, enum FileStreamMode mode);
void releaseFileStream(struct FileStream *stream);
/* Adopt an open stdio stream, which closeFileStream closes. */
struct FileStream *fileStreamOwningFile(FILE *file, enum FileStreamMode mode);
/* The stdio stream behind a host file stream. */
FILE *fileStreamFile(struct FileStream *stream);

#endif
