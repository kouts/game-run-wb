/* Selection previews for the native ReAction window. */
#include <string.h>

#include <clib/alib_protos.h>
#include <datatypes/pictureclass.h>
#include <gadgets/space.h>
#include <dos/dosextens.h>
#include <intuition/cghooks.h>
#include <intuition/imageclass.h>
#include <images/bevel.h>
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
#include "nativeLocale.h"
#include "strfuncs.h"
#undef SetGadgetAttrs

/* The icon.library vector uses A4 for tags. The library stub preserves VBCC's small-data base. */
#undef GetIconRectangleA

#define GAME_SCREENSHOT_FILE "GameLaunch.iff"

/* Allow for the read-only bevel around the preview slot. */
enum { PREVIEW_FRAME = 8 };
/*
 * The Small preset, which is also the default, saves 160 x 128 like earlier releases. The details
 * strip fits it into 120 x 96, which still holds a typical 120 x 96 game icon.
 */
enum { SMALL_CANVAS_WIDTH = 120, SMALL_CANVAS_HEIGHT = 96 };

static struct Library *DataTypesBase;
static struct Library *SpaceBase;
static struct GfxBase *GfxBase;

/* Measure and draw without the icon border so the image fits the preview canvas. */
static struct TagItem borderless[] = { { ICONDRAWA_Borderless, TRUE }, { TAG_DONE, 0 } };
static const char shortMissingPreview[] = "N/A";

static void clearPreview(struct NativePreview *preview)
{
	preview->missingText = NULL;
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

static void drawMissingPreview(const char *label, const struct IBox *box, const struct gpRender *render)
{
	struct RastPort *raster = render->gpr_RPort;
	if (!GfxBase || raster->TxHeight > box->Height)
		return;
	ULONG length = strlen(label);
	struct TextExtent extent;
	TextExtent(raster, (STRPTR)label, length, &extent);
	LONG width = extent.te_Extent.MaxX - extent.te_Extent.MinX + 1;
	if (width > box->Width)
	{
		label = shortMissingPreview;
		length = sizeof(shortMissingPreview) - 1;
		TextExtent(raster, (STRPTR)label, length, &extent);
		width = extent.te_Extent.MaxX - extent.te_Extent.MinX + 1;
		if (width > box->Width)
			return;
	}
	struct RastPort text = *raster;
	const struct DrawInfo *draw = render->gpr_GInfo ? render->gpr_GInfo->gi_DrInfo : NULL;
	SetAPen(&text, draw ? draw->dri_Pens[TEXTPEN] : 1);
	SetDrMd(&text, JAM1);
	Move(&text, box->Left + (box->Width - width) / 2 - extent.te_Extent.MinX,
		box->Top + (box->Height - text.TxHeight) / 2 + text.TxBaseline);
	Text(&text, (STRPTR)label, length);
}

static ULONG __saveds renderPreview(struct Hook *hook, Object *space, struct gpRender *render)
{
	const struct NativePreview *preview = hook->h_Data;
	ULONG value = 0;
	GetAttr(SPACE_AreaBox, space, &value);
	const struct IBox *box = (const struct IBox *)value;
	if (!box)
		return 0;
	if (preview->missingText)
	{
		drawMissingPreview(preview->missingText, box, render);
		return 0;
	}
	LONG width = preview->pictureWidth;
	LONG height = preview->pictureHeight;
	if (width > box->Width || height > box->Height)
		return 0;
	LONG left = box->Left + (box->Width - width) / 2;
	LONG top = box->Top + (box->Height - height) / 2;
	if (preview->bitmap)
		BltBitMapRastPort(preview->bitmap, 0, 0, render->gpr_RPort, left, top, width, height, 0xc0);
	else if (preview->icon)
		DrawIconStateA(render->gpr_RPort, preview->icon, NULL,
			left - preview->iconLeft, top - preview->iconTop, IDS_NORMAL, borderless);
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
		return;

	struct Rectangle bounds;
	if (GetIconRectangleA(window->RPort, preview->icon, NULL, &bounds, borderless))
	{
		ULONG width = bounds.MaxX - bounds.MinX + 1;
		ULONG height = bounds.MaxY - bounds.MinY + 1;
		if (width && height && width <= preview->width && height <= preview->height)
		{
			preview->pictureWidth = width;
			preview->pictureHeight = height;
			preview->iconLeft = bounds.MinX;
			preview->iconTop = bounds.MinY;
			return;
		}
	}
	clearPreview(preview);
}

void updateNativePreview(struct NativePreview *preview, struct Window *window, const struct GameRecord *game)
{
	if (!preview->area)
		return;
	/* The empty-selection prompt needs no preview resources. */
	clearPreview(preview);
	if (game)
	{
		/* Automatic preview reads should never put up an insert-volume requester. */
		struct Process *process = (struct Process *)FindTask(NULL);
		APTR oldWindow = process->pr_WindowPtr;
		process->pr_WindowPtr = (APTR)~0UL;
		loadGamePreview(preview, window, game);
		process->pr_WindowPtr = oldWindow;
		if (!preview->bitmap && !preview->icon)
			preview->missingText = gameLaunchMessage(GLMSG_DETAILS_PREVIEW_UNAVAILABLE);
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
	preview->width = width;
	preview->height = height;
	/* Keep the fallback legible even when the requested image is extremely narrow. */
	struct IntuiText compactLabel = { .ITextFont = screen->Font, .IText = (UBYTE *)shortMissingPreview };
	ULONG slotWidth = IntuiTextLength(&compactLabel);
	if (slotWidth < width)
		slotWidth = width;
	slotWidth += PREVIEW_FRAME;
	preview->renderHook.h_Entry = (HOOKFUNC)HookEntry;
	preview->renderHook.h_SubEntry = (HOOKFUNC)renderPreview;
	preview->renderHook.h_Data = preview;
	preview->area = SpaceObject,
		SPACE_BevelStyle, BVS_DISPLAY,
		SPACE_MinWidth, slotWidth,
		SPACE_MinHeight, preview->height + PREVIEW_FRAME,
		SPACE_Transparent, FALSE, /* Clear before drawing another preview. */
		GA_ReadOnly, TRUE,
		SPACE_RenderHook, &preview->renderHook,
	End;
	if (preview->area)
	{
		SetGadgetAttrs((struct Gadget *)placement, NULL, NULL,
			LAYOUT_Inverted, TRUE,
			/* Fill the row vertically even when the text is taller than the preview. */
			LAYOUT_AddChild, preview->area, CHILD_WeightedWidth, 0,
			CHILD_MinWidth, slotWidth,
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
	if (SpaceBase)
		CloseLibrary(SpaceBase);
	if (DataTypesBase)
		CloseLibrary(DataTypesBase);
	if (GfxBase)
		CloseLibrary((struct Library *)GfxBase);
}
