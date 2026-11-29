#ifndef NATIVE_CONTROLS_H
#define NATIVE_CONTROLS_H

#include <exec/types.h>
#include <intuition/classusr.h>

struct Library;
Object *newNativeClassObject(struct Library *classLibrary, ...);

Object *newNativeButton(const char *text, ULONG id);
Object *newNativeLabel(const char *text);
Object *newTextLine(const char *text, BOOL bold);

#endif
