#define SCAN_BENCH_DRAWER "SYS:ScanBench/"
#define SNAPSHOT_NAME "games_data.snapshot"
#define SNAPSHOT_SAVE_DRAWER ".games_data.snapshot-save"
#define SNAPSHOT_MAGIC "GRWBLIB\2"
#define EMPTY_SNAPSHOT_BYTES SNAPSHOT_MAGIC "\0\0\0\0"
#define CSV_BACKUP_MARKER "GameRunWB game data 1\n"
#define SCAN_BENCH_LIST SCAN_BENCH_DRAWER SNAPSHOT_NAME

/* Small independent readers for the native input drivers. */
static inline BOOL readSnapshotHeader(FILE *file)
{
	char marker[sizeof(SNAPSHOT_MAGIC) - 1];
	return fread(marker, 1, sizeof(marker), file) == sizeof(marker) && !memcmp(marker, SNAPSHOT_MAGIC, sizeof(marker));
}

static inline int readSnapshotLocation(FILE *file, char *entered)
{
	int length = fgetc(file);
	if (length <= 0)
		return length == 0 ? 0 : -1;
	char resolved[255];
	if (fread(entered, 1, length, file) != (size_t)length)
		return -1;
	entered[length] = '\0';
	length = fgetc(file);
	return length >= 0 && fread(resolved, 1, length, file) == (size_t)length ? 1 : -1;
}

static inline BOOL skipSnapshotLocations(FILE *file)
{
	if (!readSnapshotHeader(file))
		return FALSE;
	char entered[256];
	int result;
	while ((result = readSnapshotLocation(file, entered)) > 0) { }
	return result == 0;
}

struct SnapshotRow
{
	char title[128], path[256];
	unsigned int fields;
	LONG playCount;
};

static inline BOOL copySnapshotField(const unsigned char **cursor, const unsigned char *end,
	char *text, size_t capacity)
{
	if (*cursor == end)
		return FALSE;
	unsigned int size = *(*cursor)++;
	if (size >= capacity || end - *cursor < size)
		return FALSE;
	if (text)
	{
		memcpy(text, *cursor, size);
		text[size] = '\0';
	}
	*cursor += size;
	return TRUE;
}

static inline int readSnapshotRow(FILE *file, struct SnapshotRow *row)
{
	unsigned char size[2], buffer[851];
	if (fread(size, 1, sizeof(size), file) != sizeof(size))
		return -1;
	unsigned int length = (unsigned int)size[0] << 8 | size[1];
	if (!length)
	{
		int marker = fgetc(file);
		if (marker == 1)
			while (fgetc(file) != EOF) { }
		else if (marker != 0 || fgetc(file) != EOF)
			return -1;
		return ferror(file) ? -1 : 0;
	}
	if (length < 2 || length > sizeof(buffer) || fread(buffer, 1, length, file) != length)
		return -1;
	row->fields = (unsigned int)buffer[0] << 8 | buffer[1];
	row->playCount = 0;
	const unsigned char *in = buffer + 2, *end = buffer + length;
	if (row->fields & 0xc000 || !copySnapshotField(&in, end, row->title, sizeof(row->title)) ||
	    !copySnapshotField(&in, end, row->path, sizeof(row->path)))
		return -1;
	for (unsigned int bit = 0; bit < 5; bit++)
		if ((row->fields & (1u << bit)) && !copySnapshotField(&in, end, NULL, 256))
			return -1;
	for (unsigned int bit = 5; bit < 13; bit++)
		if (row->fields & (1u << bit))
		{
			if (end - in < 4)
				return -1;
			if (bit == 11)
				row->playCount = (LONG)((ULONG)in[0] << 24 | (ULONG)in[1] << 16 | (ULONG)in[2] << 8 | in[3]);
			in += 4;
		}
	return end - in == ((row->fields & 0x2000) ? 1 : 0) ? 1 : -1;
}
