/* Traverse saved drawers and reconcile game membership. */

#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <proto/dos.h>

#include "ascii_text.h"
#include "repository.h"
#include "repository_draft.h"
#include "library_games.h"
#include "text_utilities.h"

enum { SCAN_BUCKETS = 512 };

/* Chains the library's games through scanNext, by path during discovery and then by title. */
struct ScanIndex
{
	struct GameRecord *buckets[SCAN_BUCKETS];
	BOOL retargeted, rootOpened;
};

static uint16_t scanKeyHash(const char *key)
{
	uint16_t hash = 5381;
	for (; *key; key++)
		hash = ((hash << 5) + hash) ^ (unsigned char)*key;
	return hash;
}

static struct GameRecord *findScanGame(const struct ScanIndex *index, const char *path, uint16_t hash)
{
	struct GameRecord *game = index->buckets[hash % SCAN_BUCKETS];
	while (game && (game->scanHash != hash || strcmp(game->path, path)))
		game = game->scanNext;
	return game;
}

static void rememberScanGame(struct ScanIndex *index, struct GameRecord *game, uint16_t hash)
{
	struct GameRecord **bucket = &index->buckets[hash % SCAN_BUCKETS];
	game->scanHash = hash;
	game->scanNext = *bucket;
	*bucket = game;
}

#ifndef SCAN_TITLE_VISIT
#define SCAN_TITLE_VISIT()
#endif

/* Count earlier same-title rows with instances from low to high, and report their highest instance. */
static int countScanTitle(const struct ScanIndex *index, const struct GameRecord *game, uint16_t hash,
	int low, int high, int *highest)
{
	int count = 0;
	/* Only saved rows and earlier additions are in the index. */
	for (const struct GameRecord *other = index->buckets[hash % SCAN_BUCKETS]; other; other = other->scanNext)
	{
		SCAN_TITLE_VISIT();
		if (other->instance >= low && other->instance <= high && other->scanHash == hash &&
			!strcmp(other->title, game->title))
		{
			count++;
			if (other->instance > *highest)
				*highest = other->instance;
		}
	}
	return count;
}

static void registerScanTitle(struct ScanIndex *index, struct GameRecord *game)
{
	uint16_t hash = scanKeyHash(game->title);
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
	rememberScanGame(index, game, hash);
}

static void initScanPaths(struct ScanIndex *index)
{
	memset(index->buckets, 0, sizeof(index->buckets));
	for (struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
	{
		/* A duplicate saved path resolves to the first row, including deleted rows. */
		uint16_t hash = scanKeyHash(game->path);
		if (!findScanGame(index, game->path, hash))
			rememberScanGame(index, game, hash);
	}
}

static void registerScanTitles(struct ScanIndex *index, struct GameRecord *firstNew)
{
	if (!firstNew)
		return;

	memset(index->buckets, 0, sizeof(index->buckets));
	for (struct GameRecord *game = liveGameLibrary.first; game != firstNew; game = game->next)
		rememberScanGame(index, game, scanKeyHash(game->title));
	for (struct GameRecord *game = firstNew; game; game = game->next)
		registerScanTitle(index, game);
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

/* The games of a drawer that holds several slaves. */
struct DrawerGames
{
	struct GameRecord **games;
	size_t count, capacity;
	BOOL incomplete;
};

static void rememberDrawerGame(struct DrawerGames *drawer, struct GameRecord *game)
{
	if (drawer->incomplete)
		return;
	if (drawer->count == drawer->capacity)
	{
		/* Half as many again are the sort's work space. */
		size_t capacity = drawer->capacity * 2 + 2;
		struct GameRecord **games = realloc(drawer->games, (capacity + capacity / 2) * sizeof(*games));
		if (!games)
		{
			/* Keep the drawer titles if we cannot compare the whole group. */
			drawer->incomplete = TRUE;
			return;
		}
		drawer->games = games;
		drawer->capacity = capacity;
	}
	drawer->games[drawer->count++] = game;
}

static int compareStoredTitles(const struct GameRecord *left, const struct GameRecord *right)
{
	return strcmp(left->title, right->title);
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
static void resolveDrawerTitles(const struct DrawerGames *drawer)
{
	struct GameRecord **games = drawer->games;
	size_t count = drawer->incomplete ? 0 : drawer->count;
	/* Every new row has the drawer title. Saved rows keep and reserve their titles. */
	char drawerTitle[GAME_TITLE_CAPACITY] = "";
	for (size_t i = 0; i < count; i++)
		if (games[i]->newInDrawer)
			strcpy(drawerTitle, games[i]->title);
	size_t sharing = 0;
	for (size_t i = 0; i < count; i++)
		sharing += !strcmp(games[i]->title, drawerTitle);
	if (!drawerTitle[0] || sharing < 2)
		return;

	LONG dosError = IoErr();
	for (size_t i = 0; i < count; i++)
		if (games[i]->newInDrawer && !readSlaveTitle(games[i]->path, games[i]->title))
			games[i]->title[0] = '\0';
	SetIoErr(dosError);

	/* Decide which embedded names are unique before assigning any fallback titles. */
	sortGames(games, count, games + drawer->capacity, compareStoredTitles);
	for (size_t i = 0; i < count;)
	{
		size_t end = i + 1;
		const char *title = games[i]->title;
		while (end < count && !strcmp(title, games[end]->title))
			end++;
		if (!*title || end != i + 1)
			for (size_t member = i; member < end; member++)
				if (games[member]->newInDrawer)
					useSlaveStem(games[member], drawerTitle);
		i = end;
	}
}

/* Return the game at path, added when new, or NULL without memory. */
static struct GameRecord *registerGame(struct ScanIndex *index, const char *path, const char *drawerName, ULONG *added)
{
	uint16_t pathHash = scanKeyHash(path);
	struct GameRecord *existing = findScanGame(index, path, pathHash);
	if (existing)
	{
		existing->newInDrawer = FALSE;
		if (existing->deleted == GAME_SCAN_UNSEEN)
			existing->deleted = index->retargeted ? GAME_SCAN_RETARGET_SEEN : GAME_SCANNED;
		return existing;
	}

	struct GameRecord *game = newGameRecord();
	if (!game)
		return NULL;

	copyText(game->path, path, sizeof(game->path));
	if (drawerName[0])
		formatDirectoryTitle(game->title, sizeof(game->title), drawerName);
	else
		copyText(game->title, FilePart(path), sizeof(game->title));
	copyText(game->genre, "Unknown", sizeof(game->genre));
	game->newInDrawer = TRUE;
	gameLibraryAppend(&liveGameLibrary, game);
	++*added;
	rememberScanGame(index, game, pathHash);
	return game;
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
	struct ScanDrawer {
		/* DOS needs this on a longword boundary, which the allocator provides. */
		struct FileInfoBlock info;
		char drawer[GAME_PATH_CAPACITY];
		char path[GAME_PATH_CAPACITY];
		char drawerName[GAME_TITLE_CAPACITY];
	} *names = malloc(sizeof(*names));
	if (!names)
		return ERROR_NO_FREE_STORE;

	struct FileInfoBlock *info = &names->info;
	LONG error = 0;
	if (!Examine(lock, info))
	{
		error = IoErr();
		goto cleanup;
	}
	if (info->fib_DirEntryType <= 0)
	{
		error = ERROR_OBJECT_WRONG_TYPE;
		goto cleanup;
	}
	if (canonical)
		index->rootOpened = TRUE;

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

	struct DrawerGames drawerGames = {0};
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
				struct GameRecord *game = registerGame(index, names->path, names->drawerName, added);
				if (!game)
					entryError = ERROR_NO_FREE_STORE;
				else if (names->drawerName[0])
					rememberDrawerGame(&drawerGames, game);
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
	resolveDrawerTitles(&drawerGames);
	free(drawerGames.games);
cleanup:
	free(names);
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
		discardScanTail(last);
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

	struct ScanIndex index;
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
	registerScanTitles(&index, last ? last->next : liveGameLibrary.first);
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
