/*
 * Fill gaps in matching games from MrV2K's headerless WHDLoad Database export,
 * or from a GameRunWB game data backup.
 */

#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

#include <proto/dos.h>

#include "ascii_text.h"
#include "file_stream.h"
#include "library_games.h"
#include "metadata_import.h"
#include "text_utilities.h"

enum { CATALOGUE_COLUMNS = 32, CATALOGUE_LINE_LIMIT = 1024, IMPORT_BUCKETS = 512 };
enum CatalogueColumn {
	CAT_TITLE = 0, CAT_GENRE = 4, CAT_PUBLISHER, CAT_DEVELOPER, CAT_YEAR = 8,
	CAT_PLAYERS = 10, CAT_CHIPSET, CAT_DRAWER = 14, CAT_SLAVE = 16, CAT_ARCHIVE = 20
};
enum MatchState { NO_MATCH, UNIQUE_MATCH, AMBIGUOUS };
enum { NAMED = 1, SHARED_PATH };

/* Staged values for a game. Zero, empty text or a lower play count changes nothing. */
struct ImportValues
{
	int year, players, favourite, hidden, playCount;
	/* One string for each of importTexts. */
	char texts[];
};

static const struct { unsigned short offset; unsigned char flag; } importTexts[] = {
	{ offsetof(struct GameRecord, customTitle), GAME_CLEAR_TITLE },
	{ offsetof(struct GameRecord, genre), GAME_CLEAR_GENRE },
	{ offsetof(struct GameRecord, chipset), GAME_CLEAR_CHIPSET }
};
enum { IMPORT_TEXTS = sizeof(importTexts) / sizeof(*importTexts) };

struct ImportEntry
{
	struct GameRecord *game;
	/* The installation of a scanned game, or NULL. */
	const char *key;
	struct ImportEntry *next;
	struct GameMetadata *credits;
	struct ImportValues *values;
	/* A row named the game's path or exact installation, or several games share its path. */
	unsigned char state, exact;
};

static const char *installationKey(const char *path)
{
	const char *archive = NULL, *drawer = NULL, *leaf = path;
	for (const char *p = path; *p; p++)
		if (*p == '/')
		{
			archive = drawer;
			drawer = leaf;
			leaf = p + 1;
		}
		else if (*p == ':')
		{
			archive = drawer = NULL;
			leaf = p + 1;
		}
	return archive && archive < drawer - 1 && drawer < leaf - 1 && *leaf ? archive : NULL;
}

/* The end of an installation version, a v and a digit then letters, digits or dots, or NULL. */
static const char *versionEnd(const char *part)
{
	if (asciiLower((unsigned char)*part) != 'v' || !isAsciiDigit(part[1]))
		return NULL;
	while (isAsciiAlnum(*++part) || *part == '.')
		;
	return *part == '_' || *part == '/' ? part : NULL;
}

/*
 * Games group by the last two parts of their path, an installation's game drawer and slave, so an
 * exact, other-version or sorting-drawer match shares the game's bucket. A bucket only groups
 * candidates: every match still compares the whole key or path.
 */
static unsigned keyBucket(const char *path)
{
	const char *start = path, *part = path;
	for (const char *p = path; *p; p++)
		if (*p == '/' || *p == ':')
		{
			start = part;
			part = p + 1;
		}
	unsigned hash = 5381;
	while (*start)
		hash = (hash * 33) ^ asciiLower((unsigned char)*start++);
	/* Names such as Agony/Agony.slave repeat, which cancels out in the low bits. */
	return (hash ^ hash >> 9) % IMPORT_BUCKETS;
}

/*
 * Installation keys whose archives match, ignoring case, apart from one installation version at
 * the same place, as in Superfrog_v1.9_0035 and Superfrog_v1.7_0035. A second version anywhere
 * in either archive makes them differ. The caller has already ruled out an exact match.
 */
static BOOL otherVersionOnly(const char *game, const char *row)
{
	const char *gameEnd, *rowEnd;
	BOOL skipped = FALSE;
	for (; *game != '/'; game++, row++)
		if (*game == '_' && *row == '_' && (gameEnd = versionEnd(game + 1)) && (rowEnd = versionEnd(row + 1)))
		{
			if (skipped)
				return FALSE;
			skipped = TRUE;
			/* The loop examines the delimiter after each version next. */
			game = gameEnd - 1;
			row = rowEnd - 1;
		}
		else if (asciiLower((unsigned char)*game) != asciiLower((unsigned char)*row))
			return FALSE;
	return equalTextIgnoringCase(game, row);
}

/*
 * A game unpacked straight into a one-letter drawer, as in A/Agony/Agony.slave, whose game drawer
 * and slave match the row's, ignoring case. A letter has no version, so no game takes both fallbacks.
 */
static BOOL letterDrawerOnly(const char *game, const char *row)
{
	return isAsciiAlpha(*game) && game[1] == '/' && equalTextIgnoringCase(game + 1, strchr(row, '/'));
}

/* The numeric sorting drawer is literally 0_9, and the game drawer must start with a digit. */
static BOOL digitDrawerOnly(const char *game, const char *row)
{
	return !strncmp(game, "0_9/", 4) && isAsciiDigit(game[4]) &&
		equalTextIgnoringCase(game + 3, strchr(row, '/'));
}

/* Lengths come from the field boundaries recorded by the splitter. */
static size_t columnLength(char **fields, unsigned column)
{
	return (size_t)(fields[column + 1] - fields[column] - 1);
}

static BOOL catalogueKey(char **fields, char *key)
{
	static const unsigned char columns[] = { CAT_ARCHIVE, CAT_DRAWER, CAT_SLAVE };
	char *out = key;
	for (size_t i = 0; i < sizeof(columns); i++)
	{
		unsigned column = columns[i];
		const char *part = fields[column];
		size_t length = columnLength(fields, column);
		if (column == CAT_ARCHIVE)
		{
			if (length <= 4)
				return FALSE;
			length -= 4;
			if (!equalTextIgnoringCase(part + length, ".lha") &&
				!equalTextIgnoringCase(part + length, ".lzx"))
				return FALSE;
		}
		if (!length || length >= (size_t)(key + GAME_PATH_CAPACITY - out) ||
			(part[0] == '.' && (length == 1 || (length == 2 && part[1] == '.'))))
			return FALSE;
		for (size_t n = 0; n < length; n++)
		{
			char byte = *part++;
			if (byte == '/' || byte == ':')
				return FALSE;
			*out++ = byte;
		}
		*out++ = '/';
	}
	out[-1] = '\0';
	return out - key > 6 && equalTextIgnoringCase(out - 7, ".slave");
}

static BOOL splitCatalogueRow(char *line, size_t length, char **fields)
{
	char *end = line + length;
	unsigned column = 0;
	fields[0] = line;
	for (;; line++)
	{
		/* The caller appends a NUL. Distinguish it from a NUL inside the record. */
		unsigned char byte = *line;
		if (byte > ';')
			continue;
		if (byte == ';')
		{
			if (++column == CATALOGUE_COLUMNS)
				return FALSE;
			*line = '\0';
			fields[column] = line + 1;
		}
		else if (!byte || byte == '"' || byte == '\r')
			return line == end && column == CATALOGUE_COLUMNS - 1;
	}
}

static BOOL catalogueValuesFit(char **row)
{
	/* Each field ends immediately before the next field, including its terminator. */
	static const struct { unsigned char column, capacity; } limits[] = {
		{ CAT_TITLE, GAME_TITLE_CAPACITY }, { CAT_GENRE, GAME_GENRE_CAPACITY },
		{ CAT_PUBLISHER, GAME_PUBLISHER_CAPACITY }, { CAT_DEVELOPER, GAME_DEVELOPER_CAPACITY },
		{ CAT_CHIPSET, GAME_CHIPSET_CAPACITY }
	};
	for (size_t i = 0; i < sizeof(limits) / sizeof(*limits); i++)
	{
		unsigned column = limits[i].column;
		if (row[column + 1] - row[column] > limits[i].capacity)
			return FALSE;
	}
	return TRUE;
}

static void discardImportEntry(struct ImportEntry *entry)
{
	free(entry->values);
	free(entry->credits);
	entry->values = NULL;
	entry->credits = NULL;
}

/*
 * Stage the row's values for the fields the game lacks and has not deliberately cleared.
 * The row's title override fills the game's. A restored override equal to the discovered
 * title still hides a nonzero instance, but a catalogue title equal to it is no override.
 * A row's clear applies where the field stays empty. Favourite and Hidden turn on when set
 * in either, and the higher play count wins.
 */
static BOOL prepareImportEntry(struct ImportEntry *entry, const struct GameRecord *row, BOOL restoring)
{
	const struct GameRecord *game = entry->game;
	const struct GameMetadata *metadata = game->metadata, *offered = row->metadata;
	unsigned char cleared = metadata ? metadata->cleared : 0;
	unsigned char gaps = ~gamePresentFields(game) & GAME_CLEAR_ALL;
	unsigned char fill = gaps & gamePresentFields(row) & ~cleared;
	if (!restoring && !strcmp(game->title, row->customTitle))
		fill &= ~GAME_CLEAR_TITLE;
	unsigned char clears = cleared | ((offered ? offered->cleared : 0) & gaps & ~fill);
	if ((fill & (GAME_CLEAR_PUBLISHER | GAME_CLEAR_DEVELOPER)) || clears != cleared)
	{
		entry->credits = copyGameMetadata(metadataPublisher(fill & GAME_CLEAR_PUBLISHER ? offered : metadata),
			metadataDeveloper(fill & GAME_CLEAR_DEVELOPER ? offered : metadata), clears);
		if (!entry->credits)
			return FALSE;
	}
	int favourite = game->favourite ? 0 : row->favourite, hidden = game->hidden ? 0 : row->hidden;
	if (!(fill & ~(GAME_CLEAR_PUBLISHER | GAME_CLEAR_DEVELOPER)) && !favourite && !hidden &&
		row->playCount <= game->playCount)
		return TRUE;
	size_t size = sizeof(struct ImportValues);
	const char *texts[IMPORT_TEXTS];
	for (size_t i = 0; i < IMPORT_TEXTS; i++)
	{
		texts[i] = fill & importTexts[i].flag ? (const char *)row + importTexts[i].offset : "";
		size += strlen(texts[i]) + 1;
	}
	struct ImportValues *values = entry->values = malloc(size);
	if (!values)
		return FALSE;
	values->year = fill & GAME_CLEAR_YEAR ? row->year : 0;
	values->players = fill & GAME_CLEAR_PLAYERS ? row->players : 0;
	values->favourite = favourite;
	values->hidden = hidden;
	values->playCount = row->playCount;
	char *out = values->texts;
	for (size_t i = 0; i < IMPORT_TEXTS; i++)
		out += strlen(strcpy(out, texts[i])) + 1;
	return TRUE;
}

/* A game offered a second row is ambiguous and keeps neither. */
static BOOL offerRow(struct ImportEntry *entry, const struct GameRecord *row, BOOL restoring)
{
	if (entry->state != NO_MATCH)
	{
		discardImportEntry(entry);
		entry->state = AMBIGUOUS;
		return TRUE;
	}
	entry->state = UNIQUE_MATCH;
	return !row || prepareImportEntry(entry, row, restoring);
}

/* A row that names the game replaces an offer from a row that does not, and excludes later ones. */
static BOOL offerNamedRow(struct ImportEntry *entry, const struct GameRecord *row, BOOL restoring)
{
	if (!entry->exact)
	{
		discardImportEntry(entry);
		entry->state = NO_MATCH;
	}
	entry->exact = NAMED;
	return offerRow(entry, row, restoring);
}

/* Compact the staged strings as disagreements remove them. */
static void retainAgreedValues(struct ImportEntry *entry, const struct GameRecord *row)
{
	struct ImportValues *values = entry->values;
	if (!values)
		return;
	if (values->year != row->year)
		values->year = 0;
	if (values->players != row->players)
		values->players = 0;
	char *text = values->texts, *out = text;
	for (size_t i = 0; i < IMPORT_TEXTS; i++)
	{
		size_t length = strlen(text) + 1;
		if (!strcmp(text, (const char *)row + importTexts[i].offset))
		{
			memmove(out, text, length);
			out += length;
		}
		else
			*out++ = '\0';
		text += length;
	}
	if (out == values->texts + IMPORT_TEXTS && !values->year && !values->players)
	{
		free(values);
		entry->values = NULL;
	}
}

/* Preserve the game's existing credits in the staged copy. */
static void retainAgreedCredits(struct ImportEntry *entry, const struct GameRecord *row)
{
	struct GameMetadata *credits = entry->credits;
	if (!credits)
		return;
	const struct GameMetadata *existing = entry->game->metadata;
	BOOL publisherGap = !*metadataPublisher(existing), developerGap = !*metadataDeveloper(existing);
	char *publisher = credits->credits, *developer = publisher + credits->developerOffset;
	if (developerGap && strcmp(developer, metadataDeveloper(row->metadata)))
		*developer = '\0';
	if (publisherGap && *publisher && strcmp(publisher, metadataPublisher(row->metadata)))
	{
		memmove(publisher + 1, developer, strlen(developer) + 1);
		*publisher = '\0';
		credits->developerOffset = 1;
		developer = publisher + 1;
	}
	if (!(publisherGap && *publisher) && !(developerGap && *developer))
	{
		free(credits);
		entry->credits = NULL;
	}
}

/* The first letter-drawer row offers values. Further rows can only remove them. */
static BOOL offerLetterRow(struct ImportEntry *entry, const struct GameRecord *row)
{
	if (entry->state == AMBIGUOUS)
		return TRUE;
	if (!row)
	{
		discardImportEntry(entry);
		entry->state = AMBIGUOUS;
	}
	else if (entry->state == NO_MATCH)
		return offerRow(entry, row, FALSE);
	else
	{
		retainAgreedValues(entry, row);
		retainAgreedCredits(entry, row);
	}
	return TRUE;
}

static void applyImportValues(struct GameRecord *game, const struct ImportValues *values)
{
	if (!values)
		return;
	const char *text = values->texts;
	for (size_t i = 0; i < IMPORT_TEXTS; i++)
	{
		if (*text)
			strcpy((char *)game + importTexts[i].offset, text);
		text += strlen(text) + 1;
	}
	if (values->year)
		game->year = values->year;
	if (values->players)
		game->players = values->players;
	if (values->favourite)
		game->favourite = values->favourite;
	if (values->hidden)
		game->hidden = values->hidden;
	if (values->playCount > game->playCount)
		game->playCount = values->playCount;
}

/*
 * The catalogue title offers itself as a title override. A catalogue has no play count.
 * Values that do not fit offer nothing.
 */
static const struct GameRecord *catalogueValues(char **fields, struct GameRecord *row, struct GameMetadata *credits)
{
	const char *chipset = fields[CAT_CHIPSET];
	*row = (struct GameRecord) { .metadata = credits, .playCount = INT_MIN };
	strcpy(row->customTitle, fields[CAT_TITLE]);
	strcpy(row->genre, fields[CAT_GENRE]);
	if (!strcmp(chipset, "OCS") || !strcmp(chipset, "ECS") || !strcmp(chipset, "AGA"))
		strcpy(row->chipset, chipset);
	parseGameNumber(fields[CAT_YEAR], &row->year);
	parseGameNumber(fields[CAT_PLAYERS], &row->players);
	credits->cleared = 0;
	credits->developerOffset = strlen(fields[CAT_PUBLISHER]) + 1;
	strcpy(credits->credits, fields[CAT_PUBLISHER]);
	strcpy(credits->credits + credits->developerOffset, fields[CAT_DEVELOPER]);
	return row;
}

static LONG readCatalogue(struct FileStream *file, struct ImportEntry **buckets, ULONG *skipped)
{
	/* A single record fits in memory. Drain an oversized record before continuing. */
	char line[CATALOGUE_LINE_LIMIT + 3], key[GAME_PATH_CAPACITY];
	struct GameRecord offered, *row = &offered;
	/* A matching game copies the credits only when it fills one. */
	union
	{
		struct GameMetadata metadata;
		char bytes[sizeof(struct GameMetadata) + GAME_PUBLISHER_CAPACITY + GAME_DEVELOPER_CAPACITY];
	} credits;
	char *fields[CATALOGUE_COLUMNS];
	BOOL supported = FALSE;
	int length;
	while ((length = readStreamLineLength(file, line, sizeof(line))) > 0)
	{
		if (line[length - 1] == '\n')
		{
			if (--length && line[length - 1] == '\r')
				length--;
		}
		else if (length == sizeof(line) - 1)
			skipStreamLine(file);
		line[length] = '\0';
		if (length > CATALOGUE_LINE_LIMIT ||
			!splitCatalogueRow(line, length, fields) || !catalogueKey(fields, key))
		{
			++*skipped;
			continue;
		}
		/* Even a row with oversized values can make its catalogue key ambiguous. */
		BOOL fits = catalogueValuesFit(fields);
		supported |= fits;
		*skipped += !fits;
		/*
		 * An exact installation takes priority over one that differs only in its version, or has
		 * a sorting drawer in place of the archive's.
		 */
		const struct GameRecord *values = NULL;
		for (struct ImportEntry *entry = buckets[keyBucket(key)]; entry; entry = entry->next)
		{
			BOOL named = equalTextIgnoringCase(key, entry->key);
			if (!named && entry->exact == NAMED)
				continue;
			BOOL letter = !named && letterDrawerOnly(entry->key, key);
			if (!named && !letter && !otherVersionOnly(entry->key, key) && !digitDrawerOnly(entry->key, key))
				continue;
			/* Most rows match no game, so the values wait for the first match. */
			if (fits && !values)
				values = catalogueValues(fields, row, &credits.metadata);
			if (!(letter ? offerLetterRow(entry, values) : (named ? offerNamedRow : offerRow)(entry, values, FALSE)))
				return ERROR_NO_FREE_STORE;
		}
	}
	return supported && !streamFailed(file) ? 0 : ERROR_OBJECT_WRONG_TYPE;
}

struct ImportDraft
{
	const struct ImportEntry *next, *end;
	struct GameRecord row;
};

static const struct GameRecord *writeImportRow(const struct GameRecord *game, void *context)
{
	struct ImportDraft *draft = context;
	const struct ImportEntry *entry = draft->next;
	if (entry == draft->end || entry->game != game)
		return game;
	copyGameRecord(&draft->row, game);
	applyImportValues(&draft->row, entry->values);
	if (entry->credits)
		draft->row.metadata = entry->credits;
	draft->next++;
	return &draft->row;
}

static void publishImport(struct ImportEntry *entry, const struct ImportEntry *end)
{
	for (; entry != end; entry++)
	{
		applyImportValues(entry->game, entry->values);
		if (entry->credits)
		{
			replaceGameMetadata(entry->game, entry->credits);
			entry->credits = NULL;
		}
	}
}

static BOOL sameGame(const struct ImportEntry *entry, const struct GameRecord *row)
{
	return entry->game->deleted == row->deleted && equalTextIgnoringCase(entry->game->path, row->path);
}

/*
 * Offer a backup row to the games of its type at its path, ignoring case. A scanned row
 * that names no game offers itself to each scanned game of its installation that no row
 * names. An exact path replaces such an offer.
 */
static int restoreBackupRow(struct GameRecord *row, void *context)
{
	struct ImportEntry **buckets = context, *entry;
	const char *key = row->deleted == GAME_SCANNED ? installationKey(row->path) : NULL;
	struct ImportEntry *first = buckets[keyBucket(row->path)];
	int error = 0, exact = 0;
	for (entry = first; entry; entry = entry->next)
		if (sameGame(entry, row))
		{
			if (!offerNamedRow(entry, row, TRUE))
				error = ENOMEM;
			exact = TRUE;
		}
	for (entry = first; !exact && key && entry; entry = entry->next)
		if (entry->exact != NAMED && entry->key && equalTextIgnoringCase(entry->key, key) && !offerRow(entry, row, TRUE))
			error = ENOMEM;
	freeGameRecord(row);
	return error;
}

__attribute__((noinline))
struct MetadataImportResult importGameData(struct SavedListSession *session, const char *path, BOOL restore)
{
	struct MetadataImportResult result = {0};
	struct FileStream *file = openFileStream(path, FILE_STREAM_READ, 8192);
	if (!file)
	{
		result.error = IoErr();
		if (!result.error)
			result.error = ERROR_OBJECT_WRONG_TYPE;
		return result;
	}

	size_t count = 0;
	for (const struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
		count += gameIsActive(game) != 0;
	struct ImportEntry *entries = count ? calloc(count, sizeof(*entries)) : NULL;
	if (count && !entries)
		result.error = ERROR_NO_FREE_STORE;
	else
	{
		struct ImportEntry *buckets[IMPORT_BUCKETS] = {0}, *entry;
		size_t used = 0;
		for (struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
		{
			/* A catalogue names installations. A backup can name any game in the library. */
			const char *key = game->deleted == GAME_SCANNED ? installationKey(game->path) : NULL;
			if (restore ? !gameIsActive(game) : !key)
				continue;
			struct ImportEntry **bucket = &buckets[keyBucket(game->path)];
			entry = &entries[used++];
			entry->game = game;
			entry->key = key;
			for (struct ImportEntry *other = *bucket; other; other = other->next)
				if (sameGame(other, game))
				{
					entry->state = other->state = AMBIGUOUS;
					entry->exact = other->exact = SHARED_PATH;
				}
			entry->next = *bucket;
			*bucket = entry;
		}
		count = used;
		if (!restore)
			result.error = readCatalogue(file, buckets, &result.skipped);
		else if ((result.error = readLibraryBackup(file, restoreBackupRow, buckets)) != 0)
			result.error = result.error == ENOMEM ? ERROR_NO_FREE_STORE : ERROR_OBJECT_WRONG_TYPE;
		else
			/* An installation match must be the only game of its installation that no row names. */
			for (struct ImportEntry **bucket = buckets; bucket != buckets + IMPORT_BUCKETS; bucket++)
				for (entry = *bucket; entry; entry = entry->next)
					for (struct ImportEntry *other = *bucket; other; other = other->next)
						if (other != entry && entry->exact != NAMED && other->exact != NAMED && entry->key &&
							other->key && equalTextIgnoringCase(other->key, entry->key))
							discardImportEntry(entry);
	}
	if (!closeFileStream(file) && !result.error)
		result.error = ERROR_OBJECT_WRONG_TYPE;

	if (!result.error)
	{
		size_t changed = 0;
		for (size_t i = 0; i < count; i++)
			if (entries[i].values || entries[i].credits)
				entries[changed++] = entries[i];
		count = changed;
		if (changed)
		{
			struct ImportDraft draft = { .next = entries, .end = entries + changed };
			result.save = saveUpdatedGameList(session, writeImportRow, &draft);
			if (result.save == SAVED_LIST_SAVED || result.save == SAVED_LIST_SAVED_CLEANUP_FAILED)
			{
				publishImport(entries, draft.end);
				result.updated = changed;
			}
		}
	}
	if (entries)
		for (size_t i = 0; i < count; i++)
			discardImportEntry(&entries[i]);
	free(entries);
	return result;
}
