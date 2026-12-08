/* Codec for the library snapshot and its semicolon-delimited game records. */

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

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

int readLibrarySnapshot(struct FileStream *file, BOOL *skippedRows, struct RepositoryDirectory **locations)
{
	char *line = malloc(CSV_LINE_SIZE);
	if (!line)
		return ENOMEM;

	struct RepositoryDirectory *loaded = NULL;
	int error = 0;
	int length = readStreamLineLength(file, line, CSV_LINE_SIZE);
	if (length && line[0] == '@')
	{
		error = strcmp(line, locationHeader) ? EIO : readLocations(file, &loaded);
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
			if (skippedRows)
				*skippedRows = TRUE;
			continue;
		}
		if (memchr(line, '\0', length))
		{
			if (skippedRows)
				*skippedRows = TRUE;
			continue;
		}
		while (length && (line[length - 1] == '\n' || line[length - 1] == '\r'))
			line[--length] = '\0';
		if (!length)
			continue;

		char *next = line;
		char *fields[13];
		for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++)
			fields[i] = csvField(&next, FALSE);
		const char *publisher = "", *developer = "";
		int cleared = 0;
		if (!fields[8] || !readCredit(&next, &publisher, GAME_PUBLISHER_CAPACITY) ||
		    !readCredit(&next, &developer, GAME_DEVELOPER_CAPACITY))
		{
			if (skippedRows)
				*skippedRows = TRUE;
			continue;
		}

		if (next && *next)
		{
			BOOL quoted = *next == '"';
			char *mask = csvField(&next, FALSE);
			if (quoted || !*mask || !parseGameNumber(mask, &cleared) || cleared > GAME_CLEAR_ALL || (next && *next))
			{
				if (skippedRows)
					*skippedRows = TRUE;
				continue;
			}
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
		if (!node->genre[0])
			strcpy(node->genre, "Unknown");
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
		gameLibraryAppend(&liveGameLibrary, node);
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
		unsigned int quotient = magnitude / 10u;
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

static int savedMembership(int membership)
{
	/* An in-progress retarget encodes each row's pre-retarget membership. */
	if (membership == GAME_SCAN_UNSEEN || membership == GAME_SCAN_RETARGET_RESTORED)
		return GAME_DORMANT;
	if (membership == GAME_SCAN_RESTORED || membership == GAME_SCAN_RETARGET_SEEN)
		return GAME_SCANNED;
	return membership;
}

BOOL writeLibraryRecordsWith(struct FileStream *file, UpdateLibraryRow update, void *context)
{
	char line[CSV_LINE_SIZE];
	for (const struct GameRecord *entry = liveGameLibrary.first; entry; entry = entry->next)
	{
		const struct GameRecord *record = update ? update(entry, context) : entry;
		if (!record)
			continue;
		char *p = line;
		for (size_t i = 0; i < sizeof(columns) / sizeof(columns[0]); ++i)
		{
			const char *source = (const char *)record + columns[i].offset;
			if (columns[i].capacity)
				p = csvText(p, source);
			else
			{
				int value = *(const int *)source;
				if (columns[i].offset == offsetof(struct GameRecord, deleted))
					value = savedMembership(value);
				p = csvNumber(p, value);
			}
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
		size_t length = p - line;
		if (!writeStream(file, line, length))
			return FALSE;
	}
	return TRUE;
}

BOOL writeLibraryRecords(struct FileStream *file)
{
	return writeLibraryRecordsWith(file, NULL, NULL);
}
