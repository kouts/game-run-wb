#ifndef NATIVE_CONTROLS_H
#define NATIVE_CONTROLS_H

#include <exec/types.h>
#include <intuition/classusr.h>

#include "native_locale.h"
#include "native_text_line.h"

#ifdef __m68k__
/* Share stack-argument entry points for the varargs calls used by several
 * dialogs. The NDK otherwise emits a wrapper per module. native_controls.c
 * defines the wrappers that take only unnamed tags. NewObject uses libamiga. */
#undef NewObject
#undef AslRequestTags
#undef AllocListBrowserNode
#undef GetListBrowserNodeAttrs
#endif

struct List;
struct Node;
struct Requester;
struct Screen;

#include "native_tags.h"

void newNativeList(struct List *list);
/* Send a message through an object's own class, or through a given one. */
ULONG sendMessage(Object *object, Msg message);
ULONG nextWindowEvent(Object *object, UWORD *code);
ULONG sendClassMessage(struct IClass *dispatched, Object *object, Msg message);
/* Send the method and its longword arguments to a gadget in a window. */
ULONG gadgetMethod(Object *gadget, struct Window *window, ...);
/* Clear a group's box, then lay out and draw a layout holding it. The rest of the window stays. */
void redrawNativeLayout(Object *layout, Object *cleared, struct Window *window);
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

/* A dialog's window and the parent it blocks. */
struct NativeDialog
{
	Object *object;
	struct Window *window, *parent;
	struct Requester blocker;
	ULONG signals;
	BOOL blocked;
};
/* Block the parent and open the dialog, taking ownership of the object, which can be NULL.
 * Close it whether or not the window opened. */
BOOL openNativeDialog(struct NativeDialog *dialog, struct Window *parent, Object *object);
void closeNativeDialog(struct NativeDialog *dialog);
ULONG nextNativeDialogAction(const struct NativeDialog *dialog, ULONG cancel, ULONG breakMask);
Object *newNativeDialog(struct Window *parent, const char *title, ULONG width, ULONG height,
	Object *layout, BOOL depthGadget);
/* Show a message with an OK button. */
void showNativeMessage(struct Window *window, const char *title, const char *message);
/* Button formats for two and three choices. The shorter is the end of the longer, which stores it once. */
#define NATIVE_THREE_BUTTONS "%s|%s|%s"
#define NATIVE_TWO_BUTTONS (&NATIVE_THREE_BUTTONS[3])
BOOL askNativeMessage(struct Window *window, const char *title, const char *buttons, const char *message);
Object *newCatalogButton(enum CatalogMessageId message, ULONG id);
BOOL setNativeChildLabel(Object *layout, Object *child, enum CatalogMessageId caption);
ULONG textWidth(struct Screen *screen, const char *text);
Object *newTextLine(const char *text, enum NativeTextStyle style);

Object *newNativeDialogList(ULONG id, struct List *rows, LONG selected, BOOL scroller);

#endif
