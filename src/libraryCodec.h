#ifndef GAMELAUNCH_LIBRARY_CODEC_H
#define GAMELAUNCH_LIBRARY_CODEC_H

#include <stdio.h>
#include <exec/types.h>

/* Read into the game list. Report skipped records so the caller can protect the file. */
int readLibraryRecords(FILE *file, BOOL *skippedRows);
BOOL writeLibraryRecords(FILE *file);

#endif
