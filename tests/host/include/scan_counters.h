#ifndef TEST_SCAN_COUNTERS_H
#define TEST_SCAN_COUNTERS_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int scanCountedStrcmp(const char *, const char *);
void *scanTestCalloc(size_t, size_t);
void *scanTestMalloc(size_t);
FILE *scanTestOpenFile(const char *, const char *);

enum ScanTestAllocation { SCAN_TEST_GAME, SCAN_TEST_DRAWER };
void scanTestSetAllocFailure(enum ScanTestAllocation, unsigned int, unsigned int);
int scanTestFailAlloc(enum ScanTestAllocation);

#undef strcmp
#define strcmp(left, right) scanCountedStrcmp(left, right)
#define calloc(count, size) scanTestCalloc(count, size)
#define malloc(size) scanTestMalloc(size)
#define fopen(path, mode) scanTestOpenFile(path, mode)
extern uint64_t scanTitleVisits;
#define SCAN_TITLE_VISIT() (scanTitleVisits++)

#endif
