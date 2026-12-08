/* Run the saved-list codec on a stdio stream the check owns. */
#ifndef LIBRARY_RECORDS_FILE_H
#define LIBRARY_RECORDS_FILE_H

#include "file-stream-host.h"
#include "libraryCodec.h"

static inline int readLibraryRecordsFile(FILE *file, BOOL *skippedRows)
{
	struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_READ);
	int error = readLibraryRecords(stream, skippedRows);
	releaseFileStream(stream);
	return error;
}

static inline BOOL writeLibraryRecordsFile(FILE *file)
{
	struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_WRITE);
	BOOL written = writeLibraryRecords(stream);
	releaseFileStream(stream);
	return written;
}

#endif
