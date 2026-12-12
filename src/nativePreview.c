/* Selection previews for the native ReAction window. */
#include <string.h>

#include <clib/alib_protos.h>
#include <datatypes/pictureclass.h>
#include <gadgets/space.h>
#include <dos/dosextens.h>
#include <graphics/scale.h>
#include <intuition/cghooks.h>
#include <intuition/imageclass.h>
#include <images/bevel.h>
#include <workbench/icon.h>
#include <proto/dos.h>
#include <proto/exec.h>
#if defined(__m68k__) && !defined(__mc68020__)
#include <proto/utility.h>
#endif
#include <proto/icon.h>
#include <proto/intuition.h>
#include <proto/layout.h>
#define __NOLIBBASE__
#include <proto/datatypes.h>
#include <proto/graphics.h>
#undef __NOLIBBASE__

#include "nativeControls.h"
#include "nativePreview.h"
#include "nativeLocale.h"
#include "strfuncs.h"
#undef SetGadgetAttrs

/* The icon.library vector takes tags in A4. The linker-library stub preserves the small-data base. */
#undef GetIconRectangleA

#define GAME_SCREENSHOT_FILE "preview.iff"

/* Give the bevel room to report its actual insets on the first layout. */
enum { MIN_PREVIEW_SLOT = 16 };

static struct Library *DataTypesBase;
static struct Library *SpaceBase;
static struct GfxBase *GfxBase;

/* Measure and draw without the icon border so the image fits the preview canvas. */
static const struct TagItem borderless[] = { { ICONDRAWA_Borderless, TRUE }, { TAG_DONE, 0 } };
static const char shortMissingPreview[] = "N/A";

static void clearPreview(struct NativePreview *preview)
{
	preview->missingText = NULL;
	preview->sourceWidth = preview->sourceHeight = 0;
	if (preview->bitmap)
		WaitBlit();
	if (preview->picture)
	{
		DisposeDTObject(preview->picture);
		preview->picture = NULL;
	}
	else if (preview->bitmap)
		FreeBitMap(preview->bitmap);
	preview->bitmap = NULL;
	if (preview->icon)
	{
		FreeDiskObject(preview->icon);
		preview->icon = NULL;
	}
}

/* Use one scaling calculation for pictures, icons and the preview layout. */
__attribute__((noinline))
static BOOL fitArtwork(ULONG *width, ULONG *height, ULONG maxWidth, ULONG maxHeight)
{
	if (*width <= maxWidth && *height <= maxHeight)
		return FALSE;
#if defined(__m68k__) && !defined(__mc68020__)
	ULONG horizontal = UMult32(*width, maxHeight);
	ULONG vertical = UMult32(*height, maxWidth);
#else
	ULONG horizontal = *width * maxHeight;
	ULONG vertical = *height * maxWidth;
#endif
	if (horizontal > vertical)
	{
#if defined(__m68k__) && !defined(__mc68020__)
		*height = UDivMod32(vertical, *width);
#else
		*height = vertical / *width;
#endif
		*width = maxWidth;
	}
	else
	{
	#if defined(__m68k__) && !defined(__mc68020__)
		*width = UDivMod32(horizontal, *height);
#else
		*width = horizontal / *height;
#endif
		*height = maxHeight;
	}
	if (!*width)
		*width = 1;
	if (!*height)
		*height = 1;
	return TRUE;
}

enum PreviewTextKind { PREVIEW_CAPTION, DETAIL_TITLE, DETAIL_FIELD };
enum { DETAIL_LINE_PADDING = 6 };

static void drawPreviewText(const char *label, const struct IBox *box, const struct gpRender *render,
	enum PreviewTextKind kind)
{
	const WORD overstrike = kind == DETAIL_TITLE ? NATIVE_TITLE_OVERSTRIKE : 0;
	const WORD inset = kind == PREVIEW_CAPTION ? 0 : 2;
	const int availableWidth = nativeTextFitWidth(box->Width, inset, overstrike);
	struct RastPort *raster = render->gpr_RPort;
	if (!label[0] || !availableWidth)
		return;
	/* Keep the window's raster state out of the text renderer. */
	struct RastPort text;
	InitRastPort(&text);
	text.Layer = raster->Layer;
	text.BitMap = raster->BitMap;
	const struct DrawInfo *draw = render->gpr_GInfo ? render->gpr_GInfo->gi_DrInfo : NULL;
	SetFont(&text, draw ? draw->dri_Font : raster->Font);
	SetAPen(&text, draw ? draw->dri_Pens[TEXTPEN] : 1);
	SetDrMd(&text, JAM1);
	struct TextExtent extent;
	UWORD length = strlen(label);
	UWORD fitted;
	for (;;)
	{
		fitted = TextFit(&text, (STRPTR)label, length, &extent, NULL, 1, availableWidth, box->Height);
		if (kind != PREVIEW_CAPTION || fitted == length)
			break;
		if (label == shortMissingPreview)
			return;
		label = shortMissingPreview;
		length = sizeof(shortMissingPreview) - 1;
	}
	if (!fitted)
		return;

	LONG verticalSpace = box->Height - text.TxHeight;
	if (verticalSpace < 0)
		return;
	LONG left = box->Left + inset - extent.te_Extent.MinX;
	const LONG top = box->Top + verticalSpace / 2 + text.TxBaseline;
	if (kind == PREVIEW_CAPTION)
	{
		LONG width = extent.te_Extent.MaxX - extent.te_Extent.MinX + 1;
		left += (box->Width - width) / 2;
	}
	/* Overstrike the heading without changing the shared font's soft style. */
	WORD passes = 1 + overstrike;
	do
	{
		Move(&text, left, top);
		Text(&text, (STRPTR)label, fitted);
		left++;
	} while (--passes);
}

static ULONG __saveds renderPreview(struct Hook *hook __asm("a0"), Object *space __asm("a2"),
	struct gpRender *render __asm("a1"))
{
	const struct NativePreview *preview = hook->h_Data;
	const struct IBox *box = (const struct IBox *)nativeAttribute(space, SPACE_AreaBox, 0);
	if (!box || box->Width <= 0 || box->Height <= 0)
		return 0;
	if (space != preview->area)
	{
		/* Restore the background before replacing any of the transparent text. */
		EraseRect(render->gpr_RPort, box->Left, box->Top,
			box->Left + box->Width - 1, box->Top + box->Height - 1);
		struct IBox row = *box;
		row.Height = preview->detailLineHeight;
		WORD remaining = box->Height;
		for (int line = 0; line < NATIVE_DETAIL_LINES && remaining >= row.Height; line++)
		{
			drawPreviewText(preview->detailText[line], &row, render, line ? DETAIL_FIELD : DETAIL_TITLE);
			row.Top += row.Height;
			remaining -= row.Height;
		}
		return 0;
	}
	if (preview->missingText)
	{
		drawPreviewText(preview->missingText, box, render, PREVIEW_CAPTION);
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
	BPTR lock = Lock(path, ACCESS_READ);
	if (!lock)
		return FALSE;
	UnLock(lock);
	if (!DataTypesBase)
		DataTypesBase = OpenLibrary("datatypes.library", 45);
	if (!DataTypesBase)
		return FALSE;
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
	ULONG width = sourceWidth, height = sourceHeight;
	BOOL scaled = fitArtwork(&width, &height, preview->width, preview->height);
	if (scaled && !DoMethod(picture, PDTM_SCALE, width, height, 0))
	{
		preview->retryOnGrowth = TRUE;
		DisposeDTObject(picture);
		return FALSE;
	}
	struct GadgetInfo info = { .gi_Screen = window->WScreen, .gi_Window = window };
	struct gpLayout layout = { DTM_PROCLAYOUT, &info, TRUE };
	DoMethodA(picture, (Msg)&layout);
	struct BitMap *bitmap = NULL;
	GetDTAttrs(picture, PDTA_DestBitMap, &bitmap, TAG_DONE);
	if (!bitmap)
	{
		preview->retryOnGrowth = scaled;
		DisposeDTObject(picture);
		return FALSE;
	}
	preview->picture = picture;
	preview->bitmap = bitmap;
	preview->sourceWidth = sourceWidth;
	preview->sourceHeight = sourceHeight;
	preview->pictureWidth = width;
	preview->pictureHeight = height;
	return TRUE;
}

/* Composite the icon once on the same screen background used by the preview bevel. */
static struct BitMap *scaleIcon(struct NativePreview *preview, struct Window *window,
	ULONG width, ULONG height)
{
	ULONG sourceWidth = preview->sourceWidth, sourceHeight = preview->sourceHeight;
	/* Respect the classic raster width and BitMapScale factor limits. */
	if (!GfxBase || sourceWidth > 1024 || sourceHeight > 16383)
		return NULL;
	struct BitMap *friend = window->RPort->BitMap;
	ULONG depth = GetBitMapAttr(friend, BMA_DEPTH);
	struct BitMap *source = AllocBitMap(sourceWidth, sourceHeight, depth, 0, friend);
	if (!source)
		return NULL;
	struct BitMap *scaled = AllocBitMap(width, height, depth, 0, friend);
	if (scaled)
	{
		struct RastPort raster;
		InitRastPort(&raster);
		raster.BitMap = source;
		struct DrawInfo *info = GetScreenDrawInfo(window->WScreen);
		SetRast(&raster, info ? info->dri_Pens[BACKGROUNDPEN] : 0);
		if (info)
			FreeScreenDrawInfo(window->WScreen, info);
		DrawIconStateA(&raster, preview->icon, NULL, -preview->iconLeft, -preview->iconTop,
			IDS_NORMAL, borderless);
		struct BitScaleArgs scale = {
			.bsa_SrcWidth = sourceWidth, .bsa_SrcHeight = sourceHeight,
			.bsa_XSrcFactor = sourceWidth, .bsa_XDestFactor = width,
			.bsa_YSrcFactor = sourceHeight, .bsa_YDestFactor = height,
			.bsa_SrcBitMap = source, .bsa_DestBitMap = scaled,
		};
		WaitBlit();
		BitMapScale(&scale);
		WaitBlit();
	}
	FreeBitMap(source);
	return scaled;
}

static void loadGamePreview(struct NativePreview *preview, struct Window *window, const struct GameRecord *game)
{
	char path[GAME_PATH_CAPACITY];
	nativeDrawer(game->path, path);
	if (AddPart(path, GAME_SCREENSHOT_FILE, sizeof(path)) && loadPicture(preview, window, path))
		return;
	size_t length = copyText(path, game->path, sizeof(path));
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
		if ((UWORD)width && (UWORD)height)
		{
			preview->sourceWidth = width;
			preview->sourceHeight = height;
			preview->iconLeft = bounds.MinX;
			preview->iconTop = bounds.MinY;
			if (!fitArtwork(&width, &height, preview->width, preview->height) ||
			    (preview->bitmap = scaleIcon(preview, window, width, height)))
			{
				preview->pictureWidth = width;
				preview->pictureHeight = height;
				return;
			}
			preview->retryOnGrowth = TRUE;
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
	preview->retryOnGrowth = FALSE;
	if (game)
	{
		/* Automatic preview reads should never put up an insert-volume requester. */
		struct Process *process = (struct Process *)FindTask(NULL);
		APTR oldWindow = process->pr_WindowPtr;
		process->pr_WindowPtr = (APTR)~0UL;
		loadGamePreview(preview, window, game);
		process->pr_WindowPtr = oldWindow;
		if (!preview->bitmap && !preview->icon)
			preview->missingText = catalogMessage(GLMSG_DETAILS_PREVIEW_UNAVAILABLE);
	}
	redrawNativePreviewGadget(preview->area, window);
}

void redrawNativePreviewGadget(Object *gadget, struct Window *window)
{
	struct gpRender render = { GM_RENDER, NULL, window->RPort, GREDRAW_REDRAW };
	DoGadgetMethodA((struct Gadget *)gadget, window, NULL, (Msg)&render);
}

BOOL fitNativePreview(struct NativePreview *preview, struct Window *window, Object *root, Object *browser)
{
	if (!preview->area)
		return FALSE;
	struct Gadget *placement = (struct Gadget *)preview->placement;
	if (!preview->reservedHeight)
	{
		ULONG area = nativeAttribute(preview->area, SPACE_AreaBox, 0);
		const struct IBox *box = (const struct IBox *)area;
		const struct Gadget *slot = (const struct Gadget *)preview->area;
		if (!box || box->Width <= 0 || box->Height <= 0 || placement->Width <= 0)
			return FALSE;
		preview->frameWidth = slot->Width - box->Width;
		preview->frameHeight = slot->Height - box->Height;
		struct LayoutLimits limits;
		struct TextFont *font = window->RPort->Font;
		LayoutLimits(placement, &limits, font, window->WScreen);
		preview->reservedWidth = window->Width - placement->Width +
			limits.MinWidth - MIN_PREVIEW_SLOT + preview->frameWidth;

		/* ListBrowser's minimum domain estimates the height of five rows and its title. */
		LayoutLimits((struct Gadget *)browser, &limits, font, window->WScreen);
		preview->reservedHeight = window->Height - placement->Height -
			((struct Gadget *)browser)->Height + (slot->TopEdge - placement->TopEdge) +
			limits.MinHeight + preview->frameHeight;
	}
	LONG width = window->Width - preview->reservedWidth;
	LONG height = window->Height - preview->reservedHeight;
	if (width > preview->settings->width)
		width = preview->settings->width;
	if (height > preview->settings->height)
		height = preview->settings->height;
	if (width < 1)
		width = 1;
	if (height < 1)
		height = 1;
	if (preview->width == (ULONG)width && preview->height == (ULONG)height)
		return FALSE;
	BOOL retry = preview->retryOnGrowth && (width > preview->width || height > preview->height);
	preview->width = width;
	preview->height = height;
	ULONG slotHeight = height + preview->frameHeight;
	SetGadgetAttrs(placement, window, NULL,
		LAYOUT_ModifyChild, preview->area, CHILD_MinWidth, width + preview->frameWidth,
		CHILD_MinHeight, slotHeight, CHILD_MaxHeight, slotHeight, TAG_DONE);
	FlushLayoutDomainCache((struct Gadget *)root);
	RethinkLayout((struct Gadget *)root, window, NULL, TRUE);
	if (retry || !preview->sourceWidth)
		return retry;
	ULONG artWidth = preview->sourceWidth, artHeight = preview->sourceHeight;
	fitArtwork(&artWidth, &artHeight, width, height);
	return artWidth != preview->pictureWidth || artHeight != preview->pictureHeight;
}

Object *newNativeDetailText(struct NativePreview *preview, const struct Screen *screen,
	char text[NATIVE_DETAIL_LINES][GAME_TITLE_CAPACITY])
{
	if (!SpaceBase)
		SpaceBase = OpenLibrary("gadgets/space.gadget", 45);
	if (!GfxBase)
		GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 39);
	if (!SpaceBase || !GfxBase)
		return NULL;
	preview->renderHook.h_Entry = (HOOKFUNC)renderPreview;
	preview->renderHook.h_Data = preview;
	preview->detailText = text;
	preview->detailLineHeight = screen->RastPort.TxHeight + DETAIL_LINE_PADDING;
	return NativeWidget(SpaceBase, FixedTag(GA_ReadOnly),
		ValueTag(SPACE_MinHeight, NATIVE_DETAIL_LINES * preview->detailLineHeight),
		ValueTag(SPACE_RenderHook, &preview->renderHook));
}

void configureNativePreview(struct NativePreview *preview, Object *placement,
	const struct NativeScreenshotPreferences *settings)
{
	preview->placement = placement;
	preview->settings = settings;
	preview->width = preview->height = 1;
	/* SPACE_Transparent is false so the previous preview is cleared. */
	preview->area = NativeWidget(SpaceBase, FixedTag(SPACE_BevelStyle), FixedTag(SPACE_Transparent),
		FixedTag(GA_ReadOnly), ValueTag(SPACE_RenderHook, &preview->renderHook));
	if (preview->area)
	{
		SetGadgetAttrs((struct Gadget *)placement, NULL, NULL,
			LAYOUT_Inverted, TRUE,
			LAYOUT_AddChild, preview->area, CHILD_WeightedWidth, 0,
			CHILD_MinWidth, MIN_PREVIEW_SLOT, CHILD_MinHeight, MIN_PREVIEW_SLOT,
			LAYOUT_Inverted, FALSE, TAG_DONE);
	}
}

void detachNativePreview(struct NativePreview *preview)
{
	preview->area = NULL;
	preview->reservedHeight = 0;
	clearPreview(preview);
}

void closeNativePreview(struct NativePreview *preview)
{
	clearPreview(preview);
	closeNativeLibrary(SpaceBase);
	closeNativeLibrary(DataTypesBase);
	closeNativeLibrary((struct Library *)GfxBase);
}
