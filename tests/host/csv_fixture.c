/*
 * Readable CSV form of a library snapshot for host checks: the marker line, a P and a D line for
 * each scan location, a line with @, then one row per game in the backup's column format.
 */
#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "csv_fixture.h"
#include "library_games.h"
#include "repository_draft.h"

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

int readCsvFixture(struct FileStream *file, BOOL *skippedRows, struct RepositoryDirectory **locations)
{
	char *line = malloc(CSV_LINE_SIZE);
	if (!line)
		return ENOMEM;

	struct RepositoryDirectory *loaded = NULL;
	int length = readStreamLineLength(file, line, CSV_LINE_SIZE);
	int error = !length || strcmp(line, CSV_FIXTURE_MARKER "\n") ? EIO :
		readLocations(file, &loaded);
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
		/* A row ends in LF, or in CRLF when read from a snapshot. */
		if (line[length - 1] == '\n' && --length && line[length - 1] == '\r')
			length--;
		line[length] = '\0';
		if (!length)
			continue;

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
		if (!node->genre[0])
			strcpy(node->genre, "Unknown");
		gameLibraryAppend(&liveGameLibrary, node);
		continue;
	skip:
		*skippedRows = TRUE;
	}

	free(line);
	if (!error && streamFailed(file))
		error = EIO;
	if (!error)
		*locations = loaded;
	else
		freeNativeRepositories(loaded);
	return error;
}

static BOOL lineIsSafe(const char *value)
{
	return !strpbrk(value, "\r\n");
}

static BOOL writeLocationPath(struct FileStream *file, const char *tag, const char *path)
{
	return lineIsSafe(path) && writeStream(file, tag, 1) && writeStream(file, path, strlen(path)) &&
		writeStream(file, "\n", 1);
}

BOOL writeCsvFixtureLocations(struct FileStream *file, const struct RepositoryDirectory *entry)
{
	if (!writeStream(file, CSV_FIXTURE_MARKER "\n", sizeof(CSV_FIXTURE_MARKER)))
		return FALSE;
	for (; entry; entry = entry->next)
		if (!writeLocationPath(file, "P", entry->path) || !writeLocationPath(file, "D", entry->resolved))
			return FALSE;
	return writeStream(file, "@\n", 2);
}

static BOOL writeText(struct FileStream *file, const char *text)
{
	for (; *text; text++)
		if (!writeStream(file, text, 1) || (*text == '"' && !writeStream(file, text, 1)))
			return FALSE;
	return TRUE;
}

BOOL writeCsvFixtureRows(struct FileStream *file, UpdateLibraryRow update, void *context)
{
	for (const struct GameRecord *entry = liveGameLibrary.first; entry; entry = entry->next)
	{
		const struct GameRecord *game = update ? update(entry, context) : entry;
		if (!game || game->deleted == GAME_SCAN_UNSEEN)
			continue;
		for (int i = 0; i < ROW_FIELDS; i++)
		{
			const char *text = (const char *)game + columns[i].offset;
			if (i == COL_PUBLISHER || i == COL_DEVELOPER)
				text = i == COL_PUBLISHER ? gamePublisher(game) : metadataDeveloper(game->metadata);
			int number = game->metadata ? game->metadata->cleared : 0;
			if (columns[i].offset)
				memcpy(&number, text, sizeof(number));
			char digits[16];
			snprintf(digits, sizeof(digits), "%d", number);
			BOOL quoted = columns[i].capacity != 0;
			if (quoted ? !lineIsSafe(text) || !writeStream(file, "\"", 1) || !writeText(file, text) || !writeStream(file, "\"", 1) :
				!writeStream(file, digits, strlen(digits)))
				return FALSE;
			if (!writeStream(file, i == COL_CLEARED ? "\n" : ";", 1))
				return FALSE;
		}
	}
	return TRUE;
}
