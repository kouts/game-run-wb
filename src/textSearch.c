/* GameLaunch title search and drawer-name formatting. See HISTORICAL-NOTICES for the original notice. */

#include <ctype.h>
#include <stddef.h>
#include <string.h>

#include "strfuncs.h"

const char *findTextIgnoringCase(const char *text, const char *query)
{
	const unsigned char *match = (const unsigned char *)text;
	const unsigned char *prefix = (const unsigned char *)query;
	if (!*prefix)
		return text;

	unsigned char first = *prefix++;
	int foldedFirst = tolower(first);
	unsigned char head;
	for (; (head = *match) != '\0'; match++)
	{
		if (head != first && tolower(head) != foldedFirst)
			continue;

		const unsigned char *actual = match + 1;
		const unsigned char *wanted = prefix;
		unsigned char need, have;
		while ((need = *wanted) != '\0' && (have = *actual) != '\0' &&
		       (have == need || tolower(have) == tolower(need)))
		{
			actual++;
			wanted++;
		}
		if (!need)
			return (const char *)match;
		if (!have)
			break;
	}
	return NULL;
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
		if (isspace(*byte))
		{
			strncpy(title, drawerName, capacity - 1);
			*limit = '\0';
			return;
		}

	enum TitleRun { PLAIN, NUMBER, CAPITALS } previous = PLAIN;
	*title++ = *drawerName;
	for (const unsigned char *byte = second; *byte && title < limit; byte++)
	{
		enum TitleRun run = isdigit(*byte) ? NUMBER : isupper(*byte) ? CAPITALS : PLAIN;
		if (run != PLAIN && run != previous && byte != second)
			*title++ = ' ';
		if (title == limit)
			break;
		*title++ = (char)*byte;
		previous = run;
	}
	*title = '\0';
}
