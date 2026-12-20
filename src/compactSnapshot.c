/* Versioned, length-prefixed library snapshots in saved-library order. */
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "fileStream.h"
#include "libraryCodec.h"
#include "libraryGames.h"
#include "repositoryDraft.h"

static const unsigned char compactMarker[] = { 'G', 'R', 'W', 'B', 'L', 'I', 'B', 1 };

enum {
	CUSTOM_TITLE = 1u << 0, GENRE = 1u << 1, PUBLISHER = 1u << 2,
	DEVELOPER = 1u << 3, CHIPSET = 1u << 4, FIRST_NUMBER = 5,
	CLEARED = 1u << 13, RESERVED = 3u << 14,
	MAX_PAYLOAD = 2 + 2 * GAME_TITLE_CAPACITY + GAME_PATH_CAPACITY + GAME_GENRE_CAPACITY +
		GAME_CHIPSET_CAPACITY + GAME_PUBLISHER_CAPACITY + GAME_DEVELOPER_CAPACITY + 8 * 4 + 1
};

static const unsigned short numberOffsets[] = {
	offsetof(struct GameRecord, year), offsetof(struct GameRecord, players),
	offsetof(struct GameRecord, instance), offsetof(struct GameRecord, deleted),
	offsetof(struct GameRecord, favourite), offsetof(struct GameRecord, hidden),
	offsetof(struct GameRecord, playCount), offsetof(struct GameRecord, recentlyPlayed)
};

static BOOL copyCheckedText(char *out, const unsigned char *in, size_t length)
{
	while (length--)
	{
		unsigned char byte = *in++;
		if (!byte || byte == '\r' || byte == '\n')
			return FALSE;
		*out++ = (char)byte;
	}
	*out = '\0';
	return TRUE;
}

static BOOL takeText(const unsigned char **cursor, const unsigned char *end, char *out, size_t capacity)
{
	if (*cursor == end)
		return FALSE;
	const unsigned char *in = *cursor;
	size_t length = *in++;
	if (length >= capacity || (size_t)(end - in) < length || !copyCheckedText(out, in, length))
		return FALSE;
	*cursor = in + length;
	return TRUE;
}

static BOOL takeNumber(const unsigned char **cursor, const unsigned char *end, int *out)
{
	_Static_assert(sizeof(int) == sizeof(uint32_t) && INT_MIN == -INT_MAX - 1, "32-bit signed library fields");
	const unsigned char *in = *cursor;
	if (end - in < 4)
		return FALSE;
	uint32_t bits = ((uint32_t)in[0] << 24) | ((uint32_t)in[1] << 16) | ((uint32_t)in[2] << 8) | in[3];
	memcpy(out, &bits, sizeof(bits));
	*cursor = in + 4;
	return TRUE;
}

static BOOL readLocationText(struct FileStream *file, char *out, int length)
{
	return length >= 0 && length < GAME_PATH_CAPACITY && readStreamBytes(file, out, length) &&
		copyCheckedText(out, (const unsigned char *)out, length);
}

static int readCompactLocations(struct FileStream *file, struct RepositoryDirectory **tail)
{
	int length;
	while ((length = readStreamByte(file)) > 0)
	{
		struct RepositoryDirectory *entry = calloc(1, sizeof(*entry));
		if (!entry)
			return ENOMEM;
		if (!readLocationText(file, entry->path, length) ||
			!readLocationText(file, entry->resolved, readStreamByte(file)))
		{
			free(entry);
			return EIO;
		}
		*tail = entry;
		tail = &entry->next;
	}
	return length == 0 ? 0 : EIO;
}

/* Return EINVAL for a malformed payload whose outer frame was read completely. */
static int decodeCompactRow(const unsigned char *row, size_t length)
{
	if (length < 2)
		return EINVAL;
	unsigned int fields = (unsigned int)row[0] << 8 | row[1];
	if (fields & RESERVED)
		return EINVAL;
	const unsigned char *in = row + 2, *end = row + length;
	struct GameRecord *game = newGameRecord();
	if (!game)
		return ENOMEM;

	if (!takeText(&in, end, game->title, sizeof(game->title)) ||
		!takeText(&in, end, game->path, sizeof(game->path)))
		goto invalid;
	if (fields)
	{
		char publisher[GAME_PUBLISHER_CAPACITY] = "", developer[GAME_DEVELOPER_CAPACITY] = "";
		if (((fields & CUSTOM_TITLE) && !takeText(&in, end, game->customTitle, sizeof(game->customTitle))) ||
			((fields & GENRE) && !takeText(&in, end, game->genre, sizeof(game->genre))) ||
			((fields & PUBLISHER) && !takeText(&in, end, publisher, sizeof(publisher))) ||
			((fields & DEVELOPER) && !takeText(&in, end, developer, sizeof(developer))) ||
			((fields & CHIPSET) && !takeText(&in, end, game->chipset, sizeof(game->chipset))))
			goto invalid;
		const unsigned short *offset = numberOffsets;
		for (unsigned int numbers = (fields >> FIRST_NUMBER) & 0xff; numbers; numbers >>= 1, offset++)
			if ((numbers & 1) && !takeNumber(&in, end, (int *)((char *)game + *offset)))
				goto invalid;
		unsigned int cleared = 0;
		if (fields & CLEARED)
		{
			if (in == end || *in > GAME_CLEAR_ALL)
				goto invalid;
			cleared = *in++;
		}
		if (in == end && (*publisher || *developer || cleared))
		{
			game->metadata = copyGameMetadata(publisher, developer, cleared);
			if (!game->metadata)
			{
				freeGameRecord(game);
				return ENOMEM;
			}
		}
	}
	if (in != end)
		goto invalid;
	if (!game->genre[0])
		strcpy(game->genre, "Unknown");
	gameLibraryAppend(&liveGameLibrary, game);
	return 0;

invalid:
	freeGameRecord(game);
	return EINVAL;
}

static int readCompactRows(struct FileStream *file, BOOL *skippedRows)
{
	unsigned char row[MAX_PAYLOAD], lengthBytes[2];
	while (readStreamBytes(file, lengthBytes, sizeof(lengthBytes)))
	{
		size_t length = (size_t)lengthBytes[0] << 8 | lengthBytes[1];
		if (!length)
			return readStreamByte(file) == FILE_STREAM_END && !streamFailed(file) ? 0 : EIO;
		if (length > sizeof(row) || !readStreamBytes(file, row, length))
			return EIO;
		int result = decodeCompactRow(row, length);
		if (result == EINVAL)
			*skippedRows = TRUE;
		else if (result)
			return result;
	}
	return EIO;
}

int readCompactLibrarySnapshot(struct FileStream *file, BOOL *skippedRows, struct RepositoryDirectory **locations)
{
	unsigned char marker[sizeof(compactMarker)];
	if (!readStreamBytes(file, marker, sizeof(marker)) || memcmp(marker, compactMarker, sizeof(marker)))
		return EIO;
	struct RepositoryDirectory *loaded = NULL;
	int error = readCompactLocations(file, &loaded);
	if (!error)
		error = readCompactRows(file, skippedRows);
	if (error)
		freeNativeRepositories(loaded);
	else
		*locations = loaded;
	return error;
}

/* Each text capacity includes the NUL, which the snapshot replaces with a length byte. */
static unsigned char *putText(unsigned char *out, const char *text, size_t capacity)
{
	unsigned char *length = out++;
	unsigned char *first = out;
	for (size_t i = 0; i < capacity; i++)
	{
		unsigned char byte = (unsigned char)text[i];
		if (!byte)
		{
			*length = out - first;
			return out;
		}
		if (i == capacity - 1 || byte == '\r' || byte == '\n')
			break;
		*out++ = byte;
	}
	return NULL;
}

static BOOL writeCompactLocations(struct FileStream *file, const struct RepositoryDirectory *entry)
{
	unsigned char names[2 * GAME_PATH_CAPACITY];
	for (; entry; entry = entry->next)
	{
		if (!entry->path[0])
			return FALSE;
		unsigned char *out = putText(names, entry->path, sizeof(entry->path));
		if (!out || !(out = putText(out, entry->resolved, sizeof(entry->resolved))) ||
			!writeStream(file, names, out - names))
			return FALSE;
	}
	return writeStream(file, "\0", 1);
}

static BOOL writeCompactRow(struct FileStream *file, const struct GameRecord *game)
{
	unsigned char frame[2 + MAX_PAYLOAD];
	unsigned char *out = putText(frame + 4, game->title, sizeof(game->title));
	if (!out || !(out = putText(out, game->path, sizeof(game->path))))
		return FALSE;

	const struct GameMetadata *metadata = game->metadata;
	const struct { const char *text; size_t capacity; unsigned int bit; } texts[] = {
		{ game->customTitle, sizeof(game->customTitle), CUSTOM_TITLE },
		{ !strcmp(game->genre, "Unknown") ? "" : game->genre, sizeof(game->genre), GENRE },
		{ metadataPublisher(metadata), GAME_PUBLISHER_CAPACITY, PUBLISHER },
		{ metadataDeveloper(metadata), GAME_DEVELOPER_CAPACITY, DEVELOPER },
		{ game->chipset, sizeof(game->chipset), CHIPSET },
	};
	unsigned int fields = 0;
	for (size_t i = 0; i < sizeof(texts) / sizeof(*texts); i++)
		if (*texts[i].text)
		{
			out = putText(out, texts[i].text, texts[i].capacity);
			if (!out)
				return FALSE;
			fields |= texts[i].bit;
		}
	for (size_t i = 0; i < sizeof(numberOffsets) / sizeof(*numberOffsets); i++)
	{
		uint32_t value = *(const int *)((const char *)game + numberOffsets[i]);
		if (!value)
			continue;
		fields |= 1u << (FIRST_NUMBER + i);
		*out++ = value >> 24;
		*out++ = value >> 16;
		*out++ = value >> 8;
		*out++ = value;
	}
	if (metadata && metadata->cleared)
	{
		if (metadata->cleared > GAME_CLEAR_ALL)
			return FALSE;
		fields |= CLEARED;
		*out++ = metadata->cleared;
	}
	size_t length = out - (frame + 2);
	frame[0] = length >> 8;
	frame[1] = length;
	frame[2] = fields >> 8;
	frame[3] = fields;
	return writeStream(file, frame, out - frame);
}

BOOL writeCompactLibrarySnapshot(struct FileStream *file, const struct RepositoryDirectory *locations,
	UpdateLibraryRow update, void *context)
{
	if (!writeStream(file, compactMarker, sizeof(compactMarker)) || !writeCompactLocations(file, locations))
		return FALSE;
	for (const struct GameRecord *entry = liveGameLibrary.first; entry; entry = entry->next)
	{
		const struct GameRecord *game = update ? update(entry, context) : entry;
		if (game && game->deleted != GAME_SCAN_UNSEEN && !writeCompactRow(file, game))
			return FALSE;
	}
	return writeStream(file, "\0\0", 2);
}
