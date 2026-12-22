#define SCAN_BENCH_DRAWER "SYS:ScanBench/"
#define SNAPSHOT_NAME "games_data.snapshot"
#define SNAPSHOT_SAVE_DRAWER ".games_data.snapshot-save"
#define SNAPSHOT_MAGIC "GRWBLIB\3"
#define EMPTY_SNAPSHOT_BYTES SNAPSHOT_MAGIC "\0\0\0\0"
#define CSV_BACKUP_MARKER "GameRunWB game data 1\n"
#define SCAN_BENCH_LIST SCAN_BENCH_DRAWER SNAPSHOT_NAME

/* Small independent readers for the native input drivers. */
static inline BOOL readSnapshotHeader(FILE *file)
{
	char marker[sizeof(SNAPSHOT_MAGIC) - 1];
	return fread(marker, 1, sizeof(marker), file) == sizeof(marker) && !memcmp(marker, SNAPSHOT_MAGIC, sizeof(marker));
}

/* Read a sized frame. Return its size, 0 for the empty frame that ends a section, or -1. */
static inline int readSnapshotFrame(FILE *file, unsigned char *frame, size_t capacity)
{
	unsigned char size[2];
	if (fread(size, 1, sizeof(size), file) != sizeof(size))
		return -1;
	unsigned int length = (unsigned int)size[0] << 8 | size[1];
	return length <= capacity && fread(frame, 1, length, file) == length ? (int)length : -1;
}

/* Step over a text and its NUL, copying it when text is set. */
static inline BOOL copySnapshotField(const unsigned char **cursor, const unsigned char *end,
	char *text, size_t capacity)
{
	const unsigned char *start = *cursor, *nul = memchr(start, 0, end - start);
	if (!nul || (size_t)(nul - start) >= capacity)
		return FALSE;
	*cursor = nul + 1;
	if (text)
		memcpy(text, start, nul + 1 - start);
	return TRUE;
}

static inline int readSnapshotLocation(FILE *file, char *entered)
{
	unsigned char frame[512];
	int length = readSnapshotFrame(file, frame, sizeof(frame));
	if (length <= 0)
		return length;
	const unsigned char *in = frame, *end = frame + length;
	return copySnapshotField(&in, end, entered, 256) && *entered && copySnapshotField(&in, end, NULL, 256) &&
		in == end ? 1 : -1;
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
	char genre[32], title[128], path[256];
	/* Present columns other than the title and the path. */
	unsigned int fields;
	LONG playCount;
};

/* The rank, the presence mask, then the present columns in backup order. */
static inline int readSnapshotRow(FILE *file, struct SnapshotRow *row)
{
	unsigned char buffer[1000];
	int length = readSnapshotFrame(file, buffer, sizeof(buffer));
	if (!length)
		return fgetc(file) == EOF && !ferror(file) ? 0 : -1;
	if (length < 4)
		return -1;
	unsigned int present = (unsigned int)buffer[2] << 8 | buffer[3];
	const unsigned char *in = buffer + 4, *end = buffer + length;
	row->fields = present & ~0x180u;
	row->genre[0] = row->title[0] = row->path[0] = '\0';
	row->playCount = 0;
	for (unsigned int column = 0; column < 16; column++)
	{
		if (!(present & (1u << column)))
			continue;
		if (column < 4 || (column >= 6 && column <= 8))
		{
			char *text = column == 1 ? row->genre : column == 7 ? row->title : column == 8 ? row->path : NULL;
			size_t capacity = column == 1 ? sizeof(row->genre) : column == 8 ? sizeof(row->path) : sizeof(row->title);
			if (!copySnapshotField(&in, end, text, capacity))
				return -1;
			continue;
		}
		if (end - in < 4)
			return -1;
		if (column == 13)
			row->playCount = (LONG)((ULONG)in[0] << 24 | (ULONG)in[1] << 16 | (ULONG)in[2] << 8 | in[3]);
		in += 4;
	}
	return in == end ? 1 : -1;
}
