/* Selection previews for the native ReAction window. */
#include <string.h>

#include <clib/alib_protos.h>
#include <datatypes/pictureclass.h>
#include <gadgets/space.h>
#include <dos/dosextens.h>
#include <graphics/gfxmacros.h>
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

#include "native_controls.h"
#include "native_preview.h"
#include "native_preview_files.h"
#include "native_preview_size.h"
#include "native_locale.h"
#include "repository_draft.h"
#include "text_utilities.h"

/* Reserve a small slot until the game page has its first layout. */
enum { MIN_PREVIEW_SLOT = 16 };

static struct Library *DataTypesBase;
static struct Library *SpaceBase;
/* Opened by the launcher for the whole session. */
extern struct GfxBase *GfxBase;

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

enum {
	DETAIL_LINE_PADDING = 6, DETAIL_TEXT_PADDING = 4, DETAIL_ARTWORK_PADDING = 8,
	DETAIL_TEXT_INSET = 2, DETAIL_TEXT_GAP = 12
};
static const char ellipsis[] = "...";

/* Keep the window's raster state out of the text renderer. */
static void initTextRaster(struct RastPort *text, const struct gpRender *render)
{
	struct RastPort *raster = render->gpr_RPort;
	InitRastPort(text);
	text->Layer = raster->Layer;
	text->BitMap = raster->BitMap;
	const struct DrawInfo *draw = render->gpr_GInfo ? render->gpr_GInfo->gi_DrInfo : NULL;
	SetFont(text, draw ? draw->dri_Font : raster->Font);
	SetAPen(text, draw ? draw->dri_Pens[TEXTPEN] : 1);
	SetDrMd(text, JAM1);
}

/* The missing-preview label, centred, or the short label if the translation does not fit. */
static void drawPreviewCaption(const char *label, const struct IBox *box, const struct gpRender *render)
{
	struct RastPort text;
	initTextRaster(&text, render);
	struct TextExtent extent;
	UWORD length = strlen(label);
	if (TextFit(&text, (STRPTR)label, length, &extent, NULL, 1, box->Width, box->Height) != length)
	{
		label = shortMissingPreview;
		length = sizeof(shortMissingPreview) - 1;
		if (TextFit(&text, (STRPTR)label, length, &extent, NULL, 1, box->Width, box->Height) != length)
			return;
	}
	LONG verticalSpace = box->Height - text.TxHeight;
	if (verticalSpace < 0)
		return;
	LONG width = extent.te_Extent.MaxX - extent.te_Extent.MinX + 1;
	Move(&text, box->Left - extent.te_Extent.MinX + (box->Width - width) / 2,
		box->Top + verticalSpace / 2 + text.TxBaseline);
	Text(&text, (STRPTR)label, length);
}

/* Draw the text from left, ending before right. Text that does not fit is shortened to end in an
 * ellipsis, measured with the prefix as one string so overhang and the origin shift stay inside.
 * Overstrike draws a heading twice without changing the shared font's soft style. */
static void drawFittedText(struct RastPort *text, const char *label, UWORD length, LONG left, LONG top,
	LONG right, WORD overstrike)
{
	LONG available = nativeTextFitWidth(right - left, 0, overstrike);
	struct TextExtent extent;
	UWORD fitted = TextFit(text, (STRPTR)label, length, &extent, NULL, 1, available, text->TxHeight);
	char shortened[GAME_TITLE_CAPACITY + sizeof(ellipsis)];
	if (fitted < length)
	{
		if (fitted >= GAME_TITLE_CAPACITY)
			fitted = GAME_TITLE_CAPACITY - 1;
		while (TRUE)
		{
			memcpy(shortened, label, fitted);
			memcpy(shortened + fitted, ellipsis, sizeof(ellipsis));
			TextExtent(text, shortened, fitted + sizeof(ellipsis) - 1, &extent);
			if (extent.te_Extent.MaxX - extent.te_Extent.MinX < available)
				break;
			if (!fitted--)
				return;
		}
		label = shortened;
		length = fitted + sizeof(ellipsis) - 1;
	}
	else if (!fitted)
		return;
	left -= extent.te_Extent.MinX;
	WORD passes = 1 + overstrike;
	do
	{
		Move(text, left, top);
		Text(text, (STRPTR)label, length);
		left++;
	} while (--passes);
}

/* Center the title and metadata as one block beside the artwork. */
static void drawDetailRows(const struct NativePreview *preview, const struct IBox *box, const struct gpRender *render)
{
	struct RastPort text;
	initTextRaster(&text, render);
	const LONG textLeft = box->Left + DETAIL_TEXT_INSET;
	const LONG right = box->Left + box->Width - DETAIL_TEXT_GAP;
	const WORD lineHeight = preview->detailLineHeight;
	const WORD lineSpace = lineHeight - text.TxHeight;
	const LONG textRoom = box->Height - text.TxHeight;
	if (lineSpace < 0 || textRoom < 0 || textLeft >= right)
		return;
	int lines = 0;
	for (int line = 0; line < NATIVE_DETAIL_LINES; line++)
		if (preview->detailText[line][0])
			lines = line + 1;
	/* Only the space between visible rows contributes to the block height. */
	const int room = (UWORD)textRoom / (UWORD)lineHeight + 1;
	if (lines > room)
		lines = room;
	const LONG blockHeight = lines * lineHeight - lineSpace;
	LONG top = box->Top + (box->Height - blockHeight) / 2;
	for (int line = 0; line < lines; line++, top += lineHeight)
	{
		const char *field = preview->detailText[line];
		drawFittedText(&text, field, strlen(field), textLeft, top + text.TxBaseline, right,
			line ? 0 : NATIVE_TITLE_OVERSTRIKE);
	}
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
		drawDetailRows(preview, box, render);
		return 0;
	}
	if (preview->missingText)
	{
		drawPreviewCaption(preview->missingText, box, render);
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
	struct pdtScale scale = { PDTM_SCALE, width, height, 0 };
	if (scaled && !sendMessage(picture, (Msg)&scale))
	{
		preview->retryOnGrowth = TRUE;
		DisposeDTObject(picture);
		return FALSE;
	}
	struct GadgetInfo info = { .gi_Screen = window->WScreen, .gi_Window = window };
	struct gpLayout layout = { DTM_PROCLAYOUT, &info, TRUE };
	sendMessage(picture, (Msg)&layout);
	struct BitMap *bitmap = NULL;
	GetDTAttrs(picture, PDTA_DestBitMap, &bitmap, TAG_DONE);
	if (!bitmap)
	{
		preview->retryOnGrowth |= scaled;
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

/* Composite the icon once on the screen background. */
static struct BitMap *scaleIcon(struct NativePreview *preview, struct Window *window,
	ULONG width, ULONG height)
{
	ULONG sourceWidth = preview->sourceWidth, sourceHeight = preview->sourceHeight;
	/* Respect the classic raster width and BitMapScale factor limits. */
	if (sourceWidth > 1024 || sourceHeight > 16383)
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

/* The call claims most address registers, so it has its own frame. */
__attribute__((noinline))
static BOOL measureIcon(struct RastPort *raster, struct DiskObject *icon, struct Rectangle *bounds)
{
	return GetIconRectangleA(raster, icon, NULL, bounds, borderless);
}

static void loadGamePreview(struct NativePreview *preview, struct Window *window, const struct GameRecord *game)
{
	char path[GAME_PATH_CAPACITY];
	const size_t drawerLength = nativeDrawer(game->path, path) - game->path;
	if (loadGamePictures(path, drawerLength, preview, window, loadPicture))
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
	if (measureIcon(window->RPort, preview->icon, &bounds))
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
		APTR oldWindow = setRequesterWindow(NO_REQUESTERS);
		loadGamePreview(preview, window, game);
		setRequesterWindow(oldWindow);
		if (!preview->bitmap && !preview->icon)
			preview->missingText = catalogMessage(GLMSG_DETAILS_PREVIEW_UNAVAILABLE);
	}
	redrawNativePreviewGadget(preview->area, window);
}

void redrawNativePreviewGadget(Object *gadget, struct Window *window)
{
	gadgetMethod(gadget, window, GM_RENDER, NULL, window->RPort, GREDRAW_REDRAW);
}

static LONG detailArtworkHeight(const struct NativePreview *preview)
{
	return NATIVE_DETAIL_LINES * preview->detailLineHeight - DETAIL_LINE_PADDING + 2 * DETAIL_TEXT_PADDING;
}

ULONG nativeDetailsMaxHeight(const struct NativePreview *preview)
{
	return detailArtworkHeight(preview) + 2 * DETAIL_ARTWORK_PADDING;
}

BOOL fitNativePreview(struct NativePreview *preview, struct Window *window, Object *root, Object *browser)
{
	if (!preview->area)
		return FALSE;
	struct Gadget *placement = (struct Gadget *)preview->placement;
	const struct IBox *box = (const struct IBox *)nativeAttribute(preview->area, SPACE_AreaBox, 0);
	if (!box || box->Width <= 0 || box->Height <= 0 || placement->Width <= 0)
		return FALSE;
	if (!preview->reservedHeight)
	{
		const struct Gadget *slot = (const struct Gadget *)preview->area;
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
	LONG width = nativePreviewExtent(window->Width - window->BorderLeft - window->BorderRight,
		window->Width - preview->reservedWidth);
	const LONG maxHeight = nativePreviewExtent(window->Height - window->BorderTop - window->BorderBottom,
		window->Height - preview->reservedHeight);
	LONG height = detailArtworkHeight(preview);
	if (height > maxHeight)
		height = maxHeight;
	LONG slotHeight = height + 2 * DETAIL_ARTWORK_PADDING;
	if (slotHeight > maxHeight)
		slotHeight = maxHeight;
	LONG canvasRoom = placement->Height - preview->frameHeight;
	if (height > canvasRoom)
		height = canvasRoom;
	/* A short list can leave the artwork's limit smaller than the reserved Details strip. */
	UWORD heightLimit = slotHeight < canvasRoom ? slotHeight + preview->frameHeight : 0;
	BOOL widthChanged = preview->width != width;
	BOOL sizeChanged = widthChanged || preview->height != height;
	BOOL heightLimitChanged = preview->slotHeightLimit != heightLimit;
	BOOL retry = preview->retryOnGrowth && (width > preview->width || height > preview->height);
	/* The window keeps the reserved Details box, so a larger slot needs only the game page drawn again.
	 * A larger slot from before may extend past a smaller window, which only the root layout corrects. */
	BOOL whole = width < preview->width || height < preview->height;
	preview->width = width;
	preview->height = height;
	preview->slotHeightLimit = heightLimit;
	if (widthChanged || heightLimitChanged)
	{
		SetNativeAttrs(placement, NULL,
			ValueTag(LAYOUT_ModifyChild, preview->area), ValueTag(MinWidth, width + preview->frameWidth),
			ValueTag(CHILD_MaxHeight, heightLimit ? heightLimit : ~0UL));
		FlushLayoutDomainCache((struct Gadget *)root);
		if (whole)
			RethinkLayout((struct Gadget *)root, window, NULL, TRUE);
		else
			redrawNativeLayout(preview->placement, preview->placement, window);
		box = (const struct IBox *)nativeAttribute(preview->area, SPACE_AreaBox, 0);
	}
	if (box)
		preview->slotHeight = box->Height;
	if (!sizeChanged)
		return FALSE;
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
	if (!SpaceBase)
		return NULL;
	preview->renderHook.h_Entry = (HOOKFUNC)renderPreview;
	preview->renderHook.h_Data = preview;
	preview->detailText = text;
	preview->detailLineHeight = screen->RastPort.TxHeight + DETAIL_LINE_PADDING;
	return NativeWidget(SpaceBase, FixedTag(GA_ReadOnly),
		ValueTag(SPACE_MinHeight, NATIVE_DETAIL_LINES * preview->detailLineHeight),
		ValueTag(SPACE_RenderHook, &preview->renderHook));
}

void configureNativePreview(struct NativePreview *preview, Object *placement)
{
	preview->placement = placement;
	preview->width = preview->height = preview->slotHeight = 1;
	preview->slotHeightLimit = 0;
	/* SPACE_Transparent is false so the previous preview is cleared. */
	preview->area = NativeWidget(SpaceBase, FixedTag(SPACE_BevelStyle), FixedTag(SPACE_Transparent),
		FixedTag(GA_ReadOnly), ValueTag(SPACE_RenderHook, &preview->renderHook));
	if (preview->area)
	{
		SetNativeAttrs(placement, NULL,
			ValueTag(Child, preview->area), FixedTag(NaturalWidth),
			ValueTag(MinWidth, MIN_PREVIEW_SLOT), ValueTag(CHILD_MinHeight, MIN_PREVIEW_SLOT));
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
}
