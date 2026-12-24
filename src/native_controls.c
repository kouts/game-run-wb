/* Shared ReAction button and label constructors. */
#include <stdarg.h>
#include <string.h>
#include <clib/alib_protos.h>
#include <gadgets/button.h>
#include <gadgets/checkbox.h>
#include <gadgets/layout.h>
#include <gadgets/chooser.h>
#include <gadgets/space.h>
#include <gadgets/string.h>
#include <gadgets/texteditor.h>
#include <images/bevel.h>
#include <images/label.h>
#include <intuition/gadgetclass.h>
#include <libraries/asl.h>
#include <libraries/keymap.h>
#include <proto/asl.h>
#include <proto/button.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <proto/label.h>
#include <proto/layout.h>
#include <proto/listbrowser.h>
#include <proto/window.h>
#include <reaction/reaction_macros.h>

#include "library_games.h"
#include "library_vectors.h"
#include "native_controls.h"
#include "text_utilities.h"

#ifdef __m68k__
BOOL __stdargs AslRequestTags(APTR requester, ...)
{
	va_list tags;
	va_start(tags, requester);
	BOOL result = AslRequest(requester, (struct TagItem *)tags);
	va_end(tags);
	return result;
}

struct Node *__stdargs AllocListBrowserNode(ULONG columns, ...)
{
	va_list tags;
	va_start(tags, columns);
	struct Node *node = AllocListBrowserNodeA(columns, (struct TagItem *)tags);
	va_end(tags);
	return node;
}

VOID __stdargs GetListBrowserNodeAttrs(struct Node *row, ...)
{
	va_list tags;
	va_start(tags, row);
	GetListBrowserNodeAttrsA(row, (struct TagItem *)tags);
	va_end(tags);
}
#endif

void newNativeList(struct List *list)
{
	list->lh_Head = (struct Node *)&list->lh_Tail;
	list->lh_Tail = NULL;
	list->lh_TailPred = (struct Node *)&list->lh_Head;
}

ULONG sendClassMessage(struct IClass *dispatched, Object *object, Msg message)
{
	return callDispatcher(dispatched, object, message);
}

ULONG sendMessage(Object *object, Msg message)
{
	return sendClassMessage(OCLASS(object), object, message);
}

ULONG nextWindowEvent(Object *object, UWORD *code)
{
	return sendMessage(object, (Msg)(ULONG []){ WM_HANDLEINPUT, (ULONG)code });
}

ULONG gadgetMethod(Object *gadget, struct Window *window, ...)
{
	/* Start the variable arguments at the method ID. LTO can separate a
	 * named parameter from the arguments that follow it. */
	va_list message;
	va_start(message, window);
	ULONG result = DoGadgetMethodA((struct Gadget *)gadget, window, NULL, (Msg)message);
	va_end(message);
	return result;
}

void redrawNativeLayout(Object *layout, Object *cleared, struct Window *window)
{
	const struct Gadget *box = (const struct Gadget *)cleared;
	EraseRect(window->RPort, box->LeftEdge, box->TopEdge,
		box->LeftEdge + box->Width - 1, box->TopEdge + box->Height - 1);
	RethinkLayout((struct Gadget *)layout, window, NULL, TRUE);
}

Object *newCatalogButton(enum CatalogMessageId message, ULONG id)
{
	return NativeWidget(ButtonBase, ValueTag(GA_Text, catalogMessage(message)), ValueTag(GA_ID, id),
		FixedTag(GA_RelVerify));
}

Object *newTextLine(const char *text, enum NativeTextStyle style)
{
	return NativeWidget(ButtonBase, NATIVE_TEXT_LINE_TAGS(text, style));
}

Object *newNativeCheckBox(struct Library *library, enum CatalogMessageId caption, BOOL value)
{
	return NativeWidget(library, ValueTag(GA_Text, catalogMessage(caption)), FixedTag(GA_TabCycle),
		FixedTag(GA_RelVerify), ValueTag(CHECKBOX_Checked, value));
}

BOOL nativeChecked(Object *object)
{
	ULONG value;
	if (GetAttr(CHECKBOX_Checked, object, &value))
		return value != 0;
	return (((struct Gadget *)object)->Flags & GFLG_SELECTED) != 0;
}

/* Share the ListBrowser constructor between the genre picker and scan drawers. */
__attribute__((noinline))
Object *newNativeDialogList(ULONG id, struct List *rows, LONG selected, BOOL scroller)
{
	return NativeWidget(ListBrowserBase, ValueTag(GA_ID, id), FixedTag(GA_RelVerify),
		FixedTag(LISTBROWSER_ShowSelected), ValueTag(LISTBROWSER_VerticalProp, scroller),
		ValueTag(LISTBROWSER_Labels, rows), ValueTag(LISTBROWSER_Selected, selected),
		RuntimeTag(selected < 0 ? TAG_IGNORE : LISTBROWSER_MakeVisible, selected));
}

static ULONG nativeKey(unsigned field)
{
	/* Each NDK tag family shares its upper 24 bits. Keep one prefix
	 * per family and encode each tag as the prefix index and low byte. */
#define PREFIX(tag) ((tag) & ~255UL)
#define GROUP(tag) (\
	PREFIX(tag) == PREFIX(TAG_DONE) ? 0 : \
	PREFIX(tag) == PREFIX(WA_Title) ? 1 : \
	PREFIX(tag) == PREFIX(GA_ID) ? 2 : \
	PREFIX(tag) == PREFIX(STRINGA_MaxChars) ? 3 : \
	PREFIX(tag) == PREFIX(BUTTON_AutoButton) ? 4 : \
	PREFIX(tag) == PREFIX(CHOOSER_PopUp) ? 5 : \
	PREFIX(tag) == PREFIX(LISTBROWSER_Selected) ? 6 : \
	PREFIX(tag) == PREFIX(LBCIA_Column) ? 7 : \
	PREFIX(tag) == PREFIX(LAYOUT_AddChild) ? 8 : \
	PREFIX(tag) == PREFIX(CHILD_Label) ? 9 : \
	PREFIX(tag) == PREFIX(SPACE_MinHeight) ? 10 : \
	PREFIX(tag) == PREFIX(WINDOW_NewMenu) ? 11 : \
	PREFIX(tag) == PREFIX(GA_TEXTEDITOR_Contents) ? 12 : \
	PREFIX(tag) == PREFIX(LABEL_Text) ? 13 : \
	PREFIX(tag) == PREFIX(PAGE_NoDispose) ? 14 : \
	-1)
#define CHECK_KEY(name, tag, ...) _Static_assert(GROUP(tag) >= 0, "Unknown tag family");
	NATIVE_VARIABLE_TAGS(CHECK_KEY)
	NATIVE_FIXED_TAGS(CHECK_KEY)
#undef CHECK_KEY
#define NATIVE_KEY(name, tag, ...) { GROUP(tag), (tag) & 255 },
	static const ULONG prefix[] = {
		PREFIX(TAG_DONE), PREFIX(WA_Title), PREFIX(GA_ID), PREFIX(STRINGA_MaxChars),
		PREFIX(BUTTON_AutoButton), PREFIX(CHOOSER_PopUp), PREFIX(LISTBROWSER_Selected), PREFIX(LBCIA_Column),
		PREFIX(LAYOUT_AddChild), PREFIX(CHILD_Label), PREFIX(SPACE_MinHeight), PREFIX(WINDOW_NewMenu),
		PREFIX(GA_TEXTEDITOR_Contents), PREFIX(LABEL_Text), PREFIX(PAGE_NoDispose)
	};
	static const struct { UBYTE family, low; } keys[] = {
		{0, 0}, NATIVE_VARIABLE_TAGS(NATIVE_KEY) NATIVE_FIXED_TAGS(NATIVE_KEY)
	};
#undef PREFIX
#undef GROUP
#undef NATIVE_KEY
	_Static_assert(sizeof(keys) / sizeof(*keys) == NativeTagCount, "ReAction tag indices");
	return prefix[keys[field].family] | keys[field].low;
}

static void widgetTags(struct TagItem *tags, const UBYTE *fields, va_list values)
{
#define CHECK_VALUE(name, tag, value) _Static_assert((ULONG)(value) <= 255, "Fixed value exceeds one byte");
	NATIVE_FIXED_TAGS(CHECK_VALUE)
#undef CHECK_VALUE
#define NATIVE_DATA(name, tag, value) value,
	static const UBYTE fixed[] = { NATIVE_FIXED_TAGS(NATIVE_DATA) };
#undef NATIVE_DATA
	enum { firstFixed = NativeTagCount - sizeof(fixed) };
	_Static_assert(NativeTagCount <= 256, "Byte-sized field codes");
	while (*fields)
	{
		unsigned field = *fields++;
		ULONG key = field == Value_Runtime ? va_arg(values, ULONG) : nativeKey(field);
		ULONG value = field < firstFixed ? va_arg(values, ULONG) : fixed[field - firstFixed];
		*tags++ = (struct TagItem){ key, value };
	}
	tags->ti_Tag = TAG_DONE;
}

void setNativeAttrs(Object *object, struct Window *window, const UBYTE *fields, ...)
{
	struct TagItem tags[NativeTagCapacity];
	va_list values;
	va_start(values, fields);
	widgetTags(tags, fields, values);
	va_end(values);
	SetGadgetAttrsA((struct Gadget *)object, window, NULL, tags);
}

struct ColumnInfo *nativeColumns(ULONG count, const UBYTE *fields, ...)
{
	struct TagItem tags[NativeTagCapacity];
	va_list values;
	va_start(values, fields);
	widgetTags(tags, fields, values);
	va_end(values);
	return AllocLBColumnInfoA(count, tags);
}

Object *nativeWidget(struct Library *base, const UBYTE *fields, ...)
{
	struct TagItem tags[NativeTagCapacity];
	va_list values;
	va_start(values, fields);
	widgetTags(tags, fields, values);
	va_end(values);
	return NewObjectA(libraryClass(base), NULL, tags);
}

/*
 * Keep the children caller-owned until the layout is built. Both unattached
 * children and children reached before a failed construction can then be freed
 * here. A successful layout takes ownership of all of them.
 */
Object *ownedLayoutFromTags(struct IClass *layoutClass, struct TagItem *tags)
{
	BOOL complete = TRUE;
	for (const struct TagItem *tag = tags; tag->ti_Tag != TAG_DONE; tag++)
		if (tag->ti_Tag == LAYOUT_AddChild && !tag->ti_Data)
			complete = FALSE;
	Object *layout = complete ? NewObjectA(layoutClass ? layoutClass : LAYOUT_GetClass(), NULL, tags) : NULL;
	for (const struct TagItem *tag = tags; tag->ti_Tag != TAG_DONE; tag++)
	{
		if (tag->ti_Tag != LAYOUT_AddChild || !tag->ti_Data)
			continue;
		Object *child = (Object *)tag->ti_Data;
		if (layout)
			SetNativeAttrs(layout, NULL,
				ValueTag(LAYOUT_ModifyChild, child), FixedTag(NoDisposeOff));
		else
			DisposeObject(child);
	}
	return layout;
}

Object *ownedLayout(struct IClass *layoutClass, const UBYTE *fields, ...)
{
	struct TagItem tags[NativeTagCapacity];
	va_list arguments;
	va_start(arguments, fields);
	widgetTags(tags, fields, arguments);
	va_end(arguments);
	return ownedLayoutFromTags(layoutClass, tags);
}

BOOL setNativeChildLabel(Object *layout, Object *child, enum CatalogMessageId caption)
{
	Object *label = NativeWidget(LabelBase, ValueTag(LABEL_Text, catalogMessage(caption)));
	if (!label)
		return FALSE;
	SetNativeAttrs(layout, NULL, ValueTag(LAYOUT_ModifyChild, child), LayoutLabel(label));
	return TRUE;
}

/* Dialogs own their layout and open on their parent's screen. Zero dimensions let the layout size the window. */
Object *newNativeDialog(struct Window *parent, const char *title, ULONG width, ULONG height,
	Object *layout, BOOL depthGadget)
{
	if (!layout)
		return NULL;
	Object *window = NativeWidget(WindowBase, ValueTag(WA_Title, title),
		RuntimeTag(width ? WA_InnerWidth : TAG_IGNORE, width),
		RuntimeTag(height ? WA_InnerHeight : TAG_IGNORE, height),
		FixedTag(WA_Activate), FixedTag(WA_DragBar), FixedTag(WA_CloseGadget),
		ValueTag(WA_DepthGadget, depthGadget), FixedTag(WA_AutoAdjust),
		RuntimeTag(parent ? WA_CustomScreen : TAG_IGNORE, parent ? parent->WScreen : NULL),
		ValueTag(WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_GADGETUP | IDCMP_RAWKEY),
		ValueTag(WINDOW_RefWindow, parent), FixedTag(WINDOW_Position));
	if (window)
		setObjectAttribute(window, WINDOW_Layout, layout);
	else
		DisposeObject(layout);
	return window;
}

BOOL askNativeMessage(struct Window *window, const char *title, const char *buttons, const char *message)
{
	struct EasyStruct requester = { sizeof(requester), 0, (STRPTR)title, "%s", (STRPTR)buttons };
	ULONG argument = (ULONG)message;
	return EasyRequestArgs(window, &requester, NULL, &argument) == 1;
}

void showNativeMessage(struct Window *window, const char *title, const char *message)
{
	askNativeMessage(window, title, catalogMessage(GLMSG_ACKNOWLEDGE_OK), message);
}

/* Preserve raw keys for each dialog's shortcuts and pass Ctrl-C back to the main loop. */
ULONG nextNativeDialogAction(const struct NativeDialog *dialog, ULONG cancel, ULONG breakMask)
{
	for (;;)
	{
		UWORD code;
		ULONG event;
		while ((event = nextWindowEvent(dialog->object, &code)) != WMHI_LASTMSG)
		{
			ULONG kind = event & WMHI_CLASSMASK;
			if (kind == WMHI_GADGETUP)
				return event & WMHI_GADGETMASK;
			if (kind == WMHI_CLOSEWINDOW || (kind == WMHI_RAWKEY && (event & WMHI_KEYMASK) == RAWKEY_ESC))
				return cancel;
			if (kind == WMHI_RAWKEY)
				return kind | (event & WMHI_KEYMASK);
		}
		if (!dialog->signals)
			return cancel;
		if (Wait(dialog->signals | breakMask) & breakMask)
		{
			Signal(FindTask(NULL), breakMask);
			return cancel;
		}
	}
}

BOOL beginNativeRequest(struct Requester *request, struct Window *window)
{
	InitRequester(request);
	return window && Request(request, window);
}

void setNativeBusy(struct Window *window, BOOL busy)
{
	const struct TagItem tags[] = { { WA_BusyPointer, busy }, { TAG_DONE, 0 } };
	SetWindowPointerA(window, tags);
}

struct Window *openNativeWindow(Object *object)
{
	return object ? (struct Window *)sendMessage(object, (Msg)(ULONG []){ WM_OPEN, 0 }) : NULL;
}

void disposeNativeObject(Object *object)
{
	if (object)
		DisposeObject(object);
}

BOOL openNativeDialog(struct NativeDialog *dialog, struct Window *parent, Object *object)
{
	dialog->object = object;
	dialog->parent = parent;
	dialog->blocked = beginNativeRequest(&dialog->blocker, parent);
	dialog->window = dialog->blocked ? openNativeWindow(object) : NULL;
	if (!dialog->window)
		return FALSE;
	dialog->signals = nativeAttribute(object, WINDOW_SigMask, 0);
	return TRUE;
}

void closeNativeDialog(struct NativeDialog *dialog)
{
	disposeNativeObject(dialog->object);
	if (dialog->blocked)
		EndRequest(&dialog->blocker, dialog->parent);
	if (dialog->parent)
		ActivateWindow(dialog->parent);
}

void closeNativeLibrary(struct Library *library)
{
	if (library)
		CloseLibrary(library);
}

void setObjectField(Object *object, enum NativeTag field, ULONG value)
{
	struct TagItem attrs[] = { { nativeKey(field), value }, { TAG_DONE, 0 } };
	SetAttrsA(object, attrs);
}

void setNativeField(Object *object, struct Window *window, enum NativeTag field, ULONG value)
{
	struct TagItem attrs[] = { { nativeKey(field), value }, { TAG_DONE, 0 } };
	SetGadgetAttrsA((struct Gadget *)object, window, NULL, attrs);
}

__attribute__((noinline))
ULONG nativeField(Object *object, enum NativeTag field, ULONG fallback)
{
	GetAttr(nativeKey(field), object, &fallback);
	return fallback;
}

APTR nativeRowData(struct Node *row)
{
	ULONG data = 0;
	GetListBrowserNodeAttrs(row, LBNA_UserData, &data, TAG_DONE);
	return (APTR)data;
}

const char *nativeStringValue(Object *object)
{
	ULONG value = nativeAttribute(object, STRINGA_TextVal, 0);
	return value ? (const char *)value : "";
}

/* Game paths and caller drawer buffers both have GAME_PATH_CAPACITY bytes. */
const char *nativeDrawer(const char *path, char *drawer)
{
	const char *file = FilePart(path);
	size_t length = file - path;
	memcpy(drawer, path, length);
	drawer[length] = '\0';
	return file;
}


enum NativeFilePickResult pickNativeFile(struct Window *window, const char *title, const char *initial, char *path)
{
	struct FileRequester *request = AllocAslRequest(ASL_FileRequest, NULL);
	if (!request)
		return NATIVE_FILE_NO_MEMORY;

	char drawer[GAME_PATH_CAPACITY];
	const char *filename = nativeDrawer(initial, drawer);
	enum NativeFilePickResult result = NATIVE_FILE_CANCELLED;
	if (AslRequestTags(request,
		ASLFR_Window, window, ASLFR_TitleText, title, ASLFR_SleepWindow, TRUE,
		ASLFR_InitialDrawer, drawer[0] ? drawer : "PROGDIR:", ASLFR_InitialFile, filename, TAG_DONE))
	{
		result = request->fr_File[0] && copyText(path, request->fr_Drawer, GAME_PATH_CAPACITY) < GAME_PATH_CAPACITY &&
			AddPart(path, request->fr_File, GAME_PATH_CAPACITY) ? NATIVE_FILE_CHOSEN : NATIVE_FILE_INVALID;
	}
	FreeAslRequest(request);
	return result;
}
