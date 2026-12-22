#ifndef NATIVE_LOCALE_H
#define NATIVE_LOCALE_H

#include <limits.h>
#include "catalogMessageData.h"

/* In constant UI tables, leave both zero and the all-ones value for
 * non-message entries. Sparse catalogs use their full external IDs. */
#if defined(CATALOG_FIRST_MESSAGE_ID) && CATALOG_MESSAGE_COUNT < UCHAR_MAX
typedef unsigned char CatalogSlot;
#else
typedef unsigned int CatalogSlot;
#endif

void openNativeLocale(void);
void closeNativeLocale(void);

/* Startup errors can request English text before locale.library opens. */
void prepareNativeMessages(void);

/* Catalog text stays valid until closeNativeLocale(). */
#ifdef CATALOG_FIRST_MESSAGE_ID
extern const char *nativeMessages[CATALOG_MESSAGE_COUNT];
static inline const char *catalogMessage(enum CatalogMessageId id)
{
	unsigned index = (unsigned)id - 1;
	return index < CATALOG_MESSAGE_COUNT ? nativeMessages[index] : "";
}
#else
const char *catalogMessage(enum CatalogMessageId id);
#endif

#endif
