/* One row codec for the binary library snapshot and the semicolon-delimited game data backup. */

#include <errno.h>
#include <limits.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "ascii_text.h"
#include "file_stream.h"
#include "format_text.h"
#include "library_codec.h"
#include "library_games.h"
#include "repository_draft.h"

/*
 * Columns in backup order, which is also the snapshot's presence bit order. A capacity marks text.
 * Publisher, Developer and the clear mask live in the game's metadata, so they have no record offset.
 */
enum { ROW_FIELDS = 16, COL_GENRE = 1, COL_PUBLISHER = 2, COL_CLEARED = ROW_FIELDS - 1 };
#define TEXT_COLUMN(field) { offsetof(struct GameRecord, field), sizeof(((struct GameRecord *)0)->field) }
#define NUMBER_COLUMN(field) { offsetof(struct GameRecord, field), 0 }
static const struct RowColumn { unsigned short offset, capacity; } columns[ROW_FIELDS] = {
	TEXT_COLUMN(customTitle), TEXT_COLUMN(genre), { 0, GAME_PUBLISHER_CAPACITY }, { 0, GAME_DEVELOPER_CAPACITY },
	NUMBER_COLUMN(year), NUMBER_COLUMN(players), TEXT_COLUMN(chipset), TEXT_COLUMN(title), TEXT_COLUMN(path),
	NUMBER_COLUMN(instance), NUMBER_COLUMN(deleted), NUMBER_COLUMN(favourite), NUMBER_COLUMN(hidden),
	NUMBER_COLUMN(playCount), NUMBER_COLUMN(recentlyPlayed), { 0, 0 }
};
#undef NUMBER_COLUMN
#undef TEXT_COLUMN

enum {
	TEXT_SIZE = 2 * GAME_TITLE_CAPACITY + GAME_GENRE_CAPACITY + GAME_PATH_CAPACITY +
		GAME_CHIPSET_CAPACITY + GAME_PUBLISHER_CAPACITY + GAME_DEVELOPER_CAPACITY,
	/* The title rank and the presence mask, then every text with its NUL and nine numbers. */
	ROW_HEADER = 4, FRAME_SIZE = ROW_HEADER + TEXT_SIZE + 9 * 4,
	/* Every byte doubled inside quotes, eight signed numbers, the mask, the delimiters, LF and NUL. */
	CSV_LINE_SIZE = 2 * TEXT_SIZE + 8 * 11 + 3 + ROW_FIELDS + 1
};

/* Snapshot numbers are big-endian, the native order. */
static inline int snapshotNumber(int value)
{
	_Static_assert(sizeof(int) == 4 && INT_MIN == -INT_MAX - 1, "32-bit signed library fields");
	return __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__ ? value : (int)__builtin_bswap32(value);
}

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

void freeNativeRepositories(struct RepositoryDirectory *list)
{
	while (list)
	{
		struct RepositoryDirectory *next = list->next;
		free(list);
		list = next;
	}
}

/* Copy text with its NUL, in either direction. Return the size, or 0 for a line break or no NUL within capacity. */
static __attribute__((noinline)) size_t copyRowText(char *out, const char *in, size_t capacity)
{
	const char *first = in;
	while (capacity--)
	{
		unsigned char byte = *in++;
		*out++ = byte;
		if (byte <= '\r')
		{
			if (!byte)
				return in - first;
			if (byte == '\r' || byte == '\n')
				break;
		}
	}
	return 0;
}

/* Unquote a backup text field and step over its delimiter. NULL when it is too long or unfinished. */
static const char *readQuoted(char *out, const char *in, size_t capacity)
{
	for (in++; capacity--; out++)
	{
		char byte = *in++;
		*out = byte;
		if (!byte)
			break;
		if (byte == '"' && *in++ != '"')
		{
			*out = '\0';
			return in;
		}
	}
	return NULL;
}

/*
 * Read a row that ends at end into a new game. The delimiters and number spelling of a backup
 * row are left to the caller, which encodes the game again. Without a game, *error is ENOMEM,
 * or EIO for a malformed row.
 */
static struct GameRecord *decodeRow(const char *in, const char *end, BOOL backup, int *error)
{
	struct GameRecord *game = newGameRecord();
	*error = ENOMEM;
	if (!game)
		return NULL;
	char credits[2][GAME_PUBLISHER_CAPACITY];
	int cleared = 0;
	credits[0][0] = credits[1][0] = '\0';
	unsigned int present = 0xffff;
	if (!backup)
	{
		if (end - in < ROW_HEADER)
			goto invalid;
		const unsigned char *header = (const unsigned char *)in;
		game->titleRank = header[0] << 8 | header[1];
		present = header[2] << 8 | header[3];
		in += ROW_HEADER;
	}
	for (unsigned int i = 0; present; present >>= 1, i++)
	{
		if (!(present & 1))
			continue;
		if (in >= end)
			goto invalid;
		const struct RowColumn *column = &columns[i];
		char *out = column->offset ? (char *)game + column->offset :
			i == COL_CLEARED ? (char *)&cleared : credits[i - COL_PUBLISHER];
		if (!column->capacity)
		{
			int number;
			if (backup)
			{
				long value;
				parseDecimal(in, &in, &value);
				number = value;
				in++;
			}
			else
			{
				if ((size_t)(end - in) < sizeof(number))
					goto invalid;
				__builtin_memcpy(&number, in, sizeof(number));
				number = snapshotNumber(number);
				in += sizeof(number);
			}
			*(int *)out = number;
		}
		else if (backup)
		{
			if (!(in = readQuoted(out, in, column->capacity)))
				goto invalid;
		}
		else
		{
			size_t size = copyRowText(out, in, column->capacity);
			if (!size)
				goto invalid;
			in += size;
		}
	}
	if (in != end || (unsigned int)cleared > GAME_CLEAR_ALL)
		goto invalid;
	if ((credits[0][0] || credits[1][0] || cleared) &&
		!(game->metadata = copyGameMetadata(credits[0], credits[1], cleared)))
		goto failed;
	*error = 0;
	return game;

invalid:
	*error = EIO;
failed:
	freeGameRecord(game);
	return NULL;
}

static char *putNumber(char *out, int value)
{
	/* Most numbers are flags. */
	if ((unsigned int)value < 10u)
	{
		*out++ = '0' + value;
		*out++ = ';';
		return out;
	}
	formatText(out, 13, "%ld;", (long)value);
	return out + strlen(out);
}

static char *putQuoted(char *out, const char *text)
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

static size_t frameRow(char *frame, size_t size)
{
	frame[0] = size >> 8;
	frame[1] = size;
	return size + 2;
}

/* Encode a snapshot frame, or a backup line with its LF and a NUL. Return its size, or 0 for a value
 * with a line break. */
static size_t encodeRow(char *row, const struct GameRecord *game, unsigned int rank, BOOL backup)
{
	const struct GameMetadata *metadata = game->metadata;
	unsigned int present = 0;
	char *out = backup ? row : row + 2 + ROW_HEADER;
	for (unsigned int i = 0; i < ROW_FIELDS; i++)
	{
		const struct RowColumn *column = &columns[i];
		const char *text = (const char *)game + column->offset;
		if (!column->capacity)
		{
			int number = i != COL_CLEARED ? *(const int *)text : metadata ? metadata->cleared : 0;
			if (backup)
				out = putNumber(out, number);
			else if (number)
			{
				present |= 1u << i;
				number = snapshotNumber(number);
				__builtin_memcpy(out, &number, sizeof(number));
				out += sizeof(number);
			}
			continue;
		}
		if (!column->offset)
			text = i == COL_PUBLISHER ? metadataPublisher(metadata) : metadataDeveloper(metadata);
		if (backup)
		{
			if (!(out = putQuoted(out, text)))
				return 0;
		}
		else if (*text && (i != COL_GENRE || strcmp(text, "Unknown")))
		{
			present |= 1u << i;
			size_t size = copyRowText(out, text, column->capacity);
			if (!size)
				return 0;
			out += size;
		}
	}
	if (backup)
	{
		out[-1] = '\n';
		*out = '\0';
		return out - row;
	}
	row[2] = rank >> 8;
	row[3] = rank;
	row[4] = present >> 8;
	row[5] = present;
	return frameRow(row, out - row - 2);
}

static BOOL writeRows(struct FileStream *file, UpdateLibraryRow update, void *context, BOOL backup)
{
	char row[CSV_LINE_SIZE];
	for (const struct GameRecord *entry = liveGameLibrary.first; entry; entry = entry->next)
	{
		const struct GameRecord *game = update ? update(entry, context) : entry;
		if (!game || game->deleted == GAME_SCAN_UNSEEN)
			continue;
		/* A line break in any value, also one found by a scan, fails the save before it is promoted. */
		size_t size = encodeRow(row, game, entry->titleRank, backup);
		if (!size || !writeStream(file, row, size))
			return FALSE;
	}
	return TRUE;
}

static const char snapshotMarker[] = LIBRARY_SNAPSHOT_MARKER;

BOOL writeLibrarySnapshot(struct FileStream *file, const struct RepositoryDirectory *location,
	UpdateLibraryRow update, void *context)
{
	if (!writeStream(file, snapshotMarker, sizeof(snapshotMarker) - 1))
		return FALSE;
	for (; location; location = location->next)
	{
		char frame[2 + 2 * GAME_PATH_CAPACITY];
		size_t entered = location->path[0] ? copyRowText(frame + 2, location->path, GAME_PATH_CAPACITY) : 0;
		size_t resolved = entered ? copyRowText(frame + 2 + entered, location->resolved, GAME_PATH_CAPACITY) : 0;
		if (!resolved || !writeStream(file, frame, frameRow(frame, entered + resolved)))
			return FALSE;
	}
	/* An empty frame ends each section. */
	return writeStream(file, "\0", 2) && writeRows(file, update, context, FALSE) && writeStream(file, "\0", 2);
}

/* Return the payload size, 0 at the end of a section, or a negative value. */
static int readFrame(struct FileStream *file, char *frame)
{
	int size = readStreamByte(file) * 256;
	size |= readStreamByte(file);
	if (size <= 0)
		return size;
	if (size > FRAME_SIZE || !readStreamBytes(file, frame, size))
		return -1;
	/* Stop copyRowText at the payload boundary even when a NUL is missing. */
	frame[size] = '\n';
	return size;
}

int readLibrarySnapshot(struct FileStream *file, BOOL *skippedRows, struct RepositoryDirectory **locations)
{
	char frame[FRAME_SIZE + 1];
	if (!readStreamBytes(file, frame, sizeof(snapshotMarker) - 1))
		return EIO;
	frame[sizeof(snapshotMarker) - 1] = '\0';
	if (strcmp(frame, snapshotMarker))
		return EIO;

	int size;
	while ((size = readFrame(file, frame)) > 0)
	{
		struct RepositoryDirectory *entry = calloc(1, sizeof(*entry));
		if (!entry)
			return ENOMEM;
		*locations = entry;
		locations = &entry->next;
		size_t entered = copyRowText(entry->path, frame, GAME_PATH_CAPACITY);
		size_t resolved = entered > 1 ? copyRowText(entry->resolved, frame + entered, GAME_PATH_CAPACITY) : 0;
		if (!resolved || entered + resolved != (size_t)size)
			return EIO;
	}
	if (size)
		return EIO;
	while ((size = readFrame(file, frame)) > 0)
	{
		int error;
		struct GameRecord *game = decodeRow(frame, frame + size, FALSE, &error);
		if (error == ENOMEM)
			return error;
		if (!game)
		{
			*skippedRows = TRUE;
			continue;
		}
		if (!game->genre[0])
			strcpy(game->genre, "Unknown");
		gameLibraryAppend(&liveGameLibrary, game);
	}
	return size || readStreamByte(file) != FILE_STREAM_END || streamFailed(file) ? EIO : 0;
}

static const char backupMarker[] = GAME_DATA_BACKUP_MARKER "\n";

BOOL writeLibraryBackup(struct FileStream *file, UpdateLibraryRow update, void *context)
{
	return writeStream(file, backupMarker, sizeof(backupMarker) - 1) && writeRows(file, update, context, TRUE);
}

int readLibraryBackup(struct FileStream *file, TakeLibraryRow take, void *context)
{
	char line[CSV_LINE_SIZE], encoded[CSV_LINE_SIZE];
	int error = readStreamLineLength(file, line, sizeof(line)) && !strcmp(line, backupMarker) ? 0 : EIO;
	int length;
	while (!error && (length = readStreamLineLength(file, line, sizeof(line))) > 0)
	{
		struct GameRecord *game = decodeRow(line, line + length, TRUE, &error);
		if (!game)
			break;
		/* Only the exact bytes the writer produces for a scanned or standalone game are accepted. */
		if (encodeRow(encoded, game, 0, TRUE) != (size_t)length || strcmp(line, encoded) || !gameIsActive(game))
		{
			freeGameRecord(game);
			return EIO;
		}
		if (!game->genre[0])
			strcpy(game->genre, "Unknown");
		error = take(game, context);
	}
	return !error && streamFailed(file) ? EIO : error;
}
