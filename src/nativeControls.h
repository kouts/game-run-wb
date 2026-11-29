#ifndef GAMELAUNCH_NATIVE_CONTROLS_H
#define GAMELAUNCH_NATIVE_CONTROLS_H

#include <exec/types.h>
#include <intuition/classusr.h>

Object *newNativeButton(const char *text, ULONG id);
Object *newNativeLabel(const char *text);

#endif
