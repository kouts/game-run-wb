#ifndef GAMELAUNCH_NATIVE_PREVIEW_H
#define GAMELAUNCH_NATIVE_PREVIEW_H

#include <intuition/intuition.h>
#include <utility/hooks.h>
#include "libraryGames.h"
#include "nativeSettings.h"

/* The selected game's picture, icon, or missing-preview label. */
struct NativePreview
{
	Object *area;
	Object *picture;
	struct BitMap *bitmap;
	struct DiskObject *icon;
	const char *missingText;
	struct Hook renderHook;
	ULONG width, height;
	ULONG pictureWidth, pictureHeight;
	WORD iconLeft, iconTop;
};

/* Reserve space while constructing the details pane. Preview files load on selection. */
void configureNativePreview(struct NativePreview *preview, const struct Screen *screen,
	Object *placement, const struct NativeScreenshotPreferences *settings);
void updateNativePreview(struct NativePreview *preview, struct Window *window, const struct GameRecord *game);
/* Forget the area before its parent group is disposed. */
void detachNativePreview(struct NativePreview *preview);
void closeNativePreview(struct NativePreview *preview);

#endif
