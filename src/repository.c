/* Traverse saved drawers and reconcile game membership. */

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <proto/dos.h>

#include "asciiText.h"
#include "repository.h"
#include "repositoryDraft.h"
#include "libraryGames.h"
#include "textUtilities.h"

enum { SCAN_BUCKETS = 512, SCAN_ENTRIES_PER_PAGE = 64 };
enum ScanKey { SCAN_PATH_KEY, SCAN_TITLE_KEY, SCAN_KEYS };

#ifndef SCAN_INDEX_CALLOC
#define SCAN_INDEX_CALLOC(key, count, size) calloc(count, size)
#endif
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
	BOOL retargeted, rootOpened;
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

#ifndef SCAN_TITLE_VISIT
#define SCAN_TITLE_VISIT()
#endif

/* Count earlier same-title rows with instances from low to high, and report their highest instance. */
static int countScanTitle(const struct ScanIndex *index, const struct GameRecord *game, uint32_t hash,
	int low, int high, int *highest)
{
	const struct ScanTable *titles = &index->tables[SCAN_TITLE_KEY];
	int count = 0;
	if (!titles->buckets)
	{
		for (const struct GameRecord *other = liveGameLibrary.first; other != game; other = other->next)
		{
			SCAN_TITLE_VISIT();
			if (other->instance >= low && other->instance <= high && other->title[0] == game->title[0] &&
				!strncmp(other->title, game->title, GAME_TITLE_CAPACITY) &&
				strncmp(other->path, game->path, GAME_PATH_CAPACITY))
			{
				count++;
				if (other->instance > *highest)
					*highest = other->instance;
			}
		}
		return count;
	}
	/* Only saved rows and earlier additions are in the table. */
	for (const struct ScanEntry *entry = titles->buckets[hash % SCAN_BUCKETS]; entry; entry = entry->next)
	{
		SCAN_TITLE_VISIT();
		if (entry->game->instance >= low && entry->game->instance <= high && entry->hash == hash &&
			!strncmp(entry->game->title, game->title, GAME_TITLE_CAPACITY))
		{
			count++;
			if (entry->game->instance > *highest)
				*highest = entry->game->instance;
		}
	}
	return count;
}

static void registerScanTitle(struct ScanIndex *index, struct GameRecord *game)
{
	uint32_t hash = scanKeyHash(game->title);
	int highest = INT_MIN;
	int instance = countScanTitle(index, game, hash, INT_MIN, INT_MAX, &highest);
	/*
	 * Forgotten rows can leave the count in use. The count's matching rows fill
	 * fewer than all slots from the count to twice the count, so halve that
	 * range, testing the count itself first. Memory keeps the count far below
	 * INT_MAX / 2.
	 */
	if (highest >= instance)
		for (int high = 2 * instance, middle = instance; instance < high; middle = instance + (high - instance) / 2)
		{
			if (countScanTitle(index, game, hash, instance, middle, &highest) <= middle - instance)
				high = middle;
			else
				instance = middle + 1;
		}
	game->instance = instance;
	rememberScanGame(index, SCAN_TITLE_KEY, game, hash);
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

static void registerScanTitles(struct ScanIndex *index, struct GameRecord *firstNew)
{
	if (!firstNew)
		return;

	struct ScanTable *titles = &index->tables[SCAN_TITLE_KEY];
	titles->buckets = SCAN_INDEX_CALLOC(SCAN_TITLE_KEY, SCAN_BUCKETS, sizeof(*titles->buckets));
	for (struct GameRecord *game = liveGameLibrary.first; titles->buckets && game != firstNew; game = game->next)
		rememberScanGame(index, SCAN_TITLE_KEY, game, scanKeyHash(game->title));
	for (struct GameRecord *game = firstNew; game; game = game->next)
		registerScanTitle(index, game);
}

static struct GameRecord *allocScanGame(struct ScanIndex *index)
{
	struct GameRecord *game = newGameRecord();
	if (!game)
	{
		/* Required scan allocations can use the optional tables' memory. */
		freeScanIndex(index);
		game = newGameRecord();
	}
	return game;
}

BOOL isSlaveFile(const char *path)
{
	const char *extension = strrchr(path, '.');
	return extension && equalTextIgnoringCase(extension, ".slave");
}

static BOOL makePath(char *result, const char *drawer, const char *name)
{
	return copyText(result, drawer, GAME_PATH_CAPACITY) < GAME_PATH_CAPACITY &&
		AddPart(result, name, GAME_PATH_CAPACITY);
}

/* Read ws_name from the usual single-hunk slave header. */
static BOOL readSlaveTitle(const char *path, char *title)
{
	enum { HEADER_OFFSET = 32, VERSION_OFFSET = 12, NAME_OFFSET = 36, HEADER_SIZE = NAME_OFFSET + 2 };
	unsigned char bytes[GAME_TITLE_CAPACITY];
	LONG length = 0;
	BPTR file = Open(path, MODE_OLDFILE);
	if (!file)
		return FALSE;
	if (Seek(file, HEADER_OFFSET, OFFSET_BEGINNING) >= 0 &&
		Read(file, bytes, HEADER_SIZE) == HEADER_SIZE &&
		!memcmp(bytes + 4, "WHDLOADS", 8) &&
		((bytes[VERSION_OFFSET] << 8) | bytes[VERSION_OFFSET + 1]) >= 10)
	{
		unsigned int offset = (bytes[NAME_OFFSET] << 8) | bytes[NAME_OFFSET + 1];
		if (offset >= HEADER_SIZE && Seek(file, HEADER_OFFSET + offset, OFFSET_BEGINNING) >= 0)
			length = Read(file, bytes, sizeof(bytes));
	}
	if (!Close(file) || length <= 0 || length > (LONG)sizeof(bytes))
		return FALSE;

	BOOL visible = FALSE;
	for (LONG i = 0; i < length; i++)
	{
		unsigned char byte = bytes[i];
		if (!byte)
		{
			if (visible)
				memcpy(title, bytes, i + 1);
			return visible;
		}
		if (byte < ' ' || (byte >= 0x7f && byte < 0xa0))
			break;
		if (byte != ' ' && byte != 0xa0)
			visible = TRUE;
	}
	return FALSE;
}

struct DrawerSlave
{
	struct GameRecord *game;
	BOOL added;
};

struct DrawerSlaves
{
	struct DrawerSlave local[2], *items;
	size_t count, capacity;
};

static void rememberDrawerSlave(struct DrawerSlaves *slaves, struct DrawerSlave slave)
{
	if (!slaves->capacity)
		return;
	if (slaves->count == slaves->capacity)
	{
		struct DrawerSlave *items = NULL;
		size_t capacity = slaves->capacity;
		if (capacity <= SIZE_MAX / 2 / sizeof(*items))
		{
			capacity *= 2;
			items = realloc(slaves->items == slaves->local ? NULL : slaves->items, capacity * sizeof(*items));
		}
		if (!items)
		{
			/* Keep the drawer titles if we cannot compare the whole group. */
			if (slaves->items != slaves->local)
				free(slaves->items);
			slaves->items = slaves->local;
			slaves->count = slaves->capacity = 0;
			return;
		}
		if (slaves->items == slaves->local)
			memcpy(items, slaves->local, sizeof(slaves->local));
		slaves->items = items;
		slaves->capacity = capacity;
	}
	slaves->items[slaves->count++] = slave;
}

/* Sift a title down a binary max-heap. Only this drawer's work array moves. */
static void siftDrawerTitle(struct DrawerSlave *items, size_t count, size_t root)
{
	struct DrawerSlave value = items[root];
	while (root < count / 2)
	{
		size_t child = root * 2 + 1;
		if (child + 1 < count && strcmp(items[child].game->title, items[child + 1].game->title) < 0)
			child++;
		if (strcmp(value.game->title, items[child].game->title) >= 0)
			break;
		items[root] = items[child];
		root = child;
	}
	items[root] = value;
}

static void sortDrawerTitles(struct DrawerSlave *items, size_t count)
{
	for (size_t root = count / 2; root; root--)
		siftDrawerTitle(items, count, root - 1);
	while (count > 1)
	{
		struct DrawerSlave greatest = items[0];
		items[0] = items[--count];
		items[count] = greatest;
		siftDrawerTitle(items, count, 0);
	}
}

static void useSlaveStem(struct GameRecord *game, const char *drawerTitle)
{
	const char *file = FilePart(game->path);
	size_t length = strlen(file) - (sizeof(".slave") - 1);
	char stem[GAME_TITLE_CAPACITY];
	if (length >= sizeof(stem))
		length = sizeof(stem) - 1;
	memcpy(stem, file, length);
	stem[length] = '\0';
	const char *visible = stem;
	while (isAsciiSpace((unsigned char)*visible))
		visible++;
	if (*visible)
		formatDirectoryTitle(game->title, sizeof(game->title), visible);
	else
		strcpy(game->title, drawerTitle);
}

__attribute__((noinline))
static void resolveDrawerTitles(struct DrawerSlaves *slaves)
{
	size_t count = slaves->count;
	if (count < 2)
		return;
	struct DrawerSlave *items = slaves->items;
	/* Every new row has the drawer title. Saved rows keep and reserve their titles. */
	struct GameRecord *firstNew = NULL;
	for (size_t i = 0; i < count && !firstNew; i++)
		if (items[i].added)
			firstNew = items[i].game;
	if (!firstNew)
		return;

	BOOL collision = FALSE;
	for (size_t i = 0; i < count && !collision; i++)
		collision = items[i].game != firstNew && !strcmp(items[i].game->title, firstNew->title);
	if (!collision)
		return;

	char drawerTitle[GAME_TITLE_CAPACITY];
	strcpy(drawerTitle, firstNew->title);
	LONG dosError = IoErr();
	for (size_t i = 0; i < count; i++)
		if (items[i].added && !readSlaveTitle(items[i].game->path, items[i].game->title))
			items[i].game->title[0] = '\0';
	SetIoErr(dosError);

	/* Decide which embedded names are unique before assigning any fallback titles. */
	sortDrawerTitles(items, count);
	for (size_t i = 0; i < count;)
	{
		size_t end = i + 1;
		const char *title = items[i].game->title;
		while (end < count && !strcmp(title, items[end].game->title))
			end++;
		if (!*title || end != i + 1)
			for (size_t member = i; member < end; member++)
				if (items[member].added)
					useSlaveStem(items[member].game, drawerTitle);
		i = end;
	}
}

static LONG registerGame(struct ScanIndex *index, char *path, const char *drawerName, ULONG *added,
	struct DrawerSlave *slave)
{
	uint32_t pathHash = scanKeyHash(path);
	struct GameRecord *existing = findScanGame(index, path, pathHash);
	if (existing)
	{
		*slave = (struct DrawerSlave){ existing, FALSE };
		if (existing->deleted == GAME_SCAN_UNSEEN)
			existing->deleted = index->retargeted ? GAME_SCAN_RETARGET_SEEN : GAME_SCANNED;
		return 0;
	}

	struct GameRecord *game = allocScanGame(index);
	if (!game)
		return ERROR_NO_FREE_STORE;

	copyText(game->path, path, sizeof(game->path));
	if (drawerName[0])
		formatDirectoryTitle(game->title, sizeof(game->title), drawerName);
	else
		copyText(game->title, FilePart(path), sizeof(game->title));
	copyText(game->genre, "Unknown", sizeof(game->genre));
	gameLibraryAppend(&liveGameLibrary, game);
	++*added;
	rememberScanGame(index, SCAN_PATH_KEY, game, pathHash);
	*slave = (struct DrawerSlave){ game, TRUE };
	return 0;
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

static LONG scanDrawer(struct ScanIndex *index, BPTR lock, const char *childPath, BOOL canonical,
	const struct RepositoryScanProgress *progress, ULONG *added)
{
	struct FileInfoBlock *info = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
	if (!info)
	{
		freeScanIndex(index);
		info = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
	}
	if (!info)
		return ERROR_NO_FREE_STORE;

	LONG error = 0;
	if (!Examine(lock, info))
		error = IoErr();
	else if (info->fib_DirEntryType <= 0)
		error = ERROR_OBJECT_WRONG_TYPE;
	if (error)
	{
		FreeDosObject(DOS_FIB, info);
		return error;
	}
	if (canonical)
		index->rootOpened = TRUE;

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

	if (canonical || (info->fib_DirEntryType == ST_USERDIR &&
		!strcmp(FilePart(childPath), info->fib_FileName)))
	{
		/* The path used for Lock already joins the canonical parent and the stored name. */
		strcpy(names->drawer, childPath);
	}
	else if (!NameFromLock(lock, names->drawer, sizeof(names->drawer)))
	{
		error = IoErr();
		goto cleanup;
	}

	copyText(names->drawerName, info->fib_FileName, sizeof(names->drawerName));

	struct DrawerSlaves slaves = { .capacity = 2 };
	slaves.items = slaves.local;
	if (progress)
	{
		LONG dosError = IoErr();
		progress->drawer(progress->context, names->drawerName[0] ? names->drawerName : names->drawer);
		SetIoErr(dosError);
	}
	while (ExNext(lock, info))
	{
		const char *entryName = info->fib_FileName;
		LONG entryType = info->fib_DirEntryType;

		LONG entryError = 0;
		if (entryType == ST_USERDIR && strcmp(entryName, "data") && strcmp(entryName, "Data"))
		{
			if (!makePath(names->path, names->drawer, entryName))
				entryError = ERROR_LINE_TOO_LONG;
			else
			{
				BPTR child = lockScanChild(lock, entryName, names->path);
				if (child)
				{
					entryError = scanDrawer(index, child, names->path, FALSE, progress, added);
					UnLock(child);
				}
				else
					entryError = IoErr();
			}
		}
		else if (entryType < 0 && isSlaveFile(entryName))
		{
			if (makePath(names->path, names->drawer, entryName))
			{
				struct DrawerSlave slave;
				entryError = registerGame(index, names->path, names->drawerName, added, &slave);
				if (!entryError && names->drawerName[0])
					rememberDrawerSlave(&slaves, slave);
			}
			else
				entryError = ERROR_LINE_TOO_LONG;
		}
		if (entryError == ERROR_NO_FREE_STORE)
		{
			error = entryError;
			break;
		}
		if (!error)
			error = entryError;
	}

	if (!error && IoErr() != ERROR_NO_MORE_ENTRIES)
		error = IoErr();
	resolveDrawerTitles(&slaves);
	if (slaves.items != slaves.local)
		free(slaves.items);
cleanup:
	free(names);
	FreeDosObject(DOS_FIB, info);
	return error;
}

/* Canonical names preserve the filesystem's spelling. Fold ASCII case to
 * allow volume or drawer case changes and match only on a component boundary.
 */
static const char *afterDrawerPrefix(const char *path, const char *drawer)
{
	while (*drawer)
	{
		if (asciiLower((unsigned char)*path) != asciiLower((unsigned char)*drawer))
			return NULL;
		path++;
		drawer++;
	}
	return path;
}

static void protectRepository(const struct RepositoryDirectory *repo)
{
	const char *drawer = repo->resolved[0] ? repo->resolved : repo->path;
	size_t length = strlen(drawer);
	if (!length)
		return;
	for (struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
	{
		if (game->deleted != GAME_SCAN_UNSEEN)
			continue;
		const char *suffix = afterDrawerPrefix(game->path, drawer);
		if (suffix && (!*suffix || *suffix == '/' || drawer[length - 1] == ':' || drawer[length - 1] == '/'))
			game->deleted = GAME_SCANNED;
	}
}

/* Scan additions are contiguous and have no sparse metadata. */
static void discardScanTail(struct GameRecord *last)
{
	struct GameRecord **tail = last ? &last->next : &liveGameLibrary.first;
	struct GameRecord *game = *tail;
	*tail = NULL;
	liveGameLibrary.last = last;
	while (game)
	{
		struct GameRecord *next = game->next;
		freeGameRecord(game);
		game = next;
	}
}

static void finishRetarget(struct ScanIndex *index, struct GameRecord *last, LONG error)
{
	for (struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
		if (game->deleted == GAME_SCAN_RETARGET_SEEN)
			game->deleted = error ? GAME_SCAN_UNSEEN : GAME_SCANNED;
	if (error && liveGameLibrary.last != last)
	{
		freeScanIndex(index);
		discardScanTail(last);
		if (error != ERROR_NO_FREE_STORE)
			initScanPaths(index);
	}
	index->retargeted = FALSE;
}

static LONG scanRepository(struct ScanIndex *index, struct RepositoryDirectory *repo,
	const struct RepositoryScanProgress *progress, ULONG *added, BOOL *locationsChanged)
{
	BPTR lock = Lock(repo->path, SHARED_LOCK);
	if (!lock)
		return IoErr();

	char drawer[GAME_PATH_CAPACITY];
	LONG error = 0;
	if (!NameFromLock(lock, drawer, sizeof(drawer)))
		error = IoErr();
	else if (strpbrk(drawer, "\r\n"))
		error = ERROR_INVALID_COMPONENT_NAME;
	else
	{
		const char *suffix = afterDrawerPrefix(drawer, repo->resolved);
		index->retargeted = repo->resolved[0] && (!suffix || *suffix);
		index->rootOpened = FALSE;
		struct GameRecord *last = liveGameLibrary.last;
		ULONG before = *added;
		error = scanDrawer(index, lock, drawer, TRUE, progress, added);
		if (index->retargeted)
		{
			finishRetarget(index, last, error);
			if (error)
				*added = before;
		}
		if ((!error || (!repo->resolved[0] && index->rootOpened)) && strcmp(repo->resolved, drawer))
		{
			strcpy(repo->resolved, drawer);
			*locationsChanged = TRUE;
		}
	}
	UnLock(lock);
	return error;
}

static struct RepositoryDirectory *reverseLocations(struct RepositoryDirectory *repo)
{
	struct RepositoryDirectory *first = NULL;
	while (repo)
	{
		struct RepositoryDirectory *next = repo->next;
		repo->next = first;
		first = repo;
		repo = next;
	}
	return first;
}

struct RepositoryScanResult scanAndSaveRepositories(struct SavedListSession *session, struct RepositoryDraft *draft,
	const struct RepositoryScanProgress *progress)
{
	struct GameRecord *last = liveGameLibrary.last;
	for (struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
		if (game->deleted == GAME_SCANNED)
			game->deleted = GAME_SCAN_UNSEEN;

	struct ScanIndex index = {0};
	if (draft->first)
		initScanPaths(&index);
	struct RepositoryScanResult result = {0};
	/* Keep the established scan order while saving the list in display order. */
	draft->first = reverseLocations(draft->first);
	for (struct RepositoryDirectory *repo = draft->first; repo; repo = repo->next)
	{
		LONG error = result.error == ERROR_NO_FREE_STORE ? result.error :
			scanRepository(&index, repo, progress, &result.added, &draft->changed);
		/* An incomplete retarget keeps the assign's existing committed coverage. */
		if (error)
			protectRepository(repo);
		if (!result.error || error == ERROR_NO_FREE_STORE)
			result.error = error;
	}
	freeScanTable(&index.tables[SCAN_PATH_KEY]);
	registerScanTitles(&index, last ? last->next : liveGameLibrary.first);
	freeScanTable(&index.tables[SCAN_TITLE_KEY]);
	draft->first = reverseLocations(draft->first);

	BOOL changed = draft->changed || result.added;
	for (const struct GameRecord *game = liveGameLibrary.first; !changed && game; game = game->next)
		changed = game->deleted == GAME_SCAN_UNSEEN;
	if (!changed)
		return result;

	result.save = saveRepositoryScan(session, draft);
	BOOL committed = result.save == SAVED_LIST_SAVED || result.save == SAVED_LIST_SAVED_CLEANUP_FAILED;
	/* Committed removals stay unseen until the caller has reloaded its views. */
	if (!committed)
	{
		discardScanTail(last);
		result.added = 0;
		for (struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
			if (game->deleted == GAME_SCAN_UNSEEN)
				game->deleted = GAME_SCANNED;
	}
	return result;
}
