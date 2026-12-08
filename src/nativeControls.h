#ifndef NATIVE_CONTROLS_H
#define NATIVE_CONTROLS_H

#include <exec/types.h>
#include <intuition/classusr.h>

#include "nativeLocale.h"
#include "nativeTextLine.h"

struct Library;
struct List;
struct Window;
const char *nativeStringValue(Object *object);
const char *nativeDrawer(const char *path, char *drawer);
enum NativeFilePickResult { NATIVE_FILE_CANCELLED, NATIVE_FILE_CHOSEN, NATIVE_FILE_NO_MEMORY, NATIVE_FILE_INVALID };
enum NativeFilePickResult pickNativeFile(struct Window *window, const char *title, const char *initial, char *path);
void disposeNativeObject(Object *object);
void closeNativeLibrary(struct Library *library);
void setNativeAttribute(Object *object, struct Window *window, ULONG tag, ULONG value);
ULONG nativeAttribute(Object *object, ULONG tag, ULONG fallback);
ULONG nextNativeDialogAction(Object *dialog, ULONG signals, ULONG cancel, ULONG breakMask);
Object *newNativeDialog(struct Window *parent, const char *title, ULONG width, ULONG height,
	Object *layout, BOOL depthGadget);
void showNativeMessage(struct Window *window, const char *title, const char *button, const char *message);
BOOL askNativeMessage(struct Window *window, const char *title, const char *buttons, const char *message);
Object *newNativeClassObject(struct Library *classLibrary, ...);
Object *newNativeOuterLayout(ULONG reserved, ...);

Object *newCatalogButton(enum CatalogMessageId message, ULONG id);
Object *newCatalogLabel(enum CatalogMessageId message);
Object *newTextLine(const char *text, enum NativeTextStyle style);
Object *newNativeCheckBox(struct Library *library, enum CatalogMessageId caption, BOOL value);
BOOL nativeChecked(Object *object);

Object *newNativeDialogList(ULONG id, struct List *rows, LONG selected, BOOL scroller);

#endif
