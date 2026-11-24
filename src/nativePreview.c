/* Selection previews for the native ReAction window. */
#include <string.h>

#include <clib/alib_protos.h>
#include <datatypes/pictureclass.h>
#include <classes/window.h>
#include <gadgets/space.h>
#include <intuition/cghooks.h>
#include <intuition/imageclass.h>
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

static struct Library *DataTypesBase;
static struct Library *SpaceBase;
static struct GfxBase *GfxBase;

static void clearPreview(struct NativePreview *preview)
{
	preview->defaultScreen = NULL;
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

static ULONG renderPreview(struct Hook *hook, Object *space, struct gpRender *render)
{
	const struct NativePreview *preview = hook->h_Data;
	ULONG value = 0;
	GetAttr(SPACE_AreaBox, space, &value);
	const struct IBox *box = (const struct IBox *)value;
	if (!box)
		return 0;
	if (preview->bitmap)
	{
		LONG width = preview->pictureWidth;
		LONG height = preview->pictureHeight;
		if (width <= box->Width && height <= box->Height)
			BltBitMapRastPort(preview->bitmap, 0, 0, render->gpr_RPort,
				box->Left + (box->Width - width) / 2, box->Top + (box->Height - height) / 2,
				width, height, 0xc0);
	}
	else if (preview->icon)
	{
		struct Rectangle bounds;
		if (GetIconRectangleA(render->gpr_RPort, preview->icon, NULL, &bounds, NULL))
		{
			LONG width = bounds.MaxX - bounds.MinX + 1;
			LONG height = bounds.MaxY - bounds.MinY + 1;
			if (width <= box->Width && height <= box->Height)
				DrawIconStateA(render->gpr_RPort, preview->icon, NULL,
					box->Left + (box->Width - width) / 2 - bounds.MinX,
					box->Top + (box->Height - height) / 2 - bounds.MinY, IDS_NORMAL, NULL);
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
	if (!strcmp(path, DEFAULT_SCREENSHOT_FILE))
		preview->defaultScreen = window->WScreen;
	return TRUE;
}

static void loadGamePreview(struct NativePreview *preview, struct Window *window, const slavesList *game)
{
	if (game)
	{
		char path[MAX_PATH_SIZE];
		size_t drawerLength = (const char *)FilePart(game->path) - game->path;
		memcpy(path, game->path, drawerLength);
		path[drawerLength] = '\0';
		if (AddPart(path, "igame.iff", sizeof(path)) && loadPicture(preview, window, path))
			return;
		size_t length = strlcpy(path, game->path, sizeof(path));
		if (length >= 6 && strcasestr(path + length - 6, ".slave"))
		{
			path[length - 6] = '\0';
			preview->icon = GetDiskObject(path);
		}
		if (!preview->icon)
			preview->icon = GetDiskObject(game->path);
		if (preview->icon)
			return;
	}
	loadPicture(preview, window, DEFAULT_SCREENSHOT_FILE);
}

void updateNativePreview(struct NativePreview *preview, struct Window *window, const slavesList *game)
{
	if (!preview->area)
		return;
	/* An empty selection can redraw the default already remapped to this screen. */
	if (game || !preview->picture || preview->defaultScreen != window->WScreen)
	{
		clearPreview(preview);
		loadGamePreview(preview, window, game);
	}
	struct gpRender render = { GM_RENDER, NULL, window->RPort, GREDRAW_REDRAW };
	DoGadgetMethodA((struct Gadget *)preview->area, window, NULL, (Msg)&render);
}

void configureNativePreview(struct NativePreview *preview, Object *windowObject,
	struct Window *window, const struct Screen *screen, Object *placement,
	const igame_settings *settings, const slavesList *game)
{
	if (!placement)
		return;
	BOOL removed = preview->area != NULL;
	if (preview->area)
	{
		SetGadgetAttrs((struct Gadget *)placement, window, NULL, LAYOUT_RemoveChild, preview->area, TAG_DONE);
		preview->area = NULL;
		clearPreview(preview);
	}
	if (!settings->hide_screenshots)
	{
		if (!SpaceBase)
			SpaceBase = OpenLibrary("gadgets/space.gadget", 45);
		if (!DataTypesBase)
			DataTypesBase = OpenLibrary("datatypes.library", 45);
		if (!GfxBase)
			GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 39);
		if (SpaceBase)
		{
			ULONG maxWidth = screen->Width / 2;
			ULONG maxHeight = screen->Height / 2;
			preview->width = settings->screenshot_width > 0 ? settings->screenshot_width : 160;
			preview->height = settings->screenshot_height > 0 ? settings->screenshot_height : 128;
			if (preview->width > maxWidth)
				preview->width = maxWidth;
			if (preview->height > maxHeight)
				preview->height = maxHeight;
			preview->renderHook.h_Entry = (HOOKFUNC)HookEntry;
			preview->renderHook.h_SubEntry = (HOOKFUNC)renderPreview;
			preview->renderHook.h_Data = preview;
			preview->area = SpaceObject,
				/* The render box excludes the two border pixels in space.gadget. */
				SPACE_MinWidth, preview->width + 2,
				SPACE_MinHeight, preview->height + 2,
				SPACE_Transparent, FALSE, /* Clear before drawing another preview. */
				GA_ReadOnly, TRUE,
				SPACE_RenderHook, &preview->renderHook,
			End;
			if (preview->area)
			{
				if (window)
					loadGamePreview(preview, window, game);
				SetGadgetAttrs((struct Gadget *)placement, window, NULL,
					LAYOUT_Inverted, TRUE,
					LAYOUT_AddChild, preview->area, CHILD_WeightedHeight, 0,
					LAYOUT_Inverted, FALSE, TAG_DONE);
			}
		}
	}
	if (window && (removed || preview->area))
		DoMethod(windowObject, WM_RETHINK);
}

void closeNativePreview(struct NativePreview *preview)
{
	clearPreview(preview);
	if (SpaceBase)
		CloseLibrary(SpaceBase);
	if (DataTypesBase)
		CloseLibrary(DataTypesBase);
	if (GfxBase)
		CloseLibrary((struct Library *)GfxBase);
}
