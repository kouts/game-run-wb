#include <string.h>

#include <proto/exec.h>
#include <proto/locale.h>
#include <utility/tagitem.h>

enum MessageUsage { MESSAGE_PLAIN, MESSAGE_PRINTF, MESSAGE_REQUESTER_BUTTON };

struct MessageEntry
{
	unsigned int id;
	enum MessageUsage usage;
	const char *english;
};

#define GAMELAUNCH_MESSAGE_TABLE
#include "nativeLocale.h"

struct LocaleBase *LocaleBase;
static struct Catalog *gameLaunchCatalog;

void openNativeLocale(void)
{
	if (LocaleBase)
		return;

	const struct TagItem tags[] = {
		{ OC_BuiltInLanguage, (ULONG)"english" },
		{ OC_Version, GAMELAUNCH_CATALOG_VERSION },
		{ TAG_DONE, 0 },
	};
	LocaleBase = (struct LocaleBase *)OpenLibrary((CONST_STRPTR)"locale.library", 38);
	if (LocaleBase)
		gameLaunchCatalog = OpenCatalogA(NULL, (CONST_STRPTR)"GameLaunch.catalog", tags);
}

void closeNativeLocale(void)
{
	if (gameLaunchCatalog)
		CloseCatalog(gameLaunchCatalog);
	if (LocaleBase)
		CloseLibrary((struct Library *)LocaleBase);
	gameLaunchCatalog = NULL;
	LocaleBase = NULL;
}

/* The generator accepts these same conversions and checks their C types. */
static char nextConversion(const char **format)
{
	const char *percent = *format;
	while ((percent = strchr(percent, '%')))
	{
		switch (percent[1])
		{
			case '%':
				percent += 2;
				break;
			case 's':
			case 'd':
				*format = percent + 2;
				return percent[1];
			case 'l':
				if (percent[2] == 'd')
				{
					*format = percent + 3;
					return 'l';
				}
				return '?';
			default:
				return '?';
		}
	}
	return '\0';
}

static int matchingConversions(const char *english, const char *translation)
{
	char expected, actual;
	do
	{
		expected = nextConversion(&english);
		actual = nextConversion(&translation);
		if (expected != actual || actual == '?')
			return 0;
	} while (expected);
	return 1;
}

const char *gameLaunchMessage(enum GameLaunchMessageId id)
{
	size_t first = 0;
	size_t end = sizeof(messageTable) / sizeof(messageTable[0]);
	while (first < end)
	{
		size_t middle = first + (end - first) / 2;
		const struct MessageEntry *message = &messageTable[middle];
		if (id < message->id)
			end = middle;
		else if (id > message->id)
			first = middle + 1;
		else
		{
			if (!gameLaunchCatalog)
				return message->english;
			const char *text = (const char *)GetCatalogStr(gameLaunchCatalog, id,
				(CONST_STRPTR)message->english);
			if (!text || !text[0] ||
			    (message->usage == MESSAGE_PRINTF && !matchingConversions(message->english, text)) ||
			    (message->usage == MESSAGE_REQUESTER_BUTTON && strpbrk(text, "%|\r\n")))
				return message->english;
			return text;
		}
	}
	return "";
}
