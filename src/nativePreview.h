#ifndef NATIVE_PREVIEW_H
#define NATIVE_PREVIEW_H

#include <intuition/intuition.h>
#include <utility/hooks.h>
#include "libraryGames.h"
#include "nativeSettings.h"

enum { NATIVE_DETAIL_LINES = 5 };
#define NATIVE_DETAIL_GENRE_LINE 1

/* The selected game's picture, icon, or missing-preview label. */
struct NativePreview
{
	Object *area;
	Object *placement;
	Object *picture;
	struct BitMap *bitmap;
	struct DiskObject *icon;
	const struct NativeScreenshotPreferences *settings;
	const char *missingText;
	struct Hook renderHook;
	const char (*detailText)[GAME_TITLE_CAPACITY];
	const UBYTE *detailCaption;
	UWORD width, height, detailLineHeight;
	ULONG pictureWidth, pictureHeight;
	UWORD sourceWidth, sourceHeight;
	WORD reservedWidth, reservedHeight;
	WORD frameWidth, frameHeight;
	WORD iconLeft, iconTop;
	BOOL retryOnGrowth;
};

/* The details gadget borrows the window's title and metadata text, and the caption length of each line. */
Object *newNativeDetailText(struct NativePreview *preview, const struct Screen *screen,
	char text[NATIVE_DETAIL_LINES][GAME_TITLE_CAPACITY], const UBYTE caption[NATIVE_DETAIL_LINES]);
void redrawNativePreviewGadget(Object *gadget, struct Window *window);
/* Reserve space while constructing the details pane. Preview files load on selection. */
void configureNativePreview(struct NativePreview *preview,
	Object *placement, const struct NativeScreenshotPreferences *settings);
/* Fit the laid-out game page. TRUE means the selected artwork needs preparing again. */
BOOL fitNativePreview(struct NativePreview *preview, struct Window *window, Object *root, Object *browser);
void updateNativePreview(struct NativePreview *preview, struct Window *window, const struct GameRecord *game);
/* Forget the area before its parent group is disposed. */
void detachNativePreview(struct NativePreview *preview);
void closeNativePreview(struct NativePreview *preview);

#endif
