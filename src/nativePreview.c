/* Selection previews for the native ReAction window. */
#include <string.h>

#include <clib/alib_protos.h>
#include <datatypes/pictureclass.h>
#include <gadgets/space.h>
#include <dos/dosextens.h>
#include <intuition/cghooks.h>
#include <intuition/imageclass.h>
#include <workbench/icon.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>
#include <proto/intuition.h>
#include <proto/layout.h>
#define __NOLIBBASE__
#include <proto/datatypes.h>
#include <proto/graphics.h>
#include <proto/space.h>
#undef __NOLIBBASE__
#include <reaction/reaction_macros.h>

#include "nativePreview.h"
#include "strfuncs.h"
#undef SetGadgetAttrs

/* The icon.library vector uses A4 for tags. The library stub preserves VBCC's small-data base. */
#undef GetIconRectangleA

#define GAME_SCREENSHOT_FILE "GameLaunch.iff"
#define DEFAULT_SCREENSHOT_FILE "PROGDIR:" GAME_SCREENSHOT_FILE

/* A 2-pixel allowance on each side keeps the SPACE_AreaBox at least as large as the preview. */
enum { PREVIEW_FRAME = 4 };
/*
 * The Small preset, which is also the default, saves 160 x 128 like earlier releases. The details
 * strip fits it into 120 x 96, which still holds a typical 120 x 96 game icon.
 */
enum { SMALL_CANVAS_WIDTH = 120, SMALL_CANVAS_HEIGHT = 96 };

static struct Library *DataTypesBase;
static struct Library *SpaceBase;
static struct GfxBase *GfxBase;

static void releaseFallback(struct NativePreview *preview)
{
	if (preview->fallback)
	{
		WaitBlit();
		DisposeDTObject(preview->fallback);
	}
	preview->fallback = NULL;
	preview->fallbackBitmap = NULL;
	preview->fallbackScreen = NULL;
	preview->showFallback = FALSE;
}

static void clearPreview(struct NativePreview *preview)
{
	preview->showFallback = FALSE;
	if (preview->picture)
	{
		WaitBlit();
		DisposeDTObject(preview->picture);
		preview->picture = NULL;
		preview->bitmap = NULL;
	}
	if (preview->icon)
	{
		FreeDiskObject(preview->icon);
		preview->icon = NULL;
	}
}

static ULONG __saveds renderPreview(struct Hook *hook, Object *space, struct gpRender *render)
{
	const struct NativePreview *preview = hook->h_Data;
	ULONG value = 0;
	GetAttr(SPACE_AreaBox, space, &value);
	const struct IBox *box = (const struct IBox *)value;
	if (!box)
		return 0;
	struct BitMap *bitmap = preview->bitmap;
	LONG width = preview->pictureWidth;
	LONG height = preview->pictureHeight;
	if (!bitmap && !preview->icon && preview->showFallback)
	{
		bitmap = preview->fallbackBitmap;
		width = preview->fallbackWidth;
		height = preview->fallbackHeight;
	}
	/* Pictures and icons sit at the top of the area, level with the game title beside them. */
	if (bitmap)
	{
		if (width <= box->Width && height <= box->Height)
			BltBitMapRastPort(bitmap, 0, 0, render->gpr_RPort,
				box->Left + (box->Width - width) / 2, box->Top, width, height, 0xc0);
	}
	else if (preview->icon)
	{
		/*
		 * The rectangle includes the icon border even for frameless icons, so a 120 x 96 icon
		 * would not fit the 120 x 96 canvas. The image is measured and drawn without it.
		 */
		struct TagItem borderless[] = { { ICONDRAWA_Borderless, TRUE }, { TAG_DONE, 0 } };
		struct Rectangle bounds;
		if (GetIconRectangleA(render->gpr_RPort, preview->icon, NULL, &bounds, borderless))
		{
			LONG width = bounds.MaxX - bounds.MinX + 1;
			LONG height = bounds.MaxY - bounds.MinY + 1;
			if (width <= box->Width && height <= box->Height)
				DrawIconStateA(render->gpr_RPort, preview->icon, NULL,
					box->Left + (box->Width - width) / 2 - bounds.MinX,
					box->Top - bounds.MinY, IDS_NORMAL, borderless);
		}
	}
	return 0;
}

static BOOL loadPicture(struct NativePreview *preview, struct Window *window, const char *path)
{
	if (!DataTypesBase || !GfxBase)
		return FALSE;
	BPTR lock = Lock(path, ACCESS_READ);
	if (!lock)
		return FALSE;
	UnLock(lock);
	Object *picture = NewDTObject(path,
		DTA_GroupID, GID_PICTURE, PDTA_Screen, window->WScreen, PDTA_Remap, TRUE, TAG_DONE);
	if (!picture)
		return FALSE;
	struct BitMapHeader *header = NULL;
	GetDTAttrs(picture, PDTA_BitMapHeader, &header, TAG_DONE);
	if (!header || !header->bmh_Width || !header->bmh_Height)
	{
		DisposeDTObject(picture);
		return FALSE;
	}
	ULONG sourceWidth = header->bmh_Width;
	ULONG sourceHeight = header->bmh_Height;
	ULONG width = preview->width;
	ULONG height = preview->height;
	if (sourceWidth * height > sourceHeight * width)
		height = sourceHeight * width / sourceWidth;
	else
		width = sourceWidth * height / sourceHeight;
	if (!width)
		width = 1;
	if (!height)
		height = 1;
	if ((width != sourceWidth || height != sourceHeight) &&
	    !DoMethod(picture, PDTM_SCALE, width, height, 0))
	{
		if (sourceWidth > preview->width || sourceHeight > preview->height)
		{
			DisposeDTObject(picture);
			return FALSE;
		}
		/* Keep a picture that fits when the datatype cannot enlarge it. */
		width = sourceWidth;
		height = sourceHeight;
	}
	struct GadgetInfo info = { .gi_Screen = window->WScreen, .gi_Window = window };
	struct gpLayout layout = { DTM_PROCLAYOUT, &info, TRUE };
	DoMethodA(picture, (Msg)&layout);
	struct BitMap *bitmap = NULL;
	GetDTAttrs(picture, PDTA_DestBitMap, &bitmap, TAG_DONE);
	if (!bitmap)
	{
		DisposeDTObject(picture);
		return FALSE;
	}
	preview->picture = picture;
	preview->bitmap = bitmap;
	preview->pictureWidth = width;
	preview->pictureHeight = height;
	return TRUE;
}

/* Decode the bundled fallback once per screen and size, then keep it apart from game pictures. */
static void showFallbackPreview(struct NativePreview *preview, struct Window *window)
{
	if (preview->fallback && preview->fallbackScreen == window->WScreen)
	{
		preview->showFallback = TRUE;
		return;
	}
	releaseFallback(preview);
	if (!loadPicture(preview, window, DEFAULT_SCREENSHOT_FILE))
		return;
	preview->fallback = preview->picture;
	preview->fallbackBitmap = preview->bitmap;
	preview->fallbackWidth = preview->pictureWidth;
	preview->fallbackHeight = preview->pictureHeight;
	preview->fallbackScreen = window->WScreen;
	preview->picture = NULL;
	preview->bitmap = NULL;
	preview->showFallback = TRUE;
}

static void loadGamePreview(struct NativePreview *preview, struct Window *window, const struct GameRecord *game)
{
	char path[GAME_PATH_CAPACITY];
	size_t drawerLength = (const char *)FilePart(game->path) - game->path;
	memcpy(path, game->path, drawerLength);
	path[drawerLength] = '\0';
	if (AddPart(path, GAME_SCREENSHOT_FILE, sizeof(path)) && loadPicture(preview, window, path))
		return;
	size_t length = strlcpy(path, game->path, sizeof(path));
	if (length >= 6 && findTextIgnoringCase(path + length - 6, ".slave"))
	{
		path[length - 6] = '\0';
		preview->icon = GetDiskObject(path);
	}
	if (!preview->icon)
		preview->icon = GetDiskObject(game->path);
	if (!preview->icon)
		showFallbackPreview(preview, window);
}

void updateNativePreview(struct NativePreview *preview, struct Window *window, const struct GameRecord *game)
{
	if (!preview->area)
		return;
	/* An empty selection shows the text-only details, so nothing is decoded until a game is chosen. */
	clearPreview(preview);
	if (game)
	{
		/* Browsing an offline game should use the fallback instead of an insert-volume requester. */
		struct Process *process = (struct Process *)FindTask(NULL);
		APTR oldWindow = process->pr_WindowPtr;
		process->pr_WindowPtr = (APTR)~0UL;
		loadGamePreview(preview, window, game);
		process->pr_WindowPtr = oldWindow;
	}
	struct gpRender render = { GM_RENDER, NULL, window->RPort, GREDRAW_REDRAW };
	DoGadgetMethodA((struct Gadget *)preview->area, window, NULL, (Msg)&render);
}

void configureNativePreview(struct NativePreview *preview, const struct Screen *screen,
	Object *placement, const struct NativeScreenshotPreferences *settings)
{
	if (!SpaceBase)
		SpaceBase = OpenLibrary("gadgets/space.gadget", 45);
	if (!DataTypesBase)
		DataTypesBase = OpenLibrary("datatypes.library", 45);
	if (!GfxBase)
		GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 39);
	if (!SpaceBase)
		return;

	/* Keep about 14 text rows of the screen for the controls and the game list. */
	ULONG rowHeight = (screen->Font ? screen->Font->ta_YSize : 8) + 4;
	LONG spare = (LONG)screen->Height - 14 * (LONG)rowHeight;
	ULONG maxWidth = screen->Width / 2;
	ULONG maxHeight = spare < 32 ? 32 : (ULONG)spare;
	if (maxHeight > screen->Height / 2)
		maxHeight = screen->Height / 2;
	BOOL small = nativeScreenshotSize(settings) == SCREENSHOT_SMALL;
	ULONG width = small || settings->width <= 0 ? SMALL_CANVAS_WIDTH : settings->width;
	ULONG height = small || settings->height <= 0 ? SMALL_CANVAS_HEIGHT : settings->height;
	if (width > maxWidth)
		width = maxWidth;
	if (height > maxHeight)
		height = maxHeight;
	/* The cached fallback is scaled to the previous box. */
	if (width != preview->width || height != preview->height)
		releaseFallback(preview);
	preview->width = width;
	preview->height = height;
	preview->renderHook.h_Entry = (HOOKFUNC)HookEntry;
	preview->renderHook.h_SubEntry = (HOOKFUNC)renderPreview;
	preview->renderHook.h_Data = preview;
	preview->area = SpaceObject,
		/* The render box excludes the frame, which is wider at the sides than at the top. */
		SPACE_MinWidth, preview->width + PREVIEW_FRAME,
		SPACE_MinHeight, preview->height + PREVIEW_FRAME,
		SPACE_Transparent, FALSE, /* Clear before drawing another preview. */
		GA_ReadOnly, TRUE,
		SPACE_RenderHook, &preview->renderHook,
	End;
	if (preview->area)
	{
		SetGadgetAttrs((struct Gadget *)placement, NULL, NULL,
			LAYOUT_Inverted, TRUE,
			LAYOUT_AddChild, preview->area, CHILD_WeightedWidth, 0, CHILD_WeightedHeight, 0,
			/* The strip doesn't stretch the area, so pin the box to the full preview size. */
			CHILD_MinWidth, preview->width + PREVIEW_FRAME,
			CHILD_MinHeight, preview->height + PREVIEW_FRAME,
			LAYOUT_Inverted, FALSE, TAG_DONE);
	}
}

void detachNativePreview(struct NativePreview *preview)
{
	preview->area = NULL;
	clearPreview(preview);
}

void closeNativePreview(struct NativePreview *preview)
{
	clearPreview(preview);
	releaseFallback(preview);
	if (SpaceBase)
		CloseLibrary(SpaceBase);
	if (DataTypesBase)
		CloseLibrary(DataTypesBase);
	if (GfxBase)
		CloseLibrary((struct Library *)GfxBase);
}
