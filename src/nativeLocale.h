#ifndef NATIVE_LOCALE_H
#define NATIVE_LOCALE_H

#include "catalogMessageData.h"

void openNativeLocale(void);
void closeNativeLocale(void);

/* Startup errors can request English text before locale.library opens. */
void prepareNativeMessages(void);

/* Catalog text stays valid until closeNativeLocale(). */
#ifdef CATALOG_FIRST_MESSAGE_ID
extern const char *nativeMessages[CATALOG_MESSAGE_COUNT];
static inline const char *catalogMessage(enum CatalogMessageId id)
{
	unsigned index = (unsigned)id - CATALOG_FIRST_MESSAGE_ID;
	return index < CATALOG_MESSAGE_COUNT ? nativeMessages[index] : "";
}
#else
const char *catalogMessage(enum CatalogMessageId id);
#endif

#endif
