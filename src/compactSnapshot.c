/* Versioned, length-prefixed library snapshots in saved-library order. */
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include "asciiText.h"
#include "fileStream.h"
#include "gameList.h"
#include "libraryCodec.h"
#include "libraryGames.h"
#include "repositoryDraft.h"

static const unsigned char compactMarker[] = { 'G', 'R', 'W', 'B', 'L', 'I', 'B', 2 };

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

static int readCompactRanks(struct FileStream *file, struct GameRecord *game, size_t count)
{
	int marker = readStreamByte(file);
	if (marker == 1 && count >= 2 && count <= MAX_SNAPSHOT_TITLE_RANKS)
	{
		unsigned char bytes[512];
		while (count)
		{
			size_t batch = count < sizeof(bytes) / 2 ? count : sizeof(bytes) / 2;
			if (!readStreamBytes(file, bytes, 2 * batch))
				return EIO;
			for (size_t i = 0; game && i < batch; i++, game = game->next)
				game->titleRank = 1u + ((unsigned int)bytes[2 * i] << 8 | bytes[2 * i + 1]);
			count -= batch;
		}
	}
	else if (marker != 0)
		return EIO;
	return readStreamByte(file) == FILE_STREAM_END && !streamFailed(file) ? 0 : EIO;
}

static int readCompactRows(struct FileStream *file, BOOL *skippedRows)
{
	unsigned char row[MAX_PAYLOAD], lengthBytes[2];
	struct GameRecord *previous = liveGameLibrary.last;
	size_t count = 0;
	while (readStreamBytes(file, lengthBytes, sizeof(lengthBytes)))
	{
		size_t length = (size_t)lengthBytes[0] << 8 | lengthBytes[1];
		if (!length)
			return readCompactRanks(file, *skippedRows ? NULL :
				(previous ? previous->next : liveGameLibrary.first), count);
		if (length > sizeof(row) || !readStreamBytes(file, row, length))
			return EIO;
		int result = decodeCompactRow(row, length);
		if (result == EINVAL)
			*skippedRows = TRUE;
		else if (result)
			return result;
		if (count <= MAX_SNAPSHOT_TITLE_RANKS)
			count++;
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

struct TitleKey
{
	struct GameRecord *record;
	const char *title;
	uint16_t ordinal, rank;
	BOOL ownsTitle;
};

struct SavedTitleRanks
{
	size_t count;
	struct TitleKey keys[];
};

static struct SavedTitleRanks *allocateTitleKeys(void)
{
	size_t count = 0;
	for (const struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
		if (++count > MAX_SNAPSHOT_TITLE_RANKS)
			return NULL;
	if (count < 2)
		return NULL;
	struct SavedTitleRanks *ranks = malloc(sizeof(*ranks) + count * sizeof(*ranks->keys));
	if (ranks)
		ranks->count = 0;
	return ranks;
}

static BOOL collectTitleKey(struct SavedTitleRanks *ranks, struct GameRecord *entry, const struct GameRecord *game)
{
	char buffer[GAME_TITLE_CAPACITY];
	const char *title = gameListTitle(game, buffer, sizeof(buffer));
	BOOL ownsTitle = game != entry || title == buffer;
	if (ownsTitle)
	{
		size_t length = strlen(title) + 1;
		char *copy = malloc(length);
		if (!copy)
			return FALSE;
		title = memcpy(copy, title, length);
	}
	size_t ordinal = ranks->count++;
	ranks->keys[ordinal] = (struct TitleKey){
		.record = entry, .title = title, .ordinal = ordinal, .ownsTitle = ownsTitle
	};
	return TRUE;
}

static int titleKeyOrder(const struct TitleKey *a, const struct TitleKey *b)
{
	int order = textOrder(a->title, b->title);
	if (order)
		return order;
	return (a->ordinal > b->ordinal) - (a->ordinal < b->ordinal);
}

/* The SDK's qsort invokes its comparator with the stack ABI. */
#if defined(__m68k__)
__attribute__((stkparm))
#endif
static int compareTitleKeys(const void *first, const void *second)
{
	return titleKeyOrder(first, second);
}

static BOOL reuseTitleRanks(struct SavedTitleRanks *ranks, struct TitleKey **ordered, BOOL *changed)
{
	for (size_t i = 0; i < ranks->count; i++)
	{
		struct TitleKey *key = &ranks->keys[i];
		size_t rank = key->record->titleRank - 1u;
		if (rank >= ranks->count || ordered[rank])
			return FALSE;
		ordered[rank] = key;
	}
	/* Close to sorted after an edit. Bound the work before sorting from scratch. */
	size_t remaining = ranks->count;
	for (size_t i = 1; i < ranks->count; i++)
	{
		struct TitleKey *key = ordered[i];
		size_t position = i;
		while (position && titleKeyOrder(ordered[position - 1], key) > 0)
		{
			if (!remaining)
				return FALSE;
			remaining--;
			ordered[position] = ordered[position - 1];
			position--;
		}
		if (position != i)
		{
			ordered[position] = key;
			*changed = TRUE;
		}
	}
	return TRUE;
}

void finishSavedTitleRanks(struct SavedTitleRanks *ranks, BOOL published)
{
	if (!ranks)
		return;
	for (size_t i = 0; i < ranks->count; i++)
	{
		if (published)
			ranks->keys[i].record->titleRank = 1u + ranks->keys[i].rank;
		if (ranks->keys[i].ownsTitle)
			free((void *)ranks->keys[i].title);
	}
	free(ranks);
}

static BOOL writeCompactRanks(struct FileStream *file, struct SavedTitleRanks *ranks,
	struct SnapshotTitleRanks *titleRanks)
{
	struct TitleKey **ordered = NULL;
	if (ranks && ranks->count >= 2)
		ordered = calloc(ranks->count, sizeof(*ordered) + 2);
	if (!ordered)
	{
		finishSavedTitleRanks(ranks, FALSE);
		return writeStream(file, "\0", 1);
	}

	BOOL changed = FALSE;
	BOOL reused = reuseTitleRanks(ranks, ordered, &changed);
	if (!reused)
	{
		qsort(ranks->keys, ranks->count, sizeof(*ranks->keys), compareTitleKeys);
		changed = TRUE;
	}
	unsigned char *bytes = (unsigned char *)(ordered + ranks->count);
	for (size_t i = 0; i < ranks->count; i++)
	{
		struct TitleKey *key = reused ? ordered[i] : &ranks->keys[i];
		size_t ordinal = key->ordinal;
		key->rank = i;
		bytes[2 * ordinal] = i >> 8;
		bytes[2 * ordinal + 1] = i;
	}
	BOOL written = writeStream(file, "\1", 1) && writeStream(file, bytes, 2 * ranks->count);
	free(ordered);
	if (written && titleRanks)
		titleRanks->writtenCount = ranks->count;
	if (written && changed && titleRanks)
		titleRanks->pending = ranks;
	else
		finishSavedTitleRanks(ranks, FALSE);
	return written;
}

static BOOL writeVerifiedRanks(struct FileStream *file)
{
	unsigned char bytes[512];
	size_t used = 0;
	if (!writeStream(file, "\1", 1))
		return FALSE;
	for (const struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
	{
		if (game->deleted == GAME_SCAN_UNSEEN)
			continue;
		unsigned int rank = game->titleRank - 1u;
		bytes[used++] = rank >> 8;
		bytes[used++] = rank;
		if (used == sizeof(bytes))
		{
			if (!writeStream(file, bytes, used))
				return FALSE;
			used = 0;
		}
	}
	return writeStream(file, bytes, used);
}

static BOOL writePlayHistoryRows(struct FileStream *file, struct SnapshotTitleRanks *titleRanks)
{
	size_t count = 0, expected = titleRanks->verifiedCount;
	BOOL valid = TRUE;
	for (const struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
	{
		if (game->deleted == GAME_SCAN_UNSEEN)
			continue;
		if (!writeCompactRow(file, game))
			return FALSE;
		count++;
		if (game->titleRank - 1u >= expected)
			valid = FALSE;
	}
	if (!writeStream(file, "\0\0", 2))
		return FALSE;
	if (!valid || count != expected)
		return writeStream(file, "\0", 1);
	if (!writeVerifiedRanks(file))
		return FALSE;
	titleRanks->writtenCount = count;
	return TRUE;
}

BOOL writeCompactLibrarySnapshot(struct FileStream *file, const struct RepositoryDirectory *locations,
	UpdateLibraryRow update, void *context, struct SnapshotTitleRanks *titleRanks)
{
	if (!writeStream(file, compactMarker, sizeof(compactMarker)) || !writeCompactLocations(file, locations))
		return FALSE;
	if (!update && titleRanks && titleRanks->verifiedCount)
		return writePlayHistoryRows(file, titleRanks);
	struct SavedTitleRanks *ranks = allocateTitleKeys();
	for (struct GameRecord *entry = liveGameLibrary.first; entry; entry = entry->next)
	{
		const struct GameRecord *game = update ? update(entry, context) : entry;
		if (!game || game->deleted == GAME_SCAN_UNSEEN)
			continue;
		if (!writeCompactRow(file, game))
			goto failed;
		if (ranks && !collectTitleKey(ranks, entry, game))
		{
			finishSavedTitleRanks(ranks, FALSE);
			ranks = NULL;
		}
	}
	if (writeStream(file, "\0\0", 2))
		return writeCompactRanks(file, ranks, titleRanks);
failed:
	finishSavedTitleRanks(ranks, FALSE);
	return FALSE;
}
