#include "product-identity.h"
/* Capture the launcher window from the public Workbench screen as P6 PPM. */
#include <exec/types.h>
#include <graphics/gfx.h>
#include <graphics/rastport.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;

static struct Window *findLauncherWindow(struct Screen *screen)
{
	struct Window *window;
	for (window = screen->FirstWindow; window; window = window->NextWindow)
	{
		const char *title = window->Title;
		if (title && (!strcmp(title, APP_DISPLAY_NAME) || !strncmp(title, APP_DISPLAY_NAME " -", sizeof(APP_DISPLAY_NAME " -") - 1)))
			return window;
	}
	return NULL;
}

static BOOL writeSnapshot(struct Screen *screen, const char *title, const char *path,
	LONG windowLeft, LONG windowTop, LONG windowWidth, LONG windowHeight)
{
	LONG left = windowLeft;
	LONG top = windowTop;
	LONG right = left + windowWidth;
	LONG bottom = top + windowHeight;
	LONG pitch, width, height, depth, colors;
	UBYTE *pixels = NULL;
	UBYTE *rgbRow = NULL;
	ULONG *palette = NULL;
	struct RastPort temporary;
	BOOL hasTemporary = FALSE;
	FILE *output = NULL;
	BOOL success = FALSE;

	if (left < 0) left = 0;
	if (top < 0) top = 0;
	if (right > screen->Width) right = screen->Width;
	if (bottom > screen->Height) bottom = screen->Height;
	width = right - left;
	height = bottom - top;
	depth = GetBitMapAttr(screen->RastPort.BitMap, BMA_DEPTH);
	if (width <= 0 || height <= 0 || depth <= 0 || depth > 8 || !screen->ViewPort.ColorMap)
		goto done;

	pitch = (width + 15) & ~15;
	pixels = AllocVec((ULONG)pitch * height, MEMF_PUBLIC);
	if (!pixels)
		goto done;

	InitRastPort(&temporary);
	temporary.BitMap = AllocBitMap((ULONG)width, 1, (ULONG)depth,
		GetBitMapAttr(screen->RastPort.BitMap, BMA_FLAGS) & BMF_INTERLEAVED, NULL);
	if (!temporary.BitMap)
		goto done;
	hasTemporary = TRUE;

	if (ReadPixelArray8(&screen->RastPort, (UWORD)left, (UWORD)top,
		(UWORD)(right - 1), (UWORD)(bottom - 1), pixels, &temporary) != width * height)
		goto done;

	colors = 1L << depth;
	palette = AllocVec((ULONG)colors * 3 * sizeof(*palette), MEMF_PUBLIC | MEMF_CLEAR);
	if (!palette)
		goto done;
	GetRGB32(screen->ViewPort.ColorMap, 0, colors, palette);

	output = fopen(path, "wb");
	if (!output)
		goto done;
	if (fprintf(output, "P6\n# window=%s bounds=%ld,%ld,%ld,%ld fontHeight=%d\n%ld %ld\n255\n",
		title, left, top, width, height,
		screen->Font ? (int)screen->Font->ta_YSize : 0, width, height) < 0)
		goto done;

	size_t rowSize = (size_t)width * 3;
	rgbRow = AllocVec(rowSize, MEMF_PUBLIC);
	if (!rgbRow)
		goto done;

	for (LONG y = 0; y < height; y++)
	{
		const UBYTE *indices = pixels + y * pitch;
		UBYTE *rgb = rgbRow;
		for (LONG x = 0; x < width; x++)
		{
			ULONG pen = indices[x];
			if (pen >= (ULONG)colors)
				goto done;
			const ULONG *entry = palette + pen * 3;
			*rgb++ = (UBYTE)(entry[0] >> 24);
			*rgb++ = (UBYTE)(entry[1] >> 24);
			*rgb++ = (UBYTE)(entry[2] >> 24);
		}
		if (fwrite(rgbRow, 1, rowSize, output) != rowSize)
			goto done;
	}
	success = TRUE;

done:
	if (output && fclose(output) != 0)
		success = FALSE;
	if (hasTemporary)
	{
		WaitBlit();
		FreeBitMap(temporary.BitMap);
	}
	if (rgbRow) FreeVec(rgbRow);
	if (palette) FreeVec(palette);
	if (pixels) FreeVec(pixels);
	return success;
}

int main(int argc, char **argv)
{
	const char *output = argc > 1 ? argv[1] : "LauncherTest:gamelaunch-window.ppm";
	BOOL active = argc >= 3 && !strcmp(argv[2], "ACTIVE");
	const char *expectedTitle = active && argc == 4 ? argv[3] : NULL;
	struct Screen *screen = NULL;
	struct Window *window = NULL;
	char title[256], fontName[128] = "";
	UWORD fontSize = 0;
	LONG left = 0, top = 0, width = 0, height = 0;
	int result = 10;

	IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 39);
	GfxBase = (struct GfxBase *)OpenLibrary("graphics.library", 39);
	if (!IntuitionBase || !GfxBase)
	{
		puts("FAIL: intuition.library or graphics.library version 39 unavailable");
		goto done;
	}

	screen = LockPubScreen("Workbench");
	if (!screen)
	{
		puts("FAIL: unable to lock the Workbench public screen");
		goto done;
	}

	for (int attempt = 0; attempt < 240; attempt++)
	{
		ULONG lock = LockIBase(0);
		window = active ? IntuitionBase->ActiveWindow : findLauncherWindow(screen);
		if (window && (window->WScreen != screen || !window->Title ||
		    (expectedTitle && strcmp(window->Title, expectedTitle))))
			window = NULL;
		if (window)
		{
			strncpy(title, window->Title, sizeof(title) - 1);
			title[sizeof(title) - 1] = '\0';
			left = window->LeftEdge;
			top = window->TopEdge;
			width = window->Width;
			height = window->Height;
			const struct TextFont *font = window->RPort->Font;
			if (font)
			{
				fontSize = font->tf_YSize;
				if (font->tf_Message.mn_Node.ln_Name)
					snprintf(fontName, sizeof(fontName), "%s", font->tf_Message.mn_Node.ln_Name);
			}
		}
		UnlockIBase(lock);
		if (window)
			break;
		Delay(10);
	}
	if (!window)
	{
		printf("FAIL: no matching Workbench window found%s%s\n",
		       expectedTitle ? ": " : "", expectedTitle ? expectedTitle : "");
		goto done;
	}

	if (!writeSnapshot(screen, title, output, left, top, width, height))
	{
		printf("FAIL: could not capture %s\n", output);
		goto done;
	}
	printf("PASS: captured %s at %ld,%ld %ldx%ld, Workbench font height %d\n",
		title, left, top, width, height,
		screen->Font ? (int)screen->Font->ta_YSize : 0);
	printf("Capture raster font: %s %u\n", fontName, (unsigned)fontSize);
	result = 0;

done:
	if (screen)
		UnlockPubScreen(NULL, screen);
	if (GfxBase)
		CloseLibrary((struct Library *)GfxBase);
	if (IntuitionBase)
		CloseLibrary((struct Library *)IntuitionBase);
	return result;
}
