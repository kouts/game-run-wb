#ifndef NATIVE_CONTROLS_H
#define NATIVE_CONTROLS_H

#include <exec/types.h>
#include <intuition/classusr.h>

#include "nativeLocale.h"
#include "nativeTextLine.h"

#ifdef __m68k__
/* Use libamiga's shared stack-argument entry points for the varargs calls
 * used by several dialogs. The NDK otherwise emits a wrapper per module. */
#undef NewObject
#undef DoGadgetMethod
#undef SetWindowPointer
#undef AslRequestTags
#undef AllocListBrowserNode
#undef GetListBrowserNodeAttrs
#endif

struct List;
struct Node;
struct Requester;

#include "nativeTags.h"

APTR nativeRowData(struct Node *row);
void selectNativeRow(Object *browser, struct Window *window, LONG index);
const char *nativeStringValue(Object *object);
const char *nativeDrawer(const char *path, char *drawer);
enum NativeFilePickResult { NATIVE_FILE_CANCELLED, NATIVE_FILE_CHOSEN, NATIVE_FILE_NO_MEMORY, NATIVE_FILE_INVALID };
enum NativeFilePickResult pickNativeFile(struct Window *window, const char *title, const char *initial, char *path);
BOOL beginNativeRequest(struct Requester *request, struct Window *window);
void setNativeBusy(struct Window *window, BOOL busy);
struct Window *openNativeWindow(Object *object);
void disposeNativeObject(Object *object);
void closeNativeLibrary(struct Library *library);

/* Object and gadget updates use different Intuition entry points. Both
 * pass a compact field code until the call into Intuition. */
#define setObjectAttribute(object, tag, value) setObjectField(object, Value_##tag, (ULONG)(value))
#define setNativeAttribute(object, window, tag, value) setNativeField(object, window, Value_##tag, value)
#define nativeAttribute(object, tag, fallback) nativeField(object, Value_##tag, fallback)
void setObjectField(Object *object, enum NativeTag field, ULONG value);
void setNativeField(Object *object, struct Window *window, enum NativeTag field, ULONG value);
ULONG nativeField(Object *object, enum NativeTag field, ULONG fallback);

ULONG nextNativeDialogAction(Object *dialog, ULONG signals, ULONG cancel, ULONG breakMask);
Object *newNativeDialog(struct Window *parent, const char *title, ULONG width, ULONG height,
	Object *layout, BOOL depthGadget);
void showNativeMessage(struct Window *window, const char *title, const char *button, const char *message);
BOOL askNativeMessage(struct Window *window, const char *title, const char *buttons, const char *message);
Object *newCatalogButton(enum CatalogMessageId message, ULONG id);
Object *newCatalogLabel(enum CatalogMessageId message);
Object *newTextLine(const char *text, enum NativeTextStyle style);
Object *newNativeCheckBox(struct Library *library, enum CatalogMessageId caption, BOOL value);
BOOL nativeChecked(Object *object);

Object *newNativeDialogList(ULONG id, struct List *rows, LONG selected, BOOL scroller);

#endif
