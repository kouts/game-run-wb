#include <string.h>

#include <proto/exec.h>
#include <proto/locale.h>
#include <utility/tagitem.h>

enum MessageUsage { MESSAGE_PLAIN, MESSAGE_PRINTF, MESSAGE_REQUESTER_BUTTON, MESSAGE_MISSING };

#define CATALOG_MESSAGE_TABLE
#include "native_locale.h"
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

static void decodeEnglish(void)
{
	const unsigned char *in = englishPacked + 16;
	char *out = englishMessages;
	/* Decode the trusted stream from pack_english. D0 holds control bits,
	 * D1 accumulates a number, D2 holds the copy offset or loop count.
	 * Byte loads work at odd addresses on the 68000. */
	__asm volatile(
		"moveq #-128,d0\n"
		".Ltoken%=: bsr.s .Lbit%=\n\t"
		"bcs.s .Lbyte%=\n\t"
		/* Four-bit index into the 16 most frequent printable characters. */
		"moveq #3,d2\n\t"
		"moveq #0,d1\n"
		".Lindex%=: bsr.s .Lbit%=\n\t"
		"addx.w d1,d1\n\t"
		"dbra d2,.Lindex%=\n\t"
		"move.b (%[table],d1.w),(%[out])+\n\t"
		"bra.s .Lnext%=\n"
		".Lbyte%=: moveq #0,d2\n\t"
		"move.b (%[in])+,d2\n\t"
		"bmi.s .Lreference%=\n\t"
		"move.b d2,(%[out])+\n\t"
		"bra.s .Lnext%=\n"
		/* Negative distance = (255 - code) - 128 * high. Copy forward
		 * for length + 2 bytes, including any overlap with the output. */
		".Lreference%=: bsr.s .Lnumber%=\n\t"
		"lsl.w #7,d1\n\t"
		"not.b d2\n\t"
		"sub.w d1,d2\n\t"
		"lea (%[out],d2.w),a1\n\t"
		"bsr.s .Lnumber%=\n\t"
		"addq.w #1,d1\n"
		".Lcopy%=: move.b (a1)+,(%[out])+\n\t"
		"dbra d1,.Lcopy%=\n"
		".Lnext%=: cmpa.l %[end],%[out]\n\t"
		"bne.s .Ltoken%=\n\t"
		"bra.s .Ldone%=\n"
		/* Return the next bit in C and X. When the sentinel shifts out,
		 * ADDX shifts it back into the low bit of a new control byte. */
		".Lbit%=: add.b d0,d0\n\t"
		"bne.s .Lreturn%=\n\t"
		"move.b (%[in])+,d0\n\t"
		"addx.b d0,d0\n"
		".Lreturn%=: rts\n"
		/* Interleaved Elias gamma. Each zero introduces another data bit. */
		".Lnumber%=: moveq #1,d1\n"
		".Lmore%=: bsr.s .Lbit%=\n\t"
		"bcs.s .Lreturn%=\n\t"
		"bsr.s .Lbit%=\n\t"
		"addx.w d1,d1\n\t"
		"bra.s .Lmore%=\n"
		".Ldone%=:"
		: [out] "+&a"(out), [in] "+&a"(in)
		: [table] "a"(englishPacked), [end] "a"(englishMessages + sizeof(englishMessages))
		: "d0", "d1", "d2", "a1", "memory", "cc");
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
		decodeEnglish();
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
