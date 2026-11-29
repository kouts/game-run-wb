#include <string.h>

#include <proto/exec.h>
#include <proto/locale.h>
#include <utility/tagitem.h>

enum MessageUsage { MESSAGE_PLAIN, MESSAGE_PRINTF, MESSAGE_REQUESTER_BUTTON, MESSAGE_MISSING };

#define GAMELAUNCH_MESSAGE_TABLE
#include "nativeLocale.h"
#include "productIdentity.h"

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
		gameLaunchCatalog = OpenCatalogA(NULL, (CONST_STRPTR)APP_FILE_STEM ".catalog", tags);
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

static char englishMessages[GAMELAUNCH_ENGLISH_SIZE];

static char *decodeEnglish(char *out, unsigned char code)
{
	if (code < 128)
	{
		*out++ = code;
		return out;
	}
	size_t index = (code - 128) * 2;
	out = decodeEnglish(out, englishPairs[index]);
	return decodeEnglish(out, englishPairs[index + 1]);
}

const char *gameLaunchMessage(enum GameLaunchMessageId id)
{
	const size_t count = sizeof(messageTable) / sizeof(messageTable[0]);
#ifdef GAMELAUNCH_FIRST_MESSAGE_ID
	size_t index = (unsigned int)id - GAMELAUNCH_FIRST_MESSAGE_ID;
	if (index >= count)
		return "";
#else
	size_t index = 0, end = count;
	while (index < end)
	{
		size_t middle = index + (end - index) / 2;
		if (messageIds[middle] < (unsigned int)id)
			index = middle + 1;
		else
			end = middle;
	}
	if (index == count || messageIds[index] != (unsigned int)id)
		return "";
#endif
	unsigned int entry = messageTable[index];
	enum MessageUsage usage = entry & 3u;
	if (usage == MESSAGE_MISSING)
		return "";
	/* The generated pool starts with a nonempty string. Decode it once into stable storage. */
	if (!englishMessages[0])
	{
		char *out = englishMessages;
		for (size_t i = 0; i < sizeof(englishPacked); i++)
			out = decodeEnglish(out, englishPacked[i]);
	}
	const char *english = englishMessages + (entry >> 2);
	if (!gameLaunchCatalog)
		return english;
	const char *text = (const char *)GetCatalogStr(gameLaunchCatalog, id, (CONST_STRPTR)english);
	if (!text || !text[0] || (usage == MESSAGE_PRINTF && !matchingConversions(english, text)) ||
	    (usage == MESSAGE_REQUESTER_BUTTON && strpbrk(text, "%|\r\n")))
		return english;
	return text;
}
