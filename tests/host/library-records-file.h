/* Run the saved-list codec on a stdio stream the check owns. */
#ifndef LIBRARY_RECORDS_FILE_H
#define LIBRARY_RECORDS_FILE_H

#include "file-stream-host.h"
#include "libraryCodec.h"
#include "repositoryDraft.h"

/* Read a whole snapshot into the game list. Its locations are discarded. */
static inline int readLibraryRecordsFile(FILE *file, BOOL *skippedRows)
{
	struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_READ);
	struct RepositoryDirectory *locations = NULL;
	int error = readLibrarySnapshot(stream, skippedRows, &locations);
	freeNativeRepositories(locations);
	releaseFileStream(stream);
	return error;
}

/* Write a whole snapshot without locations. */
static inline BOOL writeLibraryRecordsFile(FILE *file)
{
	struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_WRITE);
	BOOL written = writeLibraryLocations(stream, NULL) && writeLibraryRecordsWith(stream, NULL, NULL);
	releaseFileStream(stream);
	return written;
}

/* Append game rows to a snapshot already started with writeLibraryRecordsFile. */
static inline BOOL writeLibraryRowsFile(FILE *file)
{
	struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_WRITE);
	BOOL written = writeLibraryRecordsWith(stream, NULL, NULL);
	releaseFileStream(stream);
	return written;
}

#endif
