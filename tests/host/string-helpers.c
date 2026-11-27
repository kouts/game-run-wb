#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "libraryGames.h"
#include "strfuncs.h"

static void checkCopy(void)
{
	char dst[] = "#####";
	assert(strlcpy(dst, "abcdef", 0) == 6 && !strcmp(dst, "#####"));
	assert(strlcpy(dst, "", 0) == 0 && !strcmp(dst, "#####"));
	assert(strlcpy(dst, "abcdef", 1) == 6 && !memcmp(dst, "\0####", sizeof(dst)));
	dst[0] = '#';
	assert(strlcpy(dst, "", sizeof(dst)) == 0 && !dst[0]);
	assert(strlcpy(dst, "abcdef", 4) == 6 && !memcmp(dst, "abc\0#", sizeof(dst)));
}

static void checkAppend(void)
{
	char dst[] = "a\0####";
	assert(strlcat(dst, "bcd", 0) == 3 && !memcmp(dst, "a\0####", sizeof(dst)));
	assert(strlcat(dst, "", sizeof(dst)) == 1 && !strcmp(dst, "a"));
	assert(strlcat(dst, "bcd", 3) == 4 && !memcmp(dst, "ab\0###", sizeof(dst)));
	assert(strlcat(dst, "z", 3) == 3 && !memcmp(dst, "ab\0###", sizeof(dst)));

	char empty[] = "\0#";
	assert(strlcat(empty, "a", 1) == 1 && !memcmp(empty, "\0#", sizeof(empty)));
	assert(strlcat(empty, "a", sizeof(empty)) == 1 && !strcmp(empty, "a"));

	char unterminated[] = { 'a', 'b', 'c' };
	assert(strlcat(unterminated, "xy", sizeof(unterminated)) == 5);
	assert(!memcmp(unterminated, "abc", sizeof(unterminated)));
}

static void checkFieldWidths(void)
{
	const int capacities[] = { GAME_CHIPSET_CAPACITY, GAME_GENRE_CAPACITY,
		GAME_TITLE_CAPACITY, GAME_PATH_CAPACITY };
	char source[GAME_PATH_CAPACITY + 1];
	char dst[GAME_PATH_CAPACITY + 1];
	for (size_t i = 0; i < sizeof(capacities) / sizeof(capacities[0]); i++)
	{
		int capacity = capacities[i];
		memset(source, 'a', capacity);
		source[capacity] = '\0';
		memset(dst, '#', sizeof(dst));

		assert(strlcpy(dst, source, capacity) == capacity);
		assert(!memcmp(dst, source, capacity - 1));
		assert(dst[capacity - 1] == '\0' && dst[capacity] == '#');
		memset(dst, '#', sizeof(dst));
		assert(strlcpy(dst, source + 1, capacity) == capacity - 1);
		assert(!strcmp(dst, source + 1) && dst[capacity] == '#');

		memset(dst, '#', sizeof(dst));
		dst[0] = ':';
		dst[1] = '\0';
		assert(strlcat(dst, source + 1, capacity) == capacity);
		assert(dst[0] == ':' && !memcmp(dst + 1, source, capacity - 2));
		assert(dst[capacity - 1] == '\0' && dst[capacity] == '#');
		memset(dst + 1, '#', sizeof(dst) - 1);
		dst[1] = '\0';
		assert(strlcat(dst, source + 2, capacity) == capacity - 1);
		assert(dst[0] == ':' && !strcmp(dst + 1, source + 2) && dst[capacity] == '#');
	}
}

static void checkSearch(void)
{
	const char empty[] = "";
	const char title[] = "Kick Off and kICK off";
	const char extension[] = ".SlAvE";
	assert(findTextIgnoringCase(empty, "") == empty);
	assert(findTextIgnoringCase(title, "") == title);
	assert(findTextIgnoringCase(empty, "x") == NULL);
	assert(findTextIgnoringCase(title, "oFF") == title + 5);
	assert(findTextIgnoringCase(extension, ".slave") == extension);
	assert(findTextIgnoringCase(extension, ".slaves") == NULL);
	assert(findTextIgnoringCase(title, "on") == NULL);
	const char overlapping[] = "aABa";
	assert(findTextIgnoringCase(overlapping, "AbA") == overlapping + 1);
	const char repeated[] = "abAcabAbabAB";
	assert(findTextIgnoringCase(repeated, "AbAb") == repeated + 4);
	assert(findTextIgnoringCase(repeated, "abABx") == NULL);
	const char highByte[] = "a\351Z";
	assert(findTextIgnoringCase(highByte, "\351z") == highByte + 1);
	assert(findTextIgnoringCase(highByte, "\311z") == NULL);
	const char lastByte[] = "\377\376A\377a";
	assert(findTextIgnoringCase(lastByte, "\377A") == lastByte + 3);
	assert(findTextIgnoringCase(lastByte, "\376a") == lastByte + 1);

	char fullTitle[GAME_TITLE_CAPACITY];
	char fullQuery[GAME_TITLE_CAPACITY];
	memset(fullTitle, 'x', sizeof(fullTitle) - 1);
	memset(fullQuery, 'X', sizeof(fullQuery) - 1);
	memcpy(fullTitle + sizeof(fullTitle) - 3, "aB", 3);
	memcpy(fullQuery + sizeof(fullQuery) - 3, "Ab", 3);
	assert(findTextIgnoringCase(fullTitle, fullQuery) == fullTitle);
	assert(findTextIgnoringCase(fullTitle, "AB") == fullTitle + sizeof(fullTitle) - 3);
	fullQuery[sizeof(fullQuery) - 2] = 'C';
	assert(findTextIgnoringCase(fullTitle, fullQuery) == NULL);
}

static void checkDecimalDigits(void)
{
	char digits[GAME_PATH_CAPACITY];
	memset(digits, '9', sizeof(digits) - 1);
	digits[sizeof(digits) - 1] = '\0';
	assert(hasOnlyDecimalDigits("") && hasOnlyDecimalDigits("0123456789") && hasOnlyDecimalDigits(digits));
	digits[sizeof(digits) - 2] = 'x';
	assert(!hasOnlyDecimalDigits(digits));
	assert(!hasOnlyDecimalDigits("-1") && !hasOnlyDecimalDigits("+1"));
	assert(!hasOnlyDecimalDigits(" 1") && !hasOnlyDecimalDigits("1 "));
	assert(!hasOnlyDecimalDigits("1.0") && !hasOnlyDecimalDigits("\351"));
}

int main(void)
{
	checkCopy();
	checkAppend();
	checkFieldWidths();
	checkSearch();
	checkDecimalDigits();
	puts("PASS: shipped string helpers, truncation, field widths and case-insensitive search");
	return 0;
}
