/* Codec for the library snapshot, game data backups and their semicolon-delimited game rows. */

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
#include "textUtilities.h"

/*
 * Every row has these fields. Text is quoted with each literal quote doubled. Publisher, Developer
 * and the clear mask live in the game's metadata, so their columns have no record offset.
 */
enum { ROW_FIELDS = 16, COL_PUBLISHER = 2, COL_DEVELOPER = 3, COL_CLEARED = ROW_FIELDS - 1 };
#define TEXT_COLUMN(field) { offsetof(struct GameRecord, field), sizeof(((struct GameRecord *)0)->field) }
#define NUMBER_COLUMN(field) { offsetof(struct GameRecord, field), 0 }
static const struct { unsigned short offset, capacity; } columns[ROW_FIELDS] = {
	TEXT_COLUMN(customTitle), TEXT_COLUMN(genre), { 0, GAME_PUBLISHER_CAPACITY }, { 0, GAME_DEVELOPER_CAPACITY },
	NUMBER_COLUMN(year), NUMBER_COLUMN(players), TEXT_COLUMN(chipset), TEXT_COLUMN(title), TEXT_COLUMN(path),
	NUMBER_COLUMN(instance), NUMBER_COLUMN(deleted), NUMBER_COLUMN(favourite), NUMBER_COLUMN(hidden),
	NUMBER_COLUMN(playCount), NUMBER_COLUMN(recentlyPlayed), { 0, 0 }
};
#undef NUMBER_COLUMN
#undef TEXT_COLUMN

/*
 * Seven text fields with every byte doubled inside their quotes, eight signed 32-bit numbers,
 * the clear mask, the delimiters, CRLF and NUL.
 */
enum {
	CSV_LINE_SIZE = 2 * (2 * GAME_TITLE_CAPACITY + GAME_GENRE_CAPACITY + GAME_PATH_CAPACITY +
		GAME_CHIPSET_CAPACITY + GAME_PUBLISHER_CAPACITY + GAME_DEVELOPER_CAPACITY) +
		8 * 11 + 3 + (ROW_FIELDS - 1) + 2 + 1
};

BOOL csvFieldIsSafe(const char *value)
{
	/* A line ends a row, so a value cannot hold one. */
	for (; *value; value++)
		if (*value == '\r' || *value == '\n')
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

/* Decimal digits after an optional minus sign, within a signed 32-bit number. */
static BOOL parseRowNumber(const char *text, int *number)
{
	BOOL negative = *text == '-';
	text += negative;
	/* The first digit fits without an overflow check. Most flags end there. */
	unsigned int value = (unsigned char)*text++ - '0';
	if (value > 9)
		return FALSE;
	while (*text)
	{
		unsigned int digit = (unsigned char)*text++ - '0';
		if (digit > 9 || value > INT_MAX / 10u || (value == INT_MAX / 10u && digit > INT_MAX % 10u + negative))
			return FALSE;
		value = value * 10u + digit;
	}
	*number = negative ? (int)(0u - value) : (int)value;
	return TRUE;
}

/*
 * Split a row in place into its fields, without the quotes or the doubling of a text field.
 * A semicolon inside quotes is part of the text. FALSE unless the row has exactly every field.
 */
static BOOL splitRow(char *in, const char *afterRow, char **fields)
{
	for (unsigned column = 0; column < ROW_FIELDS; column++)
	{
		char *out;
		if (columns[column].capacity)
		{
			if (*in++ != '"')
				return FALSE;
			/* Unescaped text is already in place. Compact only after a doubled quote. */
			fields[column] = in;
			while (*in != '"')
			{
				if (!*in || *in == '\r')
					return FALSE;
				in++;
			}
			out = in++;
			while (*in == '"')
			{
				*out++ = *in++;
				while (*in != '"')
				{
					if (!*in || *in == '\r')
						return FALSE;
					*out++ = *in++;
				}
				in++;
			}
		}
		else
		{
			out = fields[column] = in;
			while (*in && *in != ';' && *in != '"')
				out = ++in;
		}
		char end = *in++;
		*out = '\0';
		if (end != (column == COL_CLEARED ? '\0' : ';'))
			return FALSE;
	}
	/* Reject an embedded NUL that ended the last field early. */
	return in == afterRow;
}

static char *csvNumber(char *out, int value);
static char *csvText(char *out, const char *text);

const char librarySnapshotMarker[] = LIBRARY_SNAPSHOT_MARKER "\n";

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

/* Encode one native game line, including its line feed. Return its length, or 0 for a value with a line break. */
static size_t encodeRecord(char *line, const struct GameRecord *record)
{
	char *p = line;
	const struct GameMetadata *metadata = record->metadata;
	for (size_t i = 0; i < ROW_FIELDS; ++i)
	{
		const char *source = (const char *)record + columns[i].offset;
		if (i == COL_PUBLISHER)
			p = csvText(p, metadataPublisher(metadata));
		else if (i == COL_DEVELOPER)
			p = csvText(p, metadataDeveloper(metadata));
		else if (i == COL_CLEARED)
			p = csvNumber(p, metadata ? metadata->cleared : 0);
		else if (columns[i].capacity)
			p = csvText(p, source);
		else
			p = csvNumber(p, *(const int *)source);
		if (!p)
			return 0;
	}
	p[-1] = '\n';
	return p - line;
}

const char gameDataBackupMarker[] = GAME_DATA_BACKUP_MARKER "\n";

/*
 * Without take, the file starts with the snapshot marker and its locations, and rows join the
 * live library. A backup starts with its marker line and each row must encode back to its
 * exact line.
 */
static int readRows(struct FileStream *file, BOOL *skippedRows, struct RepositoryDirectory **locations,
	TakeLibraryRow take, void *context)
{
	char *line = malloc(take ? 2 * CSV_LINE_SIZE : CSV_LINE_SIZE);
	if (!line)
		return ENOMEM;

	char *original = line + CSV_LINE_SIZE;
	struct RepositoryDirectory *loaded = NULL;
	int length = readStreamLineLength(file, line, CSV_LINE_SIZE);
	int error = !length || strcmp(line, take ? gameDataBackupMarker : librarySnapshotMarker) ? EIO :
		take ? 0 : readLocations(file, &loaded);
	for (length = error ? 0 : readStreamLineLength(file, line, CSV_LINE_SIZE); length;
		length = readStreamLineLength(file, line, CSV_LINE_SIZE))
	{
		if (length == CSV_LINE_SIZE - 1 && line[length - 1] != '\n')
		{
			/* A full buffer is a complete row only at the end of the file. A row that ends right
			 * after it is too long, but the next row is kept. */
			int next = readStreamByte(file);
			if (next != FILE_STREAM_END || streamFailed(file))
			{
				if (next != '\n' && next != FILE_STREAM_END)
					skipStreamLine(file);
				goto skip;
			}
		}
		size_t size = length;
		if (take)
			memcpy(original, line, size);
		/* A row ends in LF, or in CRLF when read from a snapshot. */
		if (line[length - 1] == '\n' && --length && line[length - 1] == '\r')
			length--;
		line[length] = '\0';
		/* Startup skips blank lines. A backup has none. */
		if (!length)
		{
			if (take)
				goto skip;
			continue;
		}

		char *fields[ROW_FIELDS];
		int cleared = 0;
		if (!splitRow(line, line + length + 1, fields) || !parseRowNumber(fields[COL_CLEARED], &cleared) ||
			(unsigned int)cleared > GAME_CLEAR_ALL || strlen(fields[COL_PUBLISHER]) >= GAME_PUBLISHER_CAPACITY ||
			strlen(fields[COL_DEVELOPER]) >= GAME_DEVELOPER_CAPACITY)
			goto skip;

		struct GameRecord *node = newGameRecord();
		if (!node)
		{
			error = ENOMEM;
			break;
		}
		for (size_t i = 0; i < COL_CLEARED; ++i)
		{
			char *destination = (char *)node + columns[i].offset;
			if (!columns[i].offset)
				continue;
			if (columns[i].capacity ? strlen(fields[i]) >= columns[i].capacity :
				!parseRowNumber(fields[i], (int *)destination))
			{
				freeGameRecord(node);
				goto skip;
			}
			if (columns[i].capacity)
				strcpy(destination, fields[i]);
		}
		const char *publisher = fields[COL_PUBLISHER], *developer = fields[COL_DEVELOPER];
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

static BOOL writeLocationPath(struct FileStream *file, const char *tag, const char *path)
{
	return csvFieldIsSafe(path) && writeStream(file, tag, 1) && writeStream(file, path, strlen(path)) &&
		writeStream(file, "\n", 1);
}

BOOL writeLibraryLocations(struct FileStream *file, const struct RepositoryDirectory *entry)
{
	if (!writeStream(file, librarySnapshotMarker, sizeof(librarySnapshotMarker) - 1))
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
	for (; *text; *out++ = *text++)
		if (*text == '"')
			*out++ = '"';
		else if (*text == '\r' || *text == '\n')
			return NULL;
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
		/* A line break in any value, also one found by a scan, fails the save before it is promoted. */
		size_t length = encodeRecord(line, record);
		if (!length || !writeStream(file, line, length))
			return FALSE;
	}
	return TRUE;
}
