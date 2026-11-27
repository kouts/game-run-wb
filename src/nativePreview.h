#ifndef GAMELAUNCH_NATIVE_PREVIEW_H
#define GAMELAUNCH_NATIVE_PREVIEW_H

#include <intuition/intuition.h>
#include <utility/hooks.h>
#include "libraryGames.h"
#include "nativeSettings.h"

/*
 * The selected game's picture or icon in the details strip. An empty selection shows nothing.
 * The bundled fallback is decoded on first use and kept for later games without their own
 * picture until the preview size, screen or settings change.
 */
struct NativePreview
{
	Object *area;
	Object *picture;
	struct BitMap *bitmap;
	struct DiskObject *icon;
	struct Hook renderHook;
	ULONG width, height;
	ULONG pictureWidth, pictureHeight;
	Object *fallback;
	struct BitMap *fallbackBitmap;
	ULONG fallbackWidth, fallbackHeight;
	struct Screen *fallbackScreen;
	BOOL showFallback;
};

/* Reserve space while constructing the details pane. Preview files load on selection. */
void configureNativePreview(struct NativePreview *preview, const struct Screen *screen,
	Object *placement, const struct NativeScreenshotPreferences *settings);
void updateNativePreview(struct NativePreview *preview, struct Window *window, const struct GameRecord *game);
/* Forget the area before its parent group is disposed. Keeps the cached fallback. */
void detachNativePreview(struct NativePreview *preview);
void closeNativePreview(struct NativePreview *preview);

#endif
