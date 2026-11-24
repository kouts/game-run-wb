#ifndef IGAME_NATIVE_PREVIEW_H
#define IGAME_NATIVE_PREVIEW_H

#include <intuition/intuition.h>
#include <utility/hooks.h>
#include "iGameExtern.h"
#include "nativeSettings.h"

struct NativePreview
{
	Object *area;
	Object *picture;
	struct BitMap *bitmap;
	struct DiskObject *icon;
	struct Hook renderHook;
	ULONG width, height;
	ULONG pictureWidth, pictureHeight;
	struct Screen *defaultScreen;
};

void configureNativePreview(struct NativePreview *preview, Object *windowObject,
	struct Window *window, const struct Screen *screen, Object *placement,
	const igame_settings *settings, const slavesList *game);
void updateNativePreview(struct NativePreview *preview, struct Window *window, const slavesList *game);
void closeNativePreview(struct NativePreview *preview);

#endif
