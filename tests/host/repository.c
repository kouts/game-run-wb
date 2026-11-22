#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <proto/dos.h>
#include "gameMetadata.h"
#include "repository.h"
#include "slavesList.h"
#include "strfuncs.h"

enum { ROOT = 1, READY, METADATA };
static LONG ioError;
static BOOL failNextDosAllocation;
static int readyLocks;

/* The root always encounters the unavailable drawer before the readable one. */
BPTR Lock(const char *path, LONG mode)
{
	assert(mode == SHARED_LOCK);
	if (!strcmp(path, "Repo"))
		return ROOT;
	if (!strcmp(path, "Repo/Ready"))
	{
		readyLocks++;
		return READY;
	}
	if (!strcmp(path, "Repo/Unavailable"))
	{
		ioError = ERROR_OBJECT_IN_USE;
		return 0;
	}
	if (!strcmp(path, "Repo/Ready/igame.data"))
	{
		FILE *file = fopen(path, "r");
		if (file)
		{
			fclose(file);
			return METADATA;
		}
	}
	ioError = ERROR_OBJECT_NOT_FOUND;
	return 0;
}

void UnLock(BPTR lock)
{
	assert(lock > 0 && lock <= METADATA);
}

LONG IoErr(void)
{
	return ioError;
}

void *AllocDosObject(ULONG type, void *tags)
{
	assert(type == DOS_FIB && !tags);
	if (failNextDosAllocation)
	{
		failNextDosAllocation = FALSE;
		return NULL;
	}
	return calloc(1, sizeof(struct FileInfoBlock));
}

void FreeDosObject(ULONG type, void *info)
{
	assert(type == DOS_FIB);
	free(info);
}

BOOL Examine(BPTR lock, struct FileInfoBlock *info)
{
	assert(lock == ROOT || lock == READY);
	strcpy(info->fib_FileName, lock == ROOT ? "Repo" : "Ready");
	info->fib_DirEntryType = ST_USERDIR;
	info->next = 0;
	return TRUE;
}

BOOL ExNext(BPTR lock, struct FileInfoBlock *info)
{
	if (info->next == 2)
	{
		ioError = ERROR_NO_MORE_ENTRIES;
		return FALSE;
	}
	if (lock == ROOT)
		strcpy(info->fib_FileName, info->next ? "Ready" : "Unavailable");
	else
		strcpy(info->fib_FileName, info->next ? "Game.slave" : "igame.data");
	info->fib_DirEntryType = lock == ROOT ? ST_USERDIR : ST_FILE;
	info->next++;
	return TRUE;
}

BOOL NameFromLock(BPTR lock, char *buffer, LONG size)
{
	return strlcpy(buffer, lock == ROOT ? "Repo" : "Repo/Ready", size) < size;
}

BOOL AddPart(char *path, const char *part, LONG size)
{
	size_t length = strlen(path);
	if (length + strlen(part) + 2 > (size_t)size)
		return FALSE;
	path[length++] = '/';
	strcpy(path + length, part);
	return TRUE;
}

const char *FilePart(const char *path)
{
	const char *name = strrchr(path, '/');
	return name ? name + 1 : path;
}

BOOL isNumeric(const char *text)
{
	for (; *text; text++)
		if (!isdigit((unsigned char)*text))
			return FALSE;
	return TRUE;
}

void add_spaces_to_string(const char *input, char *output, int size)
{
	/* This test drawer's name already needs no spacing adjustment. */
	assert(!strcmp(input, "Ready"));
	strlcpy(output, input, size);
}

static void writeSlave(unsigned int version, BOOL magic, unsigned int offset, const char *title)
{
	unsigned char header[72] = { 0 };
	memcpy(header + 36, magic ? "WHDLOADS" : "Invalid!", 8);
	header[44] = version >> 8;
	header[45] = version & 255;
	header[68] = offset >> 8;
	header[69] = offset & 255;
	FILE *file = fopen("Repo/Ready/Game.slave", "wb");
	assert(file);
	assert(fwrite(header, 1, sizeof(header), file) == sizeof(header));
	assert(fwrite(title, 1, strlen(title) + 1, file) == strlen(title) + 1);
	assert(fclose(file) == 0);
}

static void checkSlaveTitle(unsigned int version, BOOL magic, unsigned int offset,
	const char *stored, const char *expected)
{
	writeSlave(version, magic, offset, stored);
	const igame_settings settings = { 0 };
	assert(scanGameRepository("Repo/Ready", &settings, FALSE, NULL) == 0);
	const slavesList *game = getSlavesListHead();
	assert(game && !game->next && !strcmp(game->title, expected));
	emptySlavesList();
}

static void checkMetadataAndRetry(void)
{
	FILE *file = fopen("Repo/Ready/igame.data", "w");
	assert(file);
	assert(fputs("title=Metadata Title\r\ngenre=Platform\r\nchipset=ECS\r\n"
	             "year=abc\r\nplayers=2\r\nexe=invalid.slave\r\ntitle=", file) != EOF);
	for (int i = 0; i < 400; i++)
		assert(fputc('x', file) != EOF);
	assert(fputs("\n", file) != EOF && fclose(file) == 0);

	igame_settings settings = { .useIgameDataTitle = TRUE, .titles_from_dirs = TRUE };
	assert(scanGameRepository("Repo", &settings, FALSE, NULL) == ERROR_OBJECT_IN_USE);
	slavesList *game = getSlavesListHead();
	assert(game && !game->next && !strcmp(game->title, "Metadata Title"));
	assert(!strcmp(game->path, "Repo/Ready/Game.slave"));
	assert(!strcmp(game->genre, "Platform") && !strcmp(game->chipset, "ECS"));
	assert(game->year == 0 && game->players == 2);

	game->favourite = 1;
	game->times_played = 8;
	game->hidden = 1;
	game->last_played = 1;
	game->year = 1994;
	game->players = 3;
	strcpy(game->user_title, "Custom Title");
	strcpy(game->title, "Old Title");
	assert(scanGameRepository("Repo/Ready", &settings, FALSE, NULL) == 0);
	assert(getSlavesListHead() == game && !game->next);
	assert(!strcmp(game->title, "Metadata Title") && !strcmp(game->user_title, "Custom Title"));
	assert(game->favourite == 1 && game->times_played == 8 && game->hidden == 1);
	assert(game->last_played == 1 && game->year == 1994 && game->players == 3);

	settings.useIgameDataTitle = FALSE;
	assert(scanGameRepository("Repo/Ready", &settings, FALSE, NULL) == 0);
	assert(!strcmp(game->title, "Metadata Title"));
	assert(scanGameRepository("Repo/Ready", &settings, TRUE, NULL) == 0);
	assert(!strcmp(game->title, "Ready") && !game->next);
	emptySlavesList();
}

static void checkScanOutcomes(void)
{
	repos_list ready = { .repo = "Repo/Ready" };
	repos_list unavailable = { .repo = "Repo/Unavailable", .next = &ready };
	igame_settings settings = { .titles_from_dirs = TRUE, .lastScanSetup = 7 };

	struct RepositoryScanResult result = scanRepositories(&unavailable, NULL, &settings, TRUE);
	assert(result.error == ERROR_OBJECT_IN_USE && result.save == REPOSITORY_SAVE_WRITE);
	assert(settings.lastScanSetup == 7 && getSlavesListHead());
	emptySlavesList();

	readyLocks = 0;
	failNextDosAllocation = TRUE;
	repos_list following = { .repo = "Repo/Ready" };
	ready.next = &following;
	result = scanRepositories(&ready, NULL, &settings, TRUE);
	assert(result.error == ERROR_NO_FREE_STORE && result.save == REPOSITORY_SAVE_SKIP);
	assert(settings.lastScanSetup == 7 && !getSlavesListHead() && readyLocks == 1);

	result = scanRepositories(NULL, "Repo/Ready", &settings, FALSE);
	assert(result.error == 0 && result.save == REPOSITORY_SAVE_PROTECTED);
	assert(settings.lastScanSetup == nativeScanSetup(&settings) && getSlavesListHead());
	assert(!strcmp(getSlavesListHead()->title, "Ready"));
	settings.useIgameDataTitle = TRUE;
	result = scanRepositories(NULL, "Repo/Ready", &settings, TRUE);
	assert(result.error == 0 && result.save == REPOSITORY_SAVE_WRITE);
	assert(!strcmp(getSlavesListHead()->title, "Metadata Title"));
	emptySlavesList();
	settings.useIgameDataTitle = FALSE;
	assert(scanRepositories(NULL, "Repo/Ready", &settings, TRUE).error == 0);
	strcpy(getSlavesListHead()->title, "Edited");
	assert(scanRepositories(NULL, "Repo/Ready", &settings, TRUE).error == 0);
	assert(!strcmp(getSlavesListHead()->title, "Edited"));
	settings.no_smart_spaces = TRUE;
	assert(scanRepositories(NULL, "Repo/Ready", &settings, TRUE).error == 0);
	assert(!strcmp(getSlavesListHead()->title, "Ready"));
	emptySlavesList();
}

static void writeBoundaryLine(FILE *file, const char *key)
{
	assert(fputs(key, file) >= 0);
	for (size_t i = strlen(key); i < MAX_PATH_SIZE + 6; i++)
		assert(fputc('X', file) != EOF);
	assert(fputs("\r\n", file) >= 0);
}

static void checkSharedMetadata(void)
{
	FILE *file = fopen("shared.data", "wb");
	assert(file);
	assert(fputs("title=Early\r\ntitle=Later\r\nTitle=Wrong\r\ntitle=\r\nmissing\n"
		"exe=Tool\nexe=Other.SlAvE\nplayers=o9\nplayers=3\nplayers=4fail\n"
		"by=Early Publisher\r\nby=Good Publisher\r\nby=\r\nlemon=123\nlemon=oops\n"
		"hol=1234567890123456\nhol=42\nPouet=1\n", file) >= 0);
	writeBoundaryLine(file, "title=");
	writeBoundaryLine(file, "by=");
	assert(fputs("pouet=27", file) >= 0 && fclose(file) == 0);

	slavesList game = {0};
	struct GameInfoMetadata info = {0};
	readGameScanMetadata("shared.data", &game);
	readGameInfoMetadata("shared.data", &info);
	assert(strlen(game.title) == sizeof(game.title) - 1 && game.title[0] == 'X');
	assert(!strcmp(game.path, "Tool") && game.players == 3);
	assert(!strcmp(info.publisher, "Good Publisher"));
	assert(!strcmp(info.linkIds[0], "123") && !strcmp(info.linkIds[1], "42") &&
		!strcmp(info.linkIds[2], "27"));
}

int main(void)
{
	checkSlaveTitle(9, TRUE, 40, "Old header", "Ready");
	checkSlaveTitle(10, FALSE, 40, "Wrong magic", "Ready");
	checkSlaveTitle(10, TRUE, 2048, "Past EOF", "Ready");
	checkSlaveTitle(10, TRUE, 40, "NUL title", "NUL title");
	checkSlaveTitle(10, TRUE, 40, "LF title\nIgnored", "LF title");
	char longTitle[201], expected[MAX_SLAVE_TITLE_SIZE];
	memset(longTitle, 'X', sizeof(longTitle) - 1);
	longTitle[sizeof(longTitle) - 1] = '\0';
	strlcpy(expected, longTitle, sizeof(expected));
	checkSlaveTitle(10, TRUE, 40, longTitle, expected);
	checkMetadataAndRetry();
	checkScanOutcomes();
	checkSharedMetadata();
	puts("PASS: repository error recovery, scan options, metadata, and WHDLoad title parsing");
	return 0;
}
