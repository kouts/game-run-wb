/* Readable CSV snapshots for host checks. The product stores the binary form. */
#ifndef CSV_FIXTURE_H
#define CSV_FIXTURE_H

#include "file_stream.h"
#include "library_codec.h"

#define CSV_FIXTURE_MARKER "GameRunWB library 1"

/* Return 0, ENOMEM, or EIO for a missing marker or malformed locations. Malformed rows are skipped. */
int readCsvFixture(struct FileStream *file, BOOL *skippedRows, struct RepositoryDirectory **locations);
BOOL writeCsvFixtureLocations(struct FileStream *file, const struct RepositoryDirectory *locations);
BOOL writeCsvFixtureRows(struct FileStream *file, UpdateLibraryRow update, void *context);

#endif
