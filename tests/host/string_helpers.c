#include "native_runtime.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ascii_text.h"
#include "library_games.h"
#include "text_utilities.h"

static void checkCopy(void)
{
	char dst[] = "#####";
	assert(copyText(dst, "abcdef", 0) == 6 && !strcmp(dst, "#####"));
	assert(copyText(dst, "", 0) == 0 && !strcmp(dst, "#####"));
	assert(copyText(dst, "abcdef", 1) == 6 && !memcmp(dst, "\0####", sizeof(dst)));
	dst[0] = '#';
	assert(copyText(dst, "", sizeof(dst)) == 0 && !dst[0]);
	assert(copyText(dst, "abcdef", 4) == 6 && !memcmp(dst, "abc\0#", sizeof(dst)));
}

static void checkAppend(void)
{
	char dst[] = "a\0####";
	assert(appendText(dst, "bcd", 0) == 3 && !memcmp(dst, "a\0####", sizeof(dst)));
	assert(appendText(dst, "", sizeof(dst)) == 1 && !strcmp(dst, "a"));
	assert(appendText(dst, "bcd", 3) == 4 && !memcmp(dst, "ab\0###", sizeof(dst)));
	assert(appendText(dst, "z", 3) == 3 && !memcmp(dst, "ab\0###", sizeof(dst)));

	char empty[] = "\0#";
	assert(appendText(empty, "a", 1) == 1 && !memcmp(empty, "\0#", sizeof(empty)));
	assert(appendText(empty, "a", sizeof(empty)) == 1 && !strcmp(empty, "a"));

	char unterminated[] = { 'a', 'b', 'c' };
	assert(appendText(unterminated, "xy", sizeof(unterminated)) == 5);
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

		assert(copyText(dst, source, capacity) == capacity);
		assert(!memcmp(dst, source, capacity - 1));
		assert(dst[capacity - 1] == '\0' && dst[capacity] == '#');
		memset(dst, '#', sizeof(dst));
		assert(copyText(dst, source + 1, capacity) == capacity - 1);
		assert(!strcmp(dst, source + 1) && dst[capacity] == '#');

		memset(dst, '#', sizeof(dst));
		dst[0] = ':';
		dst[1] = '\0';
		assert(appendText(dst, source + 1, capacity) == capacity);
		assert(dst[0] == ':' && !memcmp(dst + 1, source, capacity - 2));
		assert(dst[capacity - 1] == '\0' && dst[capacity] == '#');
		memset(dst + 1, '#', sizeof(dst) - 1);
		dst[1] = '\0';
		assert(appendText(dst, source + 2, capacity) == capacity - 1);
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

	/* A first byte matches only itself and its other ASCII case. */
	for (int query = 1; query < 256; query++)
		for (int byte = 1; byte < 256; byte++)
		{
			const char text[] = { '\t', (char)byte, 'z', '\0' }, wanted[] = { (char)query, 'Z', '\0' };
			const char *found = asciiLower(query) == asciiLower(byte) ? text + 1 : NULL;
			if (query != '\t')
				assert(findTextIgnoringCase(text, wanted) == found);
		}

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

static void checkEquality(void)
{
	/* Only ASCII letters fold. Every other byte, including 0x80 and up, equals itself alone. */
	for (int a = 1; a < 256; a++)
		for (int b = 1; b < 256; b++)
		{
			const char left[] = { 'x', (char)a, 'y', '\0' }, right[] = { 'X', (char)b, 'Y', '\0' };
			BOOL letters = (a >= 'A' && a <= 'Z' && b == a + 32) || (b >= 'A' && b <= 'Z' && a == b + 32);
			assert(equalTextIgnoringCase(left, right) == (a == b || letters));
		}
	assert(equalTextIgnoringCase("", ""));
	assert(!equalTextIgnoringCase("", "a") && !equalTextIgnoringCase("a", ""));
	assert(!equalTextIgnoringCase("Agony", "aGONY.slave") && !equalTextIgnoringCase("Agony.slave", "aGONY"));
	assert(!equalTextIgnoringCase("a", "a\200") && !equalTextIgnoringCase("a\377", "a"));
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

static void checkDecimal(const char *text)
{
	char *expectedEnd;
	errno = 0;
	long expected = strtol(text, &expectedEnd, 10);
	BOOL valid = expectedEnd != text && errno != ERANGE;
	const char *end;
	long value;
	assert(parseDecimal(text, &end, &value) == valid && end == expectedEnd && value == expected);
	assert(parseInteger(text) == (int)expected);
}

static void checkHex(const char *text)
{
	char *expectedEnd;
	errno = 0;
	unsigned long expected = strtoul(text, &expectedEnd, 16);
	const char *end;
	unsigned long value;
	assert(parseHex(text, &end, &value) == (errno != ERANGE) && end == expectedEnd && value == expected);
}

/* The parsers follow the C library in the C locale, which the VBCC build used,
 * except that VBCC's strtoul with an explicit base 16 took no 0x prefix. */
static void checkNumbers(void)
{
	static const char *const decimals[] = {
		"0", "7", " +12", "-0", "\t\n42 ", "12x", "  -", "+", "", "\24042",
		"922337203685477580", "922337203685477581", "9223372036854775807", "9223372036854775808",
		"-9223372036854775808", "-9223372036854775809", "99999999999999999999",
	};
	static const char *const hexadecimals[] = {
		"0", "f", "1F", "0x", "0xg", "fffffffffffffff0", "ffffffffffffffff",
		"10000000000000000", "1fffffffffffffff0",
	};
	for (size_t i = 0; i < sizeof(decimals) / sizeof(*decimals); i++)
		checkDecimal(decimals[i]);
	for (size_t i = 0; i < sizeof(hexadecimals) / sizeof(*hexadecimals); i++)
		checkHex(hexadecimals[i]);
	char text[24];
	for (long value = -100000; value <= 100000; value += 7)
	{
		snprintf(text, sizeof(text), "%ld", value);
		checkDecimal(text);
	}
	for (const char *const *prefixed = (const char *const[]){ "0x2A", "0X2A", NULL }; *prefixed; prefixed++)
	{
		const char *end;
		unsigned long value;
		assert(parseHex(*prefixed, &end, &value) && value == 0 && end == *prefixed + 1);
	}
	assert(!isAsciiSpace(0xA0) && !isAsciiAlpha(0xC9) && asciiLower(0xC9) == 0xC9);
	assert(findTextIgnoringCase("\311lite", "\351lite") == NULL);
}

/* Compare the native register-call string operations against the C library. */
void CopyMem(const void *from, void *to, ULONG size)
{
	memcpy(to, from, size);
}

static void checkNativeRuntime(void)
{
	const char *const strings[] = { "", "a", "abc", "aa", "a\xff", "\x80", ";a:b;", "a\r\n" };
	for (size_t i = 0; i < sizeof(strings) / sizeof(*strings); i++)
	{
		const char *text = strings[i];
		char copy[12] = {0};
		size_t length = strlen(text);
		assert(nativeLength(text) == length);
		assert(nativeCopyString(copy, text) == copy && !strcmp(copy, text));
		memset(copy, 0x55, sizeof(copy));
		assert(nativeCopyMemory(copy, text, length + 1) == copy && !strcmp(copy, text));
		assert(copy[length + 1] == 0x55);
		for (int byte = -1; byte <= 256; byte++)
		{
			assert(nativeFindByte(text, byte) == strchr(text, byte));
			assert(nativeLastByte(text, byte) == strrchr(text, byte));
		}
		for (size_t j = 0; j < sizeof(strings) / sizeof(*strings); j++)
		{
			const char *other = strings[j];
			int order = strcmp(text, other), actual = nativeCompare(text, other);
			assert((actual < 0) == (order < 0) && (actual > 0) == (order > 0));
			assert(nativeSpan(text, other) == strcspn(text, other));
			assert(nativeFindAny(text, other) == strpbrk(text, other));
			for (size_t n = 0; n <= length + 1; n++)
			{
				order = strncmp(text, other, n);
				actual = nativeComparePrefix(text, other, n);
				assert((actual < 0) == (order < 0) && (actual > 0) == (order > 0));
			}
		}
	}
}

int main(void)
{
	checkNativeRuntime();
	checkCopy();
	checkAppend();
	checkFieldWidths();
	checkSearch();
	checkEquality();
	checkDecimalDigits();
	checkNumbers();
	puts("PASS: shipped string helpers, truncation, field widths, case-insensitive search and equality, and number parsing");
	return 0;
}
