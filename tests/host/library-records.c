/* Host tool for comparing saved libraries after decoding. */

#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "library-records-file.h"
#include "libraryGames.h"

#include "../library-record-dump.h"

enum {
	REQUIRED_FIELDS = 13, RECORD_FIELDS = 16,
	/* Four characters per escaped byte, eight signed decimals, a clear mask and 15 tabs. */
	RECORD_LINE_SIZE = 4 * (2 * (GAME_TITLE_CAPACITY - 1) + GAME_GENRE_CAPACITY - 1
	                       + GAME_PATH_CAPACITY - 1 + GAME_CHIPSET_CAPACITY - 1
	                       + GAME_PUBLISHER_CAPACITY - 1 + GAME_DEVELOPER_CAPACITY - 1) + 8 * 11 + 3 + 15 + 1
};

static BOOL parseNumber(const char *text, int *value)
{
	const char *digits = text + (*text == '-');
	if (!*digits || (*digits == '0' && (*text == '-' || digits[1])))
		return FALSE;
	size_t length = strspn(digits, "0123456789");
	if (!length || length > 10 || digits[length])
		return FALSE;
	errno = 0;
	intmax_t number = strtoimax(text, NULL, 10);
	if (errno || number < INT32_MIN || number > INT32_MAX || number < INT_MIN || number > INT_MAX)
		return FALSE;
	*value = (int)number;
	return TRUE;
}

static int hexDigit(char byte)
{
	if (byte >= '0' && byte <= '9')
		return byte - '0';
	if (byte >= 'a' && byte <= 'f')
		return byte - 'a' + 10;
	return -1;
}

static BOOL parseText(const char *text, char *value, size_t capacity)
{
	unsigned char *out = (unsigned char *)value;
	size_t length = 0;
	while (*text)
	{
		unsigned char byte = *text++;
		if (byte == '\\')
		{
			if (text[0] != 'x' || !text[1] || !text[2])
				return FALSE;
			int high = hexDigit(text[1]);
			int low = hexDigit(text[2]);
			if (high < 0 || low < 0)
				return FALSE;
			byte = (unsigned char)(16 * high + low);
			text += 3;
		}
		else if (byte < 0x20 || byte > 0x7e)
			return FALSE;
		if (!byte || length == capacity - 1)
			return FALSE;
		out[length++] = byte;
	}
	out[length] = '\0';
	return TRUE;
}

static BOOL appendNormalizedRecord(char *line)
{
	char *fields[RECORD_FIELDS] = {line};
	size_t count = 1;
	for (; count < RECORD_FIELDS; count++)
	{
		char *tab = strchr(fields[count - 1], '\t');
		if (!tab)
			break;
		*tab = '\0';
		fields[count] = tab + 1;
	}
	if (count < REQUIRED_FIELDS || strchr(fields[count - 1], '\t'))
		return FALSE;

	struct GameRecord record = {0};
	char company[GAME_PUBLISHER_CAPACITY] = "", studio[GAME_DEVELOPER_CAPACITY] = "";
	int cleared = 0;
	if (!parseNumber(fields[0], &record.instance) ||
	    !parseText(fields[1], record.title, sizeof(record.title)) ||
	    !parseText(fields[2], record.genre, sizeof(record.genre)) ||
	    !parseText(fields[3], record.path, sizeof(record.path)) ||
	    !parseNumber(fields[4], &record.favourite) ||
	    !parseNumber(fields[5], &record.playCount) ||
	    !parseNumber(fields[6], &record.recentlyPlayed) ||
	    !parseNumber(fields[7], &record.hidden) ||
	    !parseNumber(fields[8], &record.deleted) ||
	    !parseText(fields[9], record.customTitle, sizeof(record.customTitle)) ||
	    !parseNumber(fields[10], &record.year) ||
	    !parseNumber(fields[11], &record.players) ||
	    !parseText(fields[12], record.chipset, sizeof(record.chipset)) ||
	    (fields[13] && !parseText(fields[13], company, sizeof(company))) ||
	    (fields[14] && !parseText(fields[14], studio, sizeof(studio))) ||
	    (fields[15] && (!parseNumber(fields[15], &cleared) || cleared < 1 || cleared > GAME_CLEAR_ALL)) ||
	    (count == 14 && !*company) || (count == 15 && !*studio))
		return FALSE;

	struct GameRecord *node = malloc(sizeof(*node));
	if (!node)
		return FALSE;
	*node = record;
	if (*company || *studio || cleared)
	{
		struct GameMetadata *details = copyGameMetadata(company, studio, cleared);
		if (!details)
		{
			free(node);
			return FALSE;
		}
		node->metadata = details;
	}
	gameLibraryAppend(&liveGameLibrary, node);
	return TRUE;
}

static BOOL readNormalizedRecords(FILE *file)
{
	char line[RECORD_LINE_SIZE];
	size_t count = 0;
	size_t length = 0;
	int byte;
	while ((byte = fgetc(file)) != EOF)
	{
		if (!byte)
			return FALSE;
		if (byte != '\n')
		{
			if (length == sizeof(line) - 1)
				return FALSE;
			line[length++] = (char)byte;
			continue;
		}

		line[length] = '\0';
		if (strncmp(line, "count\t", 6) == 0)
		{
			char footer[sizeof("count\t") + sizeof(count) * CHAR_BIT];
			snprintf(footer, sizeof(footer), "count\t%zu", count);
			return strcmp(line, footer) == 0 && fgetc(file) == EOF && !ferror(file);
		}
		if (count == SIZE_MAX || !appendNormalizedRecord(line))
			return FALSE;
		count++;
		length = 0;
	}
	return FALSE;
}

static BOOL loadNormalizedRecords(const char *name)
{
	FILE *file = fopen(name, "rb");
	if (!file)
		return FALSE;
	BOOL loaded = readNormalizedRecords(file);
	return fclose(file) == 0 && loaded;
}

static BOOL loadRecords(const char *name)
{
	FILE *file = fopen(name, "rb");
	if (!file)
		return FALSE;
	char marker[8];
	size_t length = fread(marker, 1, sizeof(marker), file);
	if (fseek(file, 0, SEEK_SET) != 0)
	{
		fclose(file);
		return FALSE;
	}
	BOOL skipped = FALSE;
	int error;
	if (length == sizeof(marker) && !memcmp(marker, "GRWBLIB\2", sizeof(marker)))
	{
		struct FileStream *input = fileStreamFromFile(file, FILE_STREAM_READ);
		struct RepositoryDirectory *locations = NULL;
		error = readCompactLibrarySnapshot(input, &skipped, &locations);
		freeNativeRepositories(locations);
		releaseFileStream(input);
	}
	else
		error = readLibraryRecordsFile(file, &skipped);
	return fclose(file) == 0 && error == 0 && !skipped;
}

static BOOL sameRecords(FILE *expected, FILE *actual)
{
	if (fseek(expected, 0, SEEK_SET) != 0 || fseek(actual, 0, SEEK_SET) != 0)
		return FALSE;
	int byte;
	do {
		byte = fgetc(expected);
		if (fgetc(actual) != byte)
			return FALSE;
	} while (byte != EOF);
	return !ferror(expected) && !ferror(actual);
}

static BOOL writeCheckedRecords(FILE *encoded)
{
	FILE *expected = tmpfile();
	if (!expected)
		return FALSE;
	FILE *actual = tmpfile();
	BOOL matches = FALSE;
	if (actual && dumpLibraryRecords(expected) && writeLibraryRecordsFile(encoded)
	    && fflush(encoded) == 0 && fseek(encoded, 0, SEEK_SET) == 0)
	{
		gameLibraryClear(&liveGameLibrary);
		BOOL skipped = FALSE;
		matches = readLibraryRecordsFile(encoded, &skipped) == 0 && !skipped && !ferror(encoded)
		          && dumpLibraryRecords(actual) && sameRecords(expected, actual);
	}
	if (actual && fclose(actual) != 0)
		matches = FALSE;
	return fclose(expected) == 0 && matches;
}

static BOOL encodeRecords(const char *name)
{
	struct stat target;
	if (lstat(name, &target) == 0 ? !S_ISREG(target.st_mode) : errno != ENOENT)
		return FALSE;

	/* Stage beside the destination so rename publishes the complete file atomically. */
	const char suffix[] = ".library-records-XXXXXX";
	const char *slash = strrchr(name, '/');
	size_t prefix = slash ? (size_t)(slash - name) + 1 : 0;
	char *temporary = malloc(prefix + sizeof(suffix));
	if (!temporary)
		return FALSE;
	memcpy(temporary, name, prefix);
	memcpy(temporary + prefix, suffix, sizeof(suffix));

	BOOL written = FALSE;
	int fd = mkstemp(temporary);
	if (fd >= 0)
	{
		FILE *file = fdopen(fd, "w+b");
		if (file)
		{
			written = writeCheckedRecords(file);
			written = fclose(file) == 0 && written && rename(temporary, name) == 0;
		}
		else
			close(fd);
		if (!written)
			unlink(temporary);
	}
	free(temporary);
	return written;
}

int main(int argc, char **argv)
{
	BOOL dump = argc == 3 && !strcmp(argv[1], "dump");
	BOOL encode = argc == 4 && !strcmp(argv[1], "encode");
	BOOL normalized = argc == 4 && !strcmp(argv[1], "encode-records");
	if (!dump && !encode && !normalized)
	{
		fputs("Usage: library-records dump INPUT | encode INPUT OUTPUT | encode-records CANONICAL OUTPUT\n", stderr);
		return 2;
	}

	int result = 1;
	if (!(normalized ? loadNormalizedRecords(argv[2]) : loadRecords(argv[2])))
		fprintf(stderr, "Could not decode a complete %slibrary from %s\n", normalized ? "canonical " : "", argv[2]);
	else if (dump)
		result = dumpLibraryRecords(stdout) ? 0 : 1;
	else if (!encodeRecords(argv[3]))
		fprintf(stderr, "Could not encode the library to %s\n", argv[3]);
	else
		result = 0;
	gameLibraryClear(&liveGameLibrary);
	return result;
}
