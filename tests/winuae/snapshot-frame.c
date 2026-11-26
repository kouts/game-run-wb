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
		if (title && (!strcmp(title, "GameLaunch") || !strncmp(title, "GameLaunch -", 12)))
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

	for (LONG y = 0; y < height; y++)
	{
		for (LONG x = 0; x < width; x++)
		{
			ULONG pen = pixels[y * pitch + x];
			UBYTE rgb[3];
			if (pen >= (ULONG)colors)
				goto done;
			rgb[0] = (UBYTE)(palette[pen * 3] >> 24);
			rgb[1] = (UBYTE)(palette[pen * 3 + 1] >> 24);
			rgb[2] = (UBYTE)(palette[pen * 3 + 2] >> 24);
			if (fwrite(rgb, sizeof(rgb), 1, output) != 1)
				goto done;
		}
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
	if (palette) FreeVec(palette);
	if (pixels) FreeVec(pixels);
	return success;
}

int main(int argc, char **argv)
{
	const char *output = argc > 1 ? argv[1] : "GameLaunchTest:gamelaunch-window.ppm";
	struct Screen *screen = NULL;
	struct Window *window = NULL;
	char title[256];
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
		window = findLauncherWindow(screen);
		if (window)
		{
			strncpy(title, window->Title, sizeof(title) - 1);
			title[sizeof(title) - 1] = '\0';
			left = window->LeftEdge;
			top = window->TopEdge;
			width = window->Width;
			height = window->Height;
		}
		UnlockIBase(lock);
		if (window)
			break;
		Delay(10);
	}
	if (!window)
	{
		puts("FAIL: no public Workbench launcher window found");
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
