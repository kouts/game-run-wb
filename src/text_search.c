/* title search and drawer-name formatting. */

#include <stddef.h>
#include <string.h>

#include "ascii_text.h"
#include "text_utilities.h"

const char *findTextIgnoringCase(const char *text, const char *query)
{
	const unsigned char *match = (const unsigned char *)text;
	const unsigned char *prefix = (const unsigned char *)query;
	if (!*prefix)
		return text;

	/* Skip to either case of the first letter without folding every byte of the text. */
	unsigned char lower = asciiLower(*prefix), upper = asciiUpper(*prefix), head;
	prefix++;
	for (;; match++)
	{
		while ((head = *match) != lower && head != upper && head)
			match++;
		if (!head)
			return NULL;

		const unsigned char *actual = match + 1;
		const unsigned char *wanted = prefix;
		unsigned char need, have;
		while ((need = *wanted) != '\0' && (have = *actual) != '\0' &&
		       (have == need || asciiLower(have) == asciiLower(need)))
		{
			actual++;
			wanted++;
		}
		if (!need)
			return (const char *)match;
		if (!have)
			return NULL;
	}
}

void formatDirectoryTitle(char *title, int capacity, const char *drawerName)
{
	if (capacity <= 0)
		return;
	if (capacity == 1 || !drawerName[0])
	{
		title[0] = '\0';
		return;
	}

	const unsigned char *second = (const unsigned char *)drawerName + 1;
	char *limit = title + capacity - 1;
	/* Any whitespace from the second byte onward makes the drawer name literal. */
	for (const unsigned char *byte = second; *byte; byte++)
		if (isAsciiSpace(*byte))
		{
			while (title < limit && *drawerName)
				*title++ = *drawerName++;
			*title = '\0';
			return;
		}

	enum TitleRun { PLAIN, NUMBER, CAPITALS } previous = PLAIN;
	*title++ = *drawerName;
	for (const unsigned char *byte = second; *byte && title < limit; byte++)
	{
		enum TitleRun run = isAsciiDigit(*byte) ? NUMBER : isAsciiUpper(*byte) ? CAPITALS : PLAIN;
		if (run != PLAIN && run != previous && byte != second)
			*title++ = ' ';
		if (title == limit)
			break;
		*title++ = (char)*byte;
		previous = run;
	}
	*title = '\0';
}
