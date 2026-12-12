/* Codec for the library snapshot and its semicolon-delimited game records. */

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#if defined(__m68k__) && !defined(__mc68020__)
#include <proto/utility.h>
#endif
#include "asciiText.h"
#include "fileStream.h"
#include "libraryCodec.h"
#include "libraryGames.h"
#include "repositoryDraft.h"
#include "strfuncs.h"

/* Eight signed 32-bit numbers with delimiters, seven quoted text fields, a clear mask, CRLF and NUL. */
enum {
	CSV_LINE_SIZE = 8 * 12 + 2 * GAME_TITLE_CAPACITY + GAME_GENRE_CAPACITY +
		GAME_PATH_CAPACITY + GAME_CHIPSET_CAPACITY + GAME_PUBLISHER_CAPACITY + GAME_DEVELOPER_CAPACITY + 7 * 2 + 4 + 3
};

/* The first thirteen fields share one description for reading and writing. */
#define TEXT_COLUMN(field) { offsetof(struct GameRecord, field), sizeof(((struct GameRecord *)0)->field) }
#define NUMBER_COLUMN(field) { offsetof(struct GameRecord, field), 0 }
static const struct { unsigned short offset, capacity; } columns[] = {
	NUMBER_COLUMN(instance), TEXT_COLUMN(title), TEXT_COLUMN(genre), TEXT_COLUMN(path),
	NUMBER_COLUMN(favourite), NUMBER_COLUMN(playCount), NUMBER_COLUMN(recentlyPlayed),
	NUMBER_COLUMN(hidden), NUMBER_COLUMN(deleted), TEXT_COLUMN(customTitle),
	NUMBER_COLUMN(year), NUMBER_COLUMN(players), TEXT_COLUMN(chipset)
};
#undef NUMBER_COLUMN
#undef TEXT_COLUMN

BOOL csvFieldIsSafe(const char *value)
{
	/* The CSV reader treats an embedded quote followed by ';' as a field boundary. */
	for (; *value; value++)
		if (*value == '\r' || *value == '\n' || (*value == '"' && value[1] == ';'))
			return FALSE;
	return TRUE;
}

BOOL parseGameNumber(const char *text, int *number)
{
	unsigned int value = 0;
	while (*text)
	{
		unsigned int digit = (unsigned char)*text++ - '0';
		if (digit > 9 || value > INT_MAX / 10u || (value == INT_MAX / 10u && digit > INT_MAX % 10u))
			return FALSE;
		value = value * 10u + digit;
	}
	*number = (int)value;
	return TRUE;
}

static char *csvNumber(char *out, int value);
static char *csvText(char *out, const char *text);

/* The writer encloses text fields in quotes and separates fields with semicolons. */
static char *csvField(char **next, BOOL requireQuotes)
{
	char *field = *next;
	if (!field)
		return NULL;

	char *end = field;
	if (*field == '"')
	{
		field++;
		end = field;
		while (*end && !(*end == '"' && (end[1] == ';' || end[1] == '\0')))
			end++;
		if (requireQuotes && !*end)
			return NULL;
		*next = (*end && end[1] == ';') ? end + 2 : NULL;
	}
	else
	{
		if (requireQuotes)
			return NULL;
		end = strchr(field, ';');
		if (!end)
		{
			*next = NULL;
			return field;
		}
		*next = end + 1;
	}
	*end = '\0';
	return field;
}

/* Most integer fields are a single digit. Those skip the general parser. */
static int fieldInteger(const char *text)
{
	return isAsciiDigit((unsigned char)text[0]) && !text[1] ? text[0] - '0' : parseInteger(text);
}

static BOOL readCredit(char **next, const char **credit, size_t capacity)
{
	if (!*next || !**next)
		return TRUE;
	char *field = csvField(next, TRUE);
	if (!field || strlen(field) >= capacity || !csvFieldIsSafe(field))
		return FALSE;
	*credit = field;
	return TRUE;
}

static const char locationHeader[] = "@locations\n";

/* Header fields are literal bytes after the tag. A path has at most 255 bytes. */
static BOOL readLocationPath(struct FileStream *file, char *out)
{
	for (size_t length = 0; ; length++)
	{
		int byte = readStreamByte(file);
		if (byte == '\n')
		{
			out[length] = '\0';
			return TRUE;
		}
		if (length == GAME_PATH_CAPACITY - 1 || byte <= 0 || byte == '\r')
			return FALSE;
		out[length] = (char)byte;
	}
}

static int readLocations(struct FileStream *file, struct RepositoryDirectory **tail)
{
	int tag;
	while ((tag = readStreamByte(file)) == 'P')
	{
		struct RepositoryDirectory *entry = calloc(1, sizeof(*entry));
		if (!entry)
			return ENOMEM;
		if (!readLocationPath(file, entry->path) || !entry->path[0] ||
			readStreamByte(file) != 'D' || !readLocationPath(file, entry->resolved))
		{
			free(entry);
			return EIO;
		}
		*tail = entry;
		tail = &entry->next;
	}
	return tag == '@' && readStreamByte(file) == '\n' ? 0 : EIO;
}

void freeNativeRepositories(struct RepositoryDirectory *list)
{
	while (list)
	{
		struct RepositoryDirectory *next = list->next;
		free(list);
		list = next;
	}
}

/* Encode one native game line, including its line feed. Return its length. */
static size_t encodeRecord(char *line, const struct GameRecord *record)
{
	char *p = line;
	for (size_t i = 0; i < sizeof(columns) / sizeof(columns[0]); ++i)
	{
		const char *source = (const char *)record + columns[i].offset;
		if (columns[i].capacity)
			p = csvText(p, source);
		else
			p = csvNumber(p, *(const int *)source);
	}
	const char *publisher = metadataPublisher(record->metadata);
	const char *developer = metadataDeveloper(record->metadata);
	unsigned char cleared = record->metadata ? record->metadata->cleared : 0;
	if (*publisher || *developer || cleared)
		p = csvText(p, publisher);
	if (*developer || cleared)
		p = csvText(p, developer);
	if (cleared)
		p = csvNumber(p, cleared);
	*p++ = '\n';
	return p - line;
}

const char gameDataBackupMarker[] = GAME_DATA_BACKUP_MARKER "\n";

/*
 * Without take, rows join the live library and a snapshot may start with its locations.
 * A backup starts with its marker line and each row must encode back to its exact line.
 */
static int readRows(struct FileStream *file, BOOL *skippedRows, struct RepositoryDirectory **locations,
	TakeLibraryRow take, void *context)
{
	char *line = malloc(take ? 2 * CSV_LINE_SIZE : CSV_LINE_SIZE);
	if (!line)
		return ENOMEM;

	char *original = line + CSV_LINE_SIZE;
	struct RepositoryDirectory *loaded = NULL;
	int error = 0;
	int length = readStreamLineLength(file, line, CSV_LINE_SIZE);
	if (take || (length && line[0] == '@'))
	{
		error = !length || strcmp(line, take ? gameDataBackupMarker : locationHeader) ? EIO :
			take ? 0 : readLocations(file, &loaded);
		length = error ? 0 : readStreamLineLength(file, line, CSV_LINE_SIZE);
	}
	for (; length; length = readStreamLineLength(file, line, CSV_LINE_SIZE))
	{
		if (length == CSV_LINE_SIZE - 1 && line[length - 1] != '\n')
		{
			int ch;
			do {
				ch = readStreamByte(file);
			} while (ch != '\n' && ch != FILE_STREAM_END);
			goto skip;
		}
		if (memchr(line, '\0', length))
			goto skip;
		size_t size = length;
		if (take)
			memcpy(original, line, size);
		while (length && (line[length - 1] == '\n' || line[length - 1] == '\r'))
			line[--length] = '\0';
		/* Startup skips blank lines. A backup has none. */
		if (!length)
		{
			if (take)
				goto skip;
			continue;
		}

		char *next = line;
		char *fields[13];
		for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++)
			fields[i] = csvField(&next, FALSE);
		const char *publisher = "", *developer = "";
		int cleared = 0;
		if (!fields[8] || !readCredit(&next, &publisher, GAME_PUBLISHER_CAPACITY) ||
		    !readCredit(&next, &developer, GAME_DEVELOPER_CAPACITY))
			goto skip;

		if (next && *next)
		{
			BOOL quoted = *next == '"';
			char *mask = csvField(&next, FALSE);
			if (quoted || !*mask || !parseGameNumber(mask, &cleared) || cleared > GAME_CLEAR_ALL || (next && *next))
				goto skip;
		}

		struct GameRecord *node = newGameRecord();
		if (!node)
		{
			error = ENOMEM;
			break;
		}
		for (size_t i = 0; i < sizeof(columns) / sizeof(columns[0]) && fields[i]; ++i)
		{
			char *destination = (char *)node + columns[i].offset;
			if (columns[i].capacity)
				copyText(destination, fields[i], columns[i].capacity);
			else
				*(int *)destination = fieldInteger(fields[i]);
		}
		if (*publisher || *developer || cleared)
		{
			struct GameMetadata *details = copyGameMetadata(publisher, developer, cleared);
			if (!details)
			{
				freeGameRecord(node);
				error = ENOMEM;
				break;
			}
			node->metadata = details;
		}
		if (take && (encodeRecord(line, node) != size || memcmp(line, original, size) ||
			(unsigned int)node->deleted + 1u > 1u))
		{
			freeGameRecord(node);
			goto skip;
		}
		if (!node->genre[0])
			strcpy(node->genre, "Unknown");
		if (!take)
			gameLibraryAppend(&liveGameLibrary, node);
		else if ((error = take(node, context)) != 0)
			break;
		continue;
	skip:
		if (take)
		{
			error = EIO;
			break;
		}
		*skippedRows = TRUE;
	}

	free(line);
	if (!error && streamFailed(file))
		error = EIO;
	if (!error && locations)
		*locations = loaded;
	else
		freeNativeRepositories(loaded);
	return error;
}

int readLibrarySnapshot(struct FileStream *file, BOOL *skippedRows, struct RepositoryDirectory **locations)
{
	return readRows(file, skippedRows, locations, NULL, NULL);
}

int readLibraryBackup(struct FileStream *file, TakeLibraryRow take, void *context)
{
	return readRows(file, NULL, NULL, take, context);
}

int readLibraryRecords(struct FileStream *file, BOOL *skippedRows)
{
	return readLibrarySnapshot(file, skippedRows, NULL);
}

static BOOL writeLocationPath(struct FileStream *file, const char *tag, const char *path)
{
	return writeStream(file, tag, 1) && writeStream(file, path, strlen(path)) &&
		writeStream(file, "\n", 1);
}

BOOL writeLibraryLocations(struct FileStream *file, const struct RepositoryDirectory *entry)
{
	if (!writeStream(file, locationHeader, sizeof(locationHeader) - 1))
		return FALSE;
	for (; entry; entry = entry->next)
		if (!writeLocationPath(file, "P", entry->path) || !writeLocationPath(file, "D", entry->resolved))
			return FALSE;
	return writeStream(file, "@\n", 2);
}

static char *csvNumber(char *out, int value)
{
	unsigned int magnitude = (unsigned int)value;
	if (value < 0)
	{
		*out++ = '-';
		magnitude = 0u - magnitude;
	}

	if (magnitude < 10u)
	{
		*out++ = '0' + magnitude;
		*out++ = ';';
		return out;
	}

	char *first = out;
	do {
#if defined(__m68k__) && !defined(__mc68020__)
		unsigned int quotient = UDivMod32(magnitude, 10u);
#else
		unsigned int quotient = magnitude / 10u;
#endif
		*out++ = '0' + (magnitude - quotient * 10u);
		magnitude = quotient;
	} while (magnitude >= 10u);
	*out++ = '0' + magnitude;

	for (char *left = first, *right = out - 1; left < right; left++, right--)
	{
		char digit = *left;
		*left = *right;
		*right = digit;
	}

	*out++ = ';';
	return out;
}

static char *csvText(char *out, const char *text)
{
	*out++ = '"';
	while (*text)
		*out++ = *text++;
	*out++ = '"';
	*out++ = ';';
	return out;
}

BOOL writeLibraryRecordsWith(struct FileStream *file, UpdateLibraryRow update, void *context)
{
	char line[CSV_LINE_SIZE];
	for (const struct GameRecord *entry = liveGameLibrary.first; entry; entry = entry->next)
	{
		const struct GameRecord *record = update ? update(entry, context) : entry;
		if (!record || record->deleted == GAME_SCAN_UNSEEN)
			continue;
		size_t length = encodeRecord(line, record);
		if (!writeStream(file, line, length))
			return FALSE;
	}
	return TRUE;
}

BOOL writeLibraryRecords(struct FileStream *file)
{
	return writeLibraryRecordsWith(file, NULL, NULL);
}
