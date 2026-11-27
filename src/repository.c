/* Shared repository scanning for the MUI and ReAction frontends. */

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <proto/dos.h>

#include "gameMetadata.h"
#include "repository.h"
#include "repositoryDraft.h"
#include "libraryGames.h"
#include "strfuncs.h"

enum { SCAN_BUCKETS = 512, SCAN_ENTRIES_PER_PAGE = 64 };
enum ScanKey { SCAN_PATH_KEY, SCAN_TITLE_KEY, SCAN_KEYS };

#ifndef SCAN_INDEX_CALLOC
#define SCAN_INDEX_CALLOC(key, count, size) calloc(count, size)
#endif
enum { METADATA_PREFIX_ENTRIES = 4 };

struct ScanDirEntry
{
	char name[sizeof(((struct FileInfoBlock *)0)->fib_FileName)];
	LONG type;
};

struct ScanPrefix
{
	struct ScanDirEntry entries[METADATA_PREFIX_ENTRIES];
	BOOL inUse;
};

struct ScanEntry
{
	struct GameRecord *game;
	uint32_t hash;
	struct ScanEntry *next;
};

struct ScanPage
{
	struct ScanPage *next;
	unsigned int used;
	struct ScanEntry entries[SCAN_ENTRIES_PER_PAGE];
};

struct ScanTable
{
	struct ScanEntry **buckets;
	struct ScanPage *page;
};

struct ScanIndex
{
	struct ScanTable tables[SCAN_KEYS];
};

static uint32_t scanKeyHash(const char *key)
{
	uint32_t hash = 5381;
	for (; *key; key++)
		hash = ((hash << 5) + hash) ^ (unsigned char)*key;
	return hash;
}

static void freeScanTable(struct ScanTable *table)
{
	while (table->page)
	{
		struct ScanPage *page = table->page;
		table->page = page->next;
		free(page);
	}
	free(table->buckets);
	table->buckets = NULL;
}

static void freeScanIndex(struct ScanIndex *index)
{
	freeScanTable(&index->tables[SCAN_PATH_KEY]);
	freeScanTable(&index->tables[SCAN_TITLE_KEY]);
}

static struct GameRecord *findScanGame(const struct ScanIndex *index, char *path, uint32_t hash)
{
	const struct ScanTable *paths = &index->tables[SCAN_PATH_KEY];
	if (!paths->buckets)
		return gameLibraryFindPath(&liveGameLibrary, path);
	for (const struct ScanEntry *entry = paths->buckets[hash % SCAN_BUCKETS]; entry; entry = entry->next)
		if (entry->hash == hash && !strncmp(entry->game->path, path, GAME_PATH_CAPACITY))
			return entry->game;
	return NULL;
}

static void rememberScanGame(struct ScanIndex *index, enum ScanKey key, struct GameRecord *game, uint32_t hash)
{
	struct ScanTable *table = &index->tables[key];
	if (!table->buckets)
		return;
	if (!table->page || table->page->used == SCAN_ENTRIES_PER_PAGE)
	{
		struct ScanPage *page = SCAN_INDEX_CALLOC(key, 1, sizeof(*page));
		if (!page)
		{
			freeScanTable(table);
			return;
		}
		page->next = table->page;
		table->page = page;
	}
	struct ScanEntry **bucket = &table->buckets[hash % SCAN_BUCKETS];
	struct ScanEntry *entry = &table->page->entries[table->page->used++];
	*entry = (struct ScanEntry){ game, hash, *bucket };
	*bucket = entry;
}

static void registerScanTitle(struct ScanIndex *index, struct GameRecord *game, BOOL countInstances)
{
	const struct ScanTable *titles = &index->tables[SCAN_TITLE_KEY];
	if (!titles->buckets)
	{
		if (countInstances)
			gameLibraryAssignInstance(&liveGameLibrary, game);
		return;
	}

	uint32_t hash = scanKeyHash(game->title);
	if (countInstances)
	{
		/* The path lookup already missed, so every matching row contributes. */
		game->instance = 0;
		for (const struct ScanEntry *entry = titles->buckets[hash % SCAN_BUCKETS]; entry; entry = entry->next)
			if (entry->hash == hash && !strncmp(entry->game->title, game->title, GAME_TITLE_CAPACITY))
				game->instance++;
	}
	rememberScanGame(index, SCAN_TITLE_KEY, game, hash);
}

static struct ScanEntry **findScanTitleLink(const struct ScanTable *titles, const struct GameRecord *game)
{
	if (!titles->buckets)
		return NULL;
	uint32_t hash = scanKeyHash(game->title);
	struct ScanEntry **link = &titles->buckets[hash % SCAN_BUCKETS];
	while (*link && (*link)->game != game)
		link = &(*link)->next;
	return *link ? link : NULL;
}

static void refreshScanTitle(struct ScanTable *titles, struct ScanEntry **oldLink)
{
	if (!oldLink)
		return;
	struct ScanEntry *entry = *oldLink;
	uint32_t hash = scanKeyHash(entry->game->title);
	unsigned int bucket = hash % SCAN_BUCKETS;
	if (bucket != entry->hash % SCAN_BUCKETS)
	{
		*oldLink = entry->next;
		entry->next = titles->buckets[bucket];
		titles->buckets[bucket] = entry;
	}
	entry->hash = hash;
}

static void initScanPaths(struct ScanIndex *index)
{
	struct ScanTable *paths = &index->tables[SCAN_PATH_KEY];
	paths->buckets = SCAN_INDEX_CALLOC(SCAN_PATH_KEY, SCAN_BUCKETS, sizeof(*paths->buckets));
	for (struct GameRecord *game = liveGameLibrary.first; paths->buckets && game; game = game->next)
	{
		/* A duplicate saved path resolves to the first row, including deleted rows. */
		uint32_t hash = scanKeyHash(game->path);
		if (!findScanGame(index, game->path, hash))
			rememberScanGame(index, SCAN_PATH_KEY, game, hash);
	}
}

static void initScanTitles(struct ScanIndex *index)
{
	struct ScanTable *titles = &index->tables[SCAN_TITLE_KEY];
	titles->buckets = SCAN_INDEX_CALLOC(SCAN_TITLE_KEY, SCAN_BUCKETS, sizeof(*titles->buckets));
	for (struct GameRecord *game = liveGameLibrary.first; titles->buckets && game; game = game->next)
		rememberScanGame(index, SCAN_TITLE_KEY, game, scanKeyHash(game->title));
}

static void initScanIndex(struct ScanIndex *index)
{
	initScanPaths(index);
	initScanTitles(index);
}

static struct GameRecord *allocScanGame(struct ScanIndex *index)
{
	struct GameRecord *game = calloc(1, sizeof(*game));
	if (!game)
	{
		/* Required scan allocations can use the optional tables' memory. */
		freeScanIndex(index);
		game = calloc(1, sizeof(*game));
	}
	return game;
}

BOOL isSlaveFile(const char *path)
{
	const char *extension = strrchr(path, '.');
	return extension && findTextIgnoringCase(extension, ".slave") == extension &&
		strlen(extension) == sizeof(".slave") - 1;
}

/* WHDLoad's name offset is big-endian and relative to the slave header. */
static BOOL readSlaveTitle(const char *path, char *title)
{
	enum { HEADER_OFFSET = 32, NAME_OFFSET = 36, VERSION_OFFSET = 12 };
	unsigned char header[NAME_OFFSET + 2];
	FILE *file = fopen(path, "rb");
	if (!file)
		return FALSE;

	BOOL success = FALSE;
	if (!fseek(file, HEADER_OFFSET, SEEK_SET) &&
	    fread(header, 1, sizeof(header), file) == sizeof(header) &&
	    !memcmp(header + 4, "WHDLOADS", 8) &&
	    ((header[VERSION_OFFSET] << 8) | header[VERSION_OFFSET + 1]) >= 10)
	{
		unsigned int offset = (header[NAME_OFFSET] << 8) | header[NAME_OFFSET + 1];
		if (offset >= sizeof(header) && !fseek(file, HEADER_OFFSET + offset, SEEK_SET))
		{
			size_t length = 0;
			int ch;
			while (length < GAME_TITLE_CAPACITY - 1 &&
			       (ch = fgetc(file)) != EOF && ch != '\0' && ch != '\n' && ch != '\r')
				title[length++] = ch;
			title[length] = '\0';
			success = length != 0;
		}
	}

	fclose(file);
	return success;
}

static void makeTitle(struct GameRecord *game, char *drawerName, const struct NativeScanPreferences *settings)
{
	if (!settings->drawerTitles && readSlaveTitle(game->path, game->title))
		return;

	if (settings->literalSpacing || !drawerName[0])
		strlcpy(game->title, drawerName[0] ? drawerName : FilePart(game->path), sizeof(game->title));
	else
		formatDirectoryTitle(game->title, sizeof(game->title), drawerName);
	game->title[sizeof(game->title) - 1] = '\0';
}

static BOOL makePath(char *result, const char *drawer, const char *name)
{
	return strlcpy(result, drawer, GAME_PATH_CAPACITY) < GAME_PATH_CAPACITY &&
		AddPart(result, name, GAME_PATH_CAPACITY);
}

static void retitleRegisteredGame(struct ScanIndex *index, struct GameRecord *game, const struct GameRecord *metadata,
	char *drawerName, const struct NativeScanPreferences *settings)
{
	struct ScanTable *titles = &index->tables[SCAN_TITLE_KEY];
	struct ScanEntry **oldLink = findScanTitleLink(titles, game);
	if (metadata)
	{
		strlcpy(game->title, metadata->title, sizeof(game->title));
		if (!game->title[0])
			makeTitle(game, drawerName, settings);
		if (metadata->genre[0])
			strlcpy(game->genre, metadata->genre, sizeof(game->genre));
		if (metadata->chipset[0])
			strlcpy(game->chipset, metadata->chipset, sizeof(game->chipset));
	}
	else
		makeTitle(game, drawerName, settings);
	refreshScanTitle(titles, oldLink);
}

static void appendRegisteredGame(struct ScanIndex *index, struct GameRecord *game, uint32_t pathHash, BOOL countInstances)
{
	registerScanTitle(index, game, countInstances);
	gameLibraryAppend(&liveGameLibrary, game);
	rememberScanGame(index, SCAN_PATH_KEY, game, pathHash);
}

static LONG registerGame(struct ScanIndex *index, char *path, char *drawerName, const struct GameRecord *metadata,
	const struct NativeScanPreferences *settings, BOOL refreshTitles)
{
	uint32_t pathHash = scanKeyHash(path);
	struct GameRecord *game = findScanGame(index, path, pathHash);
	if (game)
	{
		if (isSlaveFile(path) && (metadata || (!settings->metadataTitles && refreshTitles)))
			retitleRegisteredGame(index, game, metadata, drawerName, settings);
		return 0;
	}

	game = allocScanGame(index);
	if (!game)
		return ERROR_NO_FREE_STORE;

	if (metadata)
		*game = *metadata;
	strlcpy(game->path, path, sizeof(game->path));
	if (!game->title[0])
	{
		if (isSlaveFile(path))
			makeTitle(game, drawerName, settings);
		else
			strlcpy(game->title, FilePart(path), sizeof(game->title));
	}
	if (!game->genre[0])
		strlcpy(game->genre, "Unknown", sizeof(game->genre));
	appendRegisteredGame(index, game, pathHash, isSlaveFile(path));
	return 0;
}

/* Keep the FIB at the last ExNext position while the prefix is replayed. */
static BOOL prefetchMetadataEntries(BPTR lock, struct FileInfoBlock *info, struct ScanDirEntry *prefix,
	unsigned int *count, LONG *listingError)
{
	while (*count < METADATA_PREFIX_ENTRIES)
	{
		if (!ExNext(lock, info))
		{
			*listingError = IoErr();
			return TRUE;
		}
		struct ScanDirEntry *entry = &prefix[(*count)++];
		strcpy(entry->name, info->fib_FileName);
		entry->type = info->fib_DirEntryType;
		if (strlen(entry->name) == sizeof(GAME_METADATA_FILE) - 1 &&
		    findTextIgnoringCase(entry->name, GAME_METADATA_FILE) == entry->name)
			break;
	}
	return FALSE;
}

static void releaseScanPrefix(struct ScanPrefix **prefix)
{
	(*prefix)->inUse = FALSE;
	*prefix = NULL;
}

static BPTR lockScanChild(BPTR parent, const char *name, const char *path)
{
	if (!name[0] || strchr(name, ':') || strchr(name, '/'))
		return Lock(path, SHARED_LOCK);

	BPTR previous = CurrentDir(parent);
	BPTR child = Lock(name, SHARED_LOCK);
	LONG error = child ? 0 : IoErr();
	CurrentDir(previous);
	if (child)
		return child;

	/* Some handlers may require the qualified path. Its error is authoritative. */
	SetIoErr(error);
	return Lock(path, SHARED_LOCK);
}

static LONG scanDrawer(struct ScanIndex *index, struct ScanPrefix *scratch, BPTR lock, const char *childPath,
	const struct NativeScanPreferences *settings, BOOL refreshTitles, const struct RepositoryScanProgress *progress)
{
	struct FileInfoBlock *info = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
	if (!info)
	{
		freeScanIndex(index);
		info = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
	}
	if (!info)
		return ERROR_NO_FREE_STORE;

	struct {
		char drawer[GAME_PATH_CAPACITY];
		char path[GAME_PATH_CAPACITY];
		char drawerName[GAME_TITLE_CAPACITY];
	} *names = malloc(sizeof(*names));
	if (!names)
	{
		freeScanIndex(index);
		names = malloc(sizeof(*names));
	}
	if (!names)
	{
		FreeDosObject(DOS_FIB, info);
		return ERROR_NO_FREE_STORE;
	}

	LONG error = 0;
	struct GameRecord *metadata = NULL;
	struct ScanPrefix *prefix = NULL;
	unsigned int prefixCount = 0, prefixIndex = 0;
	BOOL listingEnded = FALSE;
	LONG listingError = 0;
	if (!Examine(lock, info))
		error = IoErr();
	else if (childPath && info->fib_DirEntryType == ST_USERDIR &&
		!strcmp(FilePart(childPath), info->fib_FileName))
	{
		/* The path used for Lock already joins the canonical parent and the stored name. */
		strcpy(names->drawer, childPath);
	}
	else if (!NameFromLock(lock, names->drawer, sizeof(names->drawer)))
		error = IoErr();
	if (!error && info->fib_DirEntryType <= 0)
		error = ERROR_OBJECT_WRONG_TYPE;

	if (!error)
	{
		strlcpy(names->drawerName, info->fib_FileName, sizeof(names->drawerName));
		BOOL probeMetadata = settings->metadataTitles &&
			makePath(names->path, names->drawer, GAME_METADATA_FILE);
		if (probeMetadata && scratch && !scratch->inUse)
		{
			prefix = scratch;
			prefix->inUse = TRUE;
			listingEnded = prefetchMetadataEntries(lock, info, prefix->entries, &prefixCount, &listingError);
			/* A partial or failed listing cannot prove that the name is absent. */
			probeMetadata = !listingEnded || listingError != ERROR_NO_MORE_ENTRIES;
		}
		if (probeMetadata)
		{
			BPTR metadataLock = Lock(names->path, SHARED_LOCK);
			if (metadataLock)
			{
				UnLock(metadataLock);
				metadata = allocScanGame(index);
				if (!metadata)
					error = ERROR_NO_FREE_STORE;
				else
					readGameScanMetadata(names->path, metadata);
			}
		}
	}

	if (error)
		goto cleanup;

	if (progress)
	{
		LONG dosError = IoErr();
		progress->drawer(progress->context, names->drawerName[0] ? names->drawerName : names->drawer);
		SetIoErr(dosError);
	}
	for (;;)
	{
		const char *entryName;
		LONG entryType;
		if (prefixIndex < prefixCount)
		{
			const struct ScanDirEntry *entry = &prefix->entries[prefixIndex++];
			entryName = entry->name;
			entryType = entry->type;
		}
		else
		{
			if (listingEnded)
				break;
			if (!ExNext(lock, info))
			{
				listingError = IoErr();
				break;
			}
			entryName = info->fib_FileName;
			entryType = info->fib_DirEntryType;
		}

		LONG entryError = 0;
		if (entryType == ST_USERDIR && strcmp(entryName, "data") && strcmp(entryName, "Data"))
		{
			if (!makePath(names->path, names->drawer, entryName))
				entryError = ERROR_LINE_TOO_LONG;
			else
			{
				/* The child can reuse the final slot once its path is copied. */
				if (prefix && prefixIndex == prefixCount)
					releaseScanPrefix(&prefix);
				BPTR child = lockScanChild(lock, entryName, names->path);
				if (child)
				{
					entryError = scanDrawer(index, scratch, child, names->path, settings, refreshTitles, progress);
					UnLock(child);
				}
				else
					entryError = IoErr();
			}
		}
		else if (entryType < 0 && isSlaveFile(entryName))
		{
			if (makePath(names->path, names->drawer, entryName))
				entryError = registerGame(index, names->path, names->drawerName, metadata, settings, refreshTitles);
			else
				entryError = ERROR_LINE_TOO_LONG;
		}
		else if (metadata && metadata->path[0] && !strcmp(entryName, GAME_METADATA_FILE))
		{
			if (makePath(names->path, names->drawer, metadata->path))
			{
				BPTR executable = Lock(names->path, SHARED_LOCK);
				if (executable)
				{
					UnLock(executable);
					entryError = registerGame(index, names->path, names->drawerName, metadata, settings, refreshTitles);
				}
			}
		}
		if (entryError == ERROR_NO_FREE_STORE)
		{
			error = entryError;
			goto cleanup;
		}
		if (!error)
			error = entryError;
		if (prefix && prefixIndex == prefixCount)
			releaseScanPrefix(&prefix);
	}

	if (!error && listingError != ERROR_NO_MORE_ENTRIES)
		error = listingError;
cleanup:
	if (prefix)
		releaseScanPrefix(&prefix);
	free(metadata);
	free(names);
	FreeDosObject(DOS_FIB, info);
	return error;
}

static LONG repositoryDiskType(BPTR lock)
{
	/* Info needs four-byte alignment even when the 68k stack is only word-aligned. */
	union {
		struct InfoData direct;
		struct { unsigned short pad; struct InfoData data; } shifted;
	} storage;
	struct InfoData *info = &storage.direct;
	if ((uintptr_t)info & 3)
		info = &storage.shifted.data;
	if ((uintptr_t)info & 3)
		return 0;
	return Info(lock, info) ? info->id_DiskType : 0;
}

static LONG scanRepository(struct ScanIndex *index, const char *path, const struct NativeScanPreferences *settings,
	BOOL refreshTitles, const struct RepositoryScanProgress *progress)
{
	BPTR lock = Lock(path, SHARED_LOCK);
	if (!lock)
		return IoErr();

	LONG diskType = settings->metadataTitles ? repositoryDiskType(lock) : 0;
	struct ScanPrefix scratch;
	scratch.inUse = FALSE;
	struct ScanPrefix *prefix = (diskType == ID_INTER_FFS_DISK || diskType == ID_LONG_FFS_DISK) ? &scratch : NULL;
	LONG error = scanDrawer(index, prefix, lock, NULL, settings, refreshTitles, progress);
	UnLock(lock);
	return error;
}

struct RepositoryScanResult scanRepositories(const struct RepositoryDirectory *repositories, const char *drawer,
	struct NativeSettings *settings, const struct RepositoryScanProgress *progress)
{
	struct ScanIndex index = {0};
	initScanIndex(&index);
	int setup = nativeScanSetup(settings);
	BOOL refreshTitles = settings->scan.lastTitleMode != setup;
	LONG firstError = 0;
	if (repositories)
	{
		for (const struct RepositoryDirectory *repo = repositories; repo; repo = repo->next)
		{
			LONG error = scanRepository(&index, repo->path, &settings->scan, refreshTitles, progress);
			if (error == ERROR_NO_FREE_STORE)
			{
				firstError = error;
				break;
			}
			if (!firstError)
				firstError = error;
		}
	}
	else
		firstError = scanRepository(&index, drawer, &settings->scan, refreshTitles, progress);
	freeScanIndex(&index);

	if (!firstError)
		settings->scan.lastTitleMode = setup;
	return (struct RepositoryScanResult) {
		.error = firstError,
		.save = firstError == ERROR_NO_FREE_STORE ? REPOSITORY_SAVE_SKIP : REPOSITORY_SAVE_REQUEST,
	};
}
