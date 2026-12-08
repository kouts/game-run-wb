/* Shared ReAction button and label constructors. */
#include <stdarg.h>
#include <string.h>
#include <clib/alib_protos.h>
#include <gadgets/button.h>
#include <gadgets/checkbox.h>
#include <gadgets/layout.h>
#include <gadgets/string.h>
#include <images/bevel.h>
#include <intuition/gadgetclass.h>
#include <libraries/asl.h>
#include <libraries/keymap.h>
#include <proto/asl.h>
#include <proto/button.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/label.h>
#include <proto/layout.h>
#include <proto/listbrowser.h>
#include <proto/window.h>
#include <reaction/reaction_macros.h>

#include "libraryGames.h"
#include "libraryVectors.h"
#include "nativeControls.h"
#include "strfuncs.h"

Object *newCatalogButton(enum CatalogMessageId message, ULONG id)
{
	return newNativeClassObject(ButtonBase, GA_Text, catalogMessage(message),
		GA_ID, id, GA_RelVerify, TRUE, TAG_DONE);
}

Object *newCatalogLabel(enum CatalogMessageId message)
{
	return newNativeClassObject(LabelBase, LABEL_Text, catalogMessage(message), TAG_DONE);
}

Object *newTextLine(const char *text, enum NativeTextStyle style)
{
	return newNativeClassObject(ButtonBase, NATIVE_TEXT_LINE_TAGS(text, style));
}

Object *newNativeCheckBox(struct Library *library, enum CatalogMessageId caption, BOOL value)
{
	return newNativeClassObject(library,
		GA_Text, catalogMessage(caption), GA_TabCycle, TRUE, GA_RelVerify, TRUE,
		CHECKBOX_Checked, value, TAG_DONE);
}

BOOL nativeChecked(Object *object)
{
	ULONG value;
	if (GetAttr(CHECKBOX_Checked, object, &value))
		return value != 0;
	return (((struct Gadget *)object)->Flags & GFLG_SELECTED) != 0;
}

Object *newNativeDialogList(ULONG id, struct List *rows, LONG selected, BOOL scroller)
{
	return newNativeClassObject(ListBrowserBase,
		GA_ID, id, GA_RelVerify, TRUE, LISTBROWSER_ShowSelected, TRUE,
		LISTBROWSER_VerticalProp, scroller, LISTBROWSER_Labels, rows,
		LISTBROWSER_Selected, selected, selected < 0 ? TAG_IGNORE : LISTBROWSER_MakeVisible,
		selected, TAG_DONE);
}

/* The 68k stack varargs are the tag list expected by NewObjectA. */

Object *newNativeClassObject(struct Library *classLibrary, ...)
{
	va_list tags;
	va_start(tags, classLibrary);
	Object *object = NewObjectA(libraryClass(classLibrary), NULL, (struct TagItem *)tags);
	va_end(tags);
	return object;
}

Object *newNativeOuterLayout(ULONG reserved, ...)
{
	va_list children;
	va_start(children, reserved);
	Object *layout = newNativeClassObject(LayoutBase, LAYOUT_Orientation, LAYOUT_ORIENT_VERT,
		LAYOUT_SpaceOuter, TRUE, LAYOUT_SpaceInner, TRUE, TAG_MORE, children, TAG_DONE);
	va_end(children);
	return layout;
}

/* Dialogs own their layout and open on their parent's screen. Zero dimensions let the layout size the window. */
Object *newNativeDialog(struct Window *parent, const char *title, ULONG width, ULONG height,
	Object *layout, BOOL depthGadget)
{
	if (!layout)
		return NULL;
	Object *window = newNativeClassObject(WindowBase,
		WA_Title, title,
		width ? WA_InnerWidth : TAG_IGNORE, width,
		height ? WA_InnerHeight : TAG_IGNORE, height,
		WA_Activate, TRUE, WA_DragBar, TRUE, WA_CloseGadget, TRUE,
		WA_DepthGadget, depthGadget, WA_AutoAdjust, TRUE,
		parent ? WA_CustomScreen : TAG_IGNORE, parent ? parent->WScreen : NULL,
		WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_GADGETUP | IDCMP_RAWKEY,
		WINDOW_RefWindow, parent, WINDOW_Position, WPOS_CENTERWINDOW,
	End;
	if (window)
		SetAttrs(window, WINDOW_Layout, layout, TAG_DONE);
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

void showNativeMessage(struct Window *window, const char *title, const char *button, const char *message)
{
	askNativeMessage(window, title, button, message);
}

/* Preserve raw keys for each dialog's shortcuts and pass Ctrl-C back to the main loop. */
ULONG nextNativeDialogAction(Object *dialog, ULONG signals, ULONG cancel, ULONG breakMask)
{
	for (;;)
	{
		UWORD code;
		ULONG event;
		while ((event = RA_HandleInput(dialog, &code)) != WMHI_LASTMSG)
		{
			ULONG kind = event & WMHI_CLASSMASK;
			if (kind == WMHI_GADGETUP)
				return event & WMHI_GADGETMASK;
			if (kind == WMHI_CLOSEWINDOW || (kind == WMHI_RAWKEY && (event & WMHI_KEYMASK) == RAWKEY_ESC))
				return cancel;
			if (kind == WMHI_RAWKEY)
				return kind | (event & WMHI_KEYMASK);
		}
		if (!signals)
			return cancel;
		if (Wait(signals | breakMask) & breakMask)
		{
			Signal(FindTask(NULL), breakMask);
			return cancel;
		}
	}
}

void disposeNativeObject(Object *object)
{
	if (object)
		DisposeObject(object);
}

void closeNativeLibrary(struct Library *library)
{
	if (library)
		CloseLibrary(library);
}

void setNativeAttribute(Object *object, struct Window *window, ULONG tag, ULONG value)
{
	struct TagItem attrs[] = { { tag, value }, { TAG_DONE, 0 } };
	SetGadgetAttrsA((struct Gadget *)object, window, NULL, attrs);
}

__attribute__((noinline))
ULONG nativeAttribute(Object *object, ULONG tag, ULONG fallback)
{
	GetAttr(tag, object, &fallback);
	return fallback;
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
