#ifndef NATIVE_LOCALE_H
#define NATIVE_LOCALE_H

#include "catalogMessageData.h"

void openNativeLocale(void);
void closeNativeLocale(void);

/* Catalog text stays valid until closeNativeLocale(). */
const char *catalogMessage(enum CatalogMessageId id);

#endif
