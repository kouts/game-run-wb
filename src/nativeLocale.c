#include <string.h>

#include <proto/exec.h>
#include <proto/locale.h>
#include <utility/tagitem.h>

enum MessageUsage { MESSAGE_PLAIN, MESSAGE_PRINTF, MESSAGE_REQUESTER_BUTTON, MESSAGE_MISSING };

#define CATALOG_MESSAGE_TABLE
#include "nativeLocale.h"
#include "productIdentity.h"

struct LocaleBase *LocaleBase;
static struct Catalog *messageCatalog;

void openNativeLocale(void)
{
	if (LocaleBase)
		return;

	const struct TagItem tags[] = {
		{ OC_BuiltInLanguage, (ULONG)"english" },
		{ OC_Version, CATALOG_VERSION },
		{ TAG_DONE, 0 },
	};
	LocaleBase = (struct LocaleBase *)OpenLibrary((CONST_STRPTR)"locale.library", 38);
	if (LocaleBase)
		messageCatalog = OpenCatalogA(NULL, (CONST_STRPTR)APP_FILE_STEM ".catalog", tags);
	prepareNativeMessages();
}

void closeNativeLocale(void)
{
	if (messageCatalog)
		CloseCatalog(messageCatalog);
	if (LocaleBase)
		CloseLibrary((struct Library *)LocaleBase);
	messageCatalog = NULL;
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

static char englishMessages[CATALOG_ENGLISH_SIZE];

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

static const char *lookupMessage(const char *english, enum MessageUsage usage, unsigned id)
{
	if (usage == MESSAGE_MISSING)
		return "";
	if (!messageCatalog)
		return english;
	const char *text = (const char *)GetCatalogStr(messageCatalog, id, (CONST_STRPTR)english);
	if (!text || !text[0] || (usage == MESSAGE_PRINTF && !matchingConversions(english, text)) ||
	    (usage == MESSAGE_REQUESTER_BUTTON && strpbrk(text, "%|\r\n")))
		return english;
	return text;
}

#ifdef CATALOG_FIRST_MESSAGE_ID
const char *nativeMessages[CATALOG_MESSAGE_COUNT];
#endif

void prepareNativeMessages(void)
{
	if (!englishMessages[0])
	{
		char *out = englishMessages;
		for (size_t i = 0; i < sizeof(englishPacked); i++)
			out = decodeEnglish(out, englishPacked[i]);
	}
#ifdef CATALOG_FIRST_MESSAGE_ID
	const char *entry = englishMessages;
	for (size_t i = 0; i < CATALOG_MESSAGE_COUNT; i++)
	{
		enum MessageUsage usage = *entry++ - 1;
		nativeMessages[i] = lookupMessage(entry, usage, CATALOG_FIRST_MESSAGE_ID + i);
		entry += strlen(entry) + 1;
	}
#endif
}

#ifndef CATALOG_FIRST_MESSAGE_ID
const char *catalogMessage(enum CatalogMessageId id)
{
	size_t index = 0, end = sizeof(messageTable) / sizeof(*messageTable);
	while (index < end)
	{
		size_t middle = index + (end - index) / 2;
		if (messageIds[middle] < (unsigned int)id)
			index = middle + 1;
		else
			end = middle;
	}
	if (index >= sizeof(messageTable) / sizeof(*messageTable) || messageIds[index] != (unsigned)id)
		return "";
	unsigned entry = messageTable[index];
	return lookupMessage(englishMessages + (entry >> 2), entry & 3u, id);
}
#endif
