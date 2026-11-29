/* Shared ReAction button and label constructors. */
#include <stdarg.h>
#include <intuition/gadgetclass.h>
#include <proto/intuition.h>
#include <proto/label.h>
#include <reaction/reaction_macros.h>

#include "nativeControls.h"

Object *newNativeButton(const char *text, ULONG id)
{
	return Button(text, id);
}

Object *newNativeLabel(const char *text)
{
	return LabelObject, LABEL_Text, text, End;
}

/* Each primary ReAction class used here exports GetClass at vector -30.
 * The VBCC 68k stack varargs are the tag list expected by NewObjectA. */
#ifdef __VBCC__
static Class *primaryClass(__reg("a6") struct Library *) = "\tjsr\t-30(a6)";
#else
extern Class *primaryClass(struct Library *);
#endif

Object *newNativeClassObject(struct Library *classLibrary, ...)
{
	va_list tags;
	va_start(tags, classLibrary);
	Object *object = NewObjectA(primaryClass(classLibrary), NULL, (struct TagItem *)tags);
	va_end(tags);
	return object;
}
