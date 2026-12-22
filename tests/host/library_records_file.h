/* Run the readable CSV fixture codec on a stdio stream the check owns. */
#ifndef LIBRARY_RECORDS_FILE_H
#define LIBRARY_RECORDS_FILE_H

#include "file_stream_host.h"
#include "csv_fixture.h"
#include "repository_draft.h"

/* Read a whole snapshot into the game list. Its locations are discarded. */
static inline int readLibraryRecordsFile(FILE *file, BOOL *skippedRows)
{
	struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_READ);
	struct RepositoryDirectory *locations = NULL;
	int error = readCsvFixture(stream, skippedRows, &locations);
	freeNativeRepositories(locations);
	releaseFileStream(stream);
	return error;
}

/* Write a whole snapshot without locations. */
static inline BOOL writeLibraryRecordsFile(FILE *file)
{
	struct FileStream *stream = fileStreamFromFile(file, FILE_STREAM_WRITE);
	BOOL written = writeCsvFixtureLocations(stream, NULL) && writeCsvFixtureRows(stream, NULL, NULL);
	releaseFileStream(stream);
	return written;
}

#endif
