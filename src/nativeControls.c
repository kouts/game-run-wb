/* Shared ReAction button and label constructors. */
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
