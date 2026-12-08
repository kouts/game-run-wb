/* Import user-requested metadata from MrV2K's headerless WHDLoad Database export. */

#include <stdlib.h>
#include <string.h>

#include <proto/dos.h>

#include "asciiText.h"
#include "fileStream.h"
#include "libraryGames.h"
#include "metadataImport.h"
#include "strfuncs.h"

enum { CATALOGUE_COLUMNS = 32, CATALOGUE_LINE_LIMIT = 1024, IMPORT_BUCKETS = 512 };
enum CatalogueColumn {
	CAT_TITLE = 0, CAT_GENRE = 4, CAT_PUBLISHER, CAT_DEVELOPER, CAT_YEAR = 8,
	CAT_PLAYERS = 10, CAT_CHIPSET, CAT_DRAWER = 14, CAT_SLAVE = 16, CAT_ARCHIVE = 20
};
enum MatchState { NO_MATCH, UNIQUE_MATCH, AMBIGUOUS };

struct ImportValues
{
	int year, players;
	unsigned char genreOffset, chipsetOffset;
	char text[];
};

struct ImportEntry
{
	struct GameRecord *game;
	const char *key;
	struct ImportEntry *next;
	struct GameMetadata *credits;
	struct ImportValues *values;
	unsigned char state;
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

static unsigned keyBucket(const char *key)
{
	unsigned hash = 5381;
	for (; *key; key++)
		hash = (hash * 33) ^ asciiLower((unsigned char)*key);
	return hash % IMPORT_BUCKETS;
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

static BOOL prepareImportEntry(struct ImportEntry *entry, char **row)
{
	const struct GameRecord *game = entry->game;
	const struct GameMetadata *metadata = game->metadata;
	unsigned char cleared = metadata ? metadata->cleared : 0;
	const char *title = !game->customTitle[0] && !(cleared & GAME_CLEAR_TITLE) &&
		strcmp(game->title, row[CAT_TITLE]) ? row[CAT_TITLE] : "";
	const char *genre = (!game->genre[0] || !strcmp(game->genre, "Unknown")) &&
		!(cleared & GAME_CLEAR_GENRE) && strcmp(row[CAT_GENRE], "Unknown") ? row[CAT_GENRE] : "";
	const char *chipset = row[CAT_CHIPSET];
	if (game->chipset[0] || (cleared & GAME_CLEAR_CHIPSET) ||
		(strcmp(chipset, "OCS") && strcmp(chipset, "ECS") && strcmp(chipset, "AGA")))
		chipset = "";
	int year = 0, players = 0;
	if (!game->year && !(cleared & GAME_CLEAR_YEAR))
		parseGameNumber(row[CAT_YEAR], &year);
	if (!game->players && !(cleared & GAME_CLEAR_PLAYERS))
		parseGameNumber(row[CAT_PLAYERS], &players);

	const char *publisher = metadataPublisher(metadata), *developer = metadataDeveloper(metadata);
	BOOL fillPublisher = !*publisher && !(cleared & GAME_CLEAR_PUBLISHER) && *row[CAT_PUBLISHER];
	BOOL fillDeveloper = !*developer && !(cleared & GAME_CLEAR_DEVELOPER) && *row[CAT_DEVELOPER];
	if (fillPublisher || fillDeveloper)
	{
		entry->credits = copyGameMetadata(fillPublisher ? row[CAT_PUBLISHER] : publisher,
			fillDeveloper ? row[CAT_DEVELOPER] : developer, cleared);
		if (!entry->credits)
			return FALSE;
	}
	if (*title || *genre || *chipset || year || players)
	{
		size_t titleSize = strlen(title) + 1, genreSize = strlen(genre) + 1;
		struct ImportValues *values = malloc(sizeof(*values) + titleSize + genreSize + strlen(chipset) + 1);
		if (!values)
			return FALSE;
		values->year = year;
		values->players = players;
		values->genreOffset = titleSize;
		values->chipsetOffset = titleSize + genreSize;
		strcpy(values->text, title);
		strcpy(values->text + values->genreOffset, genre);
		strcpy(values->text + values->chipsetOffset, chipset);
		entry->values = values;
	}
	return TRUE;
}

static void applyImportValues(struct GameRecord *game, const struct ImportValues *values)
{
	if (!values)
		return;
	if (*values->text)
		strcpy(game->customTitle, values->text);
	if (values->text[values->genreOffset])
		strcpy(game->genre, values->text + values->genreOffset);
	if (values->text[values->chipsetOffset])
		strcpy(game->chipset, values->text + values->chipsetOffset);
	if (values->year)
		game->year = values->year;
	if (values->players)
		game->players = values->players;
}

static LONG readCatalogue(struct FileStream *file, struct ImportEntry **buckets, ULONG *skipped)
{
	/* A single record fits in memory. Drain an oversized record before continuing. */
	char line[CATALOGUE_LINE_LIMIT + 3], key[GAME_PATH_CAPACITY];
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
		{
			int byte;
			do {
				byte = readStreamByte(file);
			} while (byte != '\n' && byte != FILE_STREAM_END);
		}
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
		for (struct ImportEntry *entry = buckets[keyBucket(key)]; entry; entry = entry->next)
		{
			if (entry->state == AMBIGUOUS || !equalTextIgnoringCase(key, entry->key))
				continue;
			if (entry->state == UNIQUE_MATCH)
			{
				discardImportEntry(entry);
				entry->state = AMBIGUOUS;
			}
			else
			{
				entry->state = UNIQUE_MATCH;
				if (fits && !prepareImportEntry(entry, fields))
					return ERROR_NO_FREE_STORE;
			}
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
	draft->row = *game;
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

struct MetadataImportResult importGameMetadata(struct SavedListSession *session, const char *path)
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
		count += game->deleted == GAME_SCANNED;
	struct ImportEntry *entries = count ? calloc(count, sizeof(*entries)) : NULL;
	if (count && !entries)
		result.error = ERROR_NO_FREE_STORE;
	else
	{
		struct ImportEntry *buckets[IMPORT_BUCKETS] = {0};
		size_t used = 0;
		for (struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
		{
			const char *key = game->deleted == GAME_SCANNED ? installationKey(game->path) : NULL;
			if (!key)
				continue;
			struct ImportEntry *entry = &entries[used++];
			struct ImportEntry **bucket = &buckets[keyBucket(key)];
			entry->game = game;
			entry->key = key;
			for (struct ImportEntry *other = *bucket; other; other = other->next)
				if (equalTextIgnoringCase(game->path, other->game->path))
					entry->state = other->state = AMBIGUOUS;
			entry->next = *bucket;
			*bucket = entry;
		}
		result.error = readCatalogue(file, buckets, &result.skipped);
		count = used;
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
