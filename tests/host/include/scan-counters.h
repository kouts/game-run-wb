#ifndef TEST_SCAN_COUNTERS_H
#define TEST_SCAN_COUNTERS_H

#include <stdlib.h>
#include <string.h>

int scanCountedStrncmp(const char *, const char *, size_t);
void *scanTestCalloc(size_t, size_t);
void *scanTestMalloc(size_t);
unsigned int scanTestMallocCalls(void);

enum ScanTestIndex { SCAN_TEST_PATH, SCAN_TEST_TITLE };
void *scanTestIndexCalloc(enum ScanTestIndex, size_t, size_t);
enum ScanTestAllocation { SCAN_TEST_GAME, SCAN_TEST_NAMES, SCAN_TEST_FIB };
void scanTestSetAllocFailure(enum ScanTestAllocation, unsigned int, unsigned int);
int scanTestFailAlloc(enum ScanTestAllocation);

#define strncmp(left, right, limit) scanCountedStrncmp(left, right, limit)
#define calloc(count, size) scanTestCalloc(count, size)
#define malloc(size) scanTestMalloc(size)
#define SCAN_INDEX_CALLOC(key, count, size) \
	scanTestIndexCalloc((key) == SCAN_PATH_KEY ? SCAN_TEST_PATH : SCAN_TEST_TITLE, count, size)

#endif
