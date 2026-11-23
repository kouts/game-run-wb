static BOOL expectPreview(const char *kind)
{
	char line[64] = "";
	for (int attempt = 0; attempt < 50; attempt++)
	{
		FILE *file = fopen("IGAMETEST:preview-state.txt", "r");
		if (file)
		{
			BOOL read = fgets(line, sizeof(line), file) != NULL;
			fclose(file);
			if (read)
			{
				char expected[32];
				snprintf(expected, sizeof(expected), "%s %d\n", kind, strcmp(kind, "missing") != 0);
				if (!strcmp(line, expected))
					return TRUE;
			}
		}
		Delay(4);
	}
	printf("FAIL: expected rendered %s preview, got %s\n", kind, line);
	return FALSE;
}

static BOOL expectPreviewGeometry(const char *kind, struct IBox *box,
	ULONG width, ULONG height, WORD areaHeight)
{
	char source[16] = "";
	int drawn, left, top, boxWidth = 0, boxHeight = 0;
	ULONG pictureWidth = 0, pictureHeight = 0;
	for (int attempt = 0; attempt < 50; attempt++)
	{
		FILE *file = fopen("IGAMETEST:preview-state.txt", "r");
		if (file)
		{
			int fields = fscanf(file, "%15s %d\nbox %d %d %d %d, picture %lu x %lu",
				source, &drawn, &left, &top, &boxWidth, &boxHeight, &pictureWidth, &pictureHeight);
			fclose(file);
			if (fields == 8 && drawn && !strcmp(source, kind) &&
			    pictureWidth == width && pictureHeight == height &&
			    boxWidth >= width && boxHeight >= height && (!areaHeight || boxHeight == areaHeight))
			{
				if (box)
					*box = (struct IBox){ left, top, boxWidth, boxHeight };
				return TRUE;
			}
		}
		Delay(4);
	}
	printf("FAIL: expected %s preview with image %lu x %lu and area height %d\n",
		kind, width, height, areaHeight);
	printf("Observed %s, image %lu x %lu, area %d x %d\n",
		source, pictureWidth, pictureHeight, boxWidth, boxHeight);
	return FALSE;
}

static BOOL recordPreviewPixels(struct Screen *screen, const char *label, const char *kind, ULONG *hash)
{
	if (!expectPreview(kind))
		return FALSE;
	FILE *file = fopen("IGAMETEST:preview-state.txt", "r");
	if (!file)
		return FALSE;
	char source[16];
	int drawn, left, top, width, height;
	int fields = fscanf(file, "%15s %d\nbox %d %d %d %d", source, &drawn, &left, &top, &width, &height);
	fclose(file);
	if (fields != 6 || strcmp(source, kind) || left < 0 || top < 0 || width <= 0 || height <= 0 ||
	    left + width > screen->Width || top + height > screen->Height)
		return FALSE;

	struct ColorMap *colors = screen->ViewPort.ColorMap;
	static ULONG rgb[256 * 3];
	if (!colors || !colors->Count || colors->Count > 256)
		return FALSE;
	WaitBlit();
	GetRGB32(colors, 0, colors->Count, rgb);
	ULONG result = 2166136261UL;
	for (int y = top; y < top + height; y++)
		for (int x = left; x < left + width; x++)
		{
			LONG pen = ReadPixel(&screen->RastPort, x, y);
			if (pen < 0 || pen >= colors->Count)
				return FALSE;
			for (int component = 0; component < 3; component++)
				result = (result ^ rgb[pen * 3 + component]) * 16777619UL;
		}
	printf("PREVIEW_PIXELS %s %s %d %d %d %08lx\n", label, source, drawn, width, height, result);
	if (hash)
		*hash = result;
	return TRUE;
}

static BOOL filterPreviewRows(struct IOStdReq *io, struct Screen *screen, BOOL clear)
{
	if (remove("IGAMETEST:preview-state.txt") != 0)
		return FALSE;
	struct WindowState state;
	/* The preview fixture uses Enter to apply search. Refocus before each submission. */
	const UWORD query[] = { 0x36, 0x18, 0x36, 0x44 }; /* non matches no fixture title */
	const UWORD erase[] = { 0x41, 0x41, 0x41, 0x44 };
	return snapshot(screen, &state) && enterSearch(io, screen, state.left + state.width / 3,
		state.top + state.borderTop + 8, clear ? erase : query, sizeof(query) / sizeof(query[0]));
}

static BOOL checkDefaultRedraws(struct IOStdReq *io, struct Screen *screen, const struct WindowState *state)
{
	ULONG expected, filtered, cleared;
	if (!recordPreviewPixels(screen, "default-start", "default", &expected))
		return FALSE;
	for (int i = 0; i < 2; i++)
	{
		if (!filterPreviewRows(io, screen, FALSE) ||
		    !recordPreviewPixels(screen, "default-filtered", "default", &filtered) ||
		    !filterPreviewRows(io, screen, TRUE) ||
		    !recordPreviewPixels(screen, "default-cleared", "default", &cleared))
			return FALSE;
		if (filtered != expected || cleared != expected)
		{
			puts("FAIL: refreshing the empty selection changed the default preview pixels");
			return FALSE;
		}
	}
	return click(io, screen, state->left + state->width / 2, state->top + state->borderTop / 2);
}

static BOOL measureSolidPreview(struct RastPort *raster, const struct IBox *box, struct IBox *image)
{
	int cx = box->Left + box->Width / 2;
	int cy = box->Top + box->Height / 2;
	LONG center = ReadPixel(raster, cx, cy);
	if (center < 0)
		return FALSE;
	/* Measure the contiguous solid image through its centre in both directions. */
	int xmin = cx, xmax = cx, ymin = cy, ymax = cy;
	while (xmin > box->Left && ReadPixel(raster, xmin - 1, cy) == center)
		xmin--;
	while (xmax < box->Left + box->Width - 1 && ReadPixel(raster, xmax + 1, cy) == center)
		xmax++;
	while (ymin > box->Top && ReadPixel(raster, cx, ymin - 1) == center)
		ymin--;
	while (ymax < box->Top + box->Height - 1 && ReadPixel(raster, cx, ymax + 1) == center)
		ymax++;
	*image = (struct IBox){ xmin, ymin, xmax - xmin + 1, ymax - ymin + 1 };
	return TRUE;
}

static BOOL checkCenteredPreview(struct Screen *screen, const struct IBox *box, WORD width, WORD height)
{
	struct IBox image;
	WaitBlit();
	if (!measureSolidPreview(&screen->RastPort, box, &image))
		return FALSE;
	int left = image.Left - box->Left;
	int top = image.Top - box->Top;
	int right = box->Width - image.Width - left;
	int bottom = box->Height - image.Height - top;
	if (image.Width != width || image.Height != height ||
	    left - right < -1 || left - right > 1 || top - bottom < -1 || top - bottom > 1)
	{
		printf("FAIL: %d x %d preview in %d x %d box has left/right margins %d/%d and top/bottom %d/%d\n",
			image.Width, image.Height, box->Width, box->Height, left, right, top, bottom);
		return FALSE;
	}
	printf("PASS: %d x %d preview centered in its %d x %d box\n",
		image.Width, image.Height, box->Width, box->Height);
	return TRUE;
}

static BOOL checkPreviewReplacement(struct IOStdReq *io, struct Screen *screen,
	WORD listX, WORD firstRow, WORD rowHeight)
{
	struct IBox box;
	if (!click(io, screen, listX, firstRow) || !expectPreviewGeometry("image", &box, 80, 48, 64))
		return FALSE;
	if (box.Width < 86)
	{
		puts("FAIL: preview pane too narrow for a background sample");
		return FALSE;
	}
	if (!checkCenteredPreview(screen, &box, 80, 48))
		return FALSE;
	/* The observer reports screen coordinates for ReadPixel. */
	WORD x = box.Left + box.Width / 2;
	WORD y = box.Top + box.Height / 2;
	struct RastPort *raster = &screen->RastPort;
	/* This point is inside the large image and outside the small image. */
	WaitBlit();
	LONG background = ReadPixel(raster, box.Left + 2, y);
	LONG large = ReadPixel(raster, x - 25, y);
	if (background < 0 || large < 0 || large == background)
	{
		puts("FAIL: the large screenshot did not cover the sample point");
		return FALSE;
	}
	if (!click(io, screen, listX, firstRow + 3 * rowHeight) ||
	    !expectPreviewGeometry("image", NULL, 42, 64, 64))
		return FALSE;
	WaitBlit();
	if (ReadPixel(raster, x - 25, y) != background)
	{
		puts("FAIL: the previous screenshot remained visible beside the smaller screenshot");
		return FALSE;
	}
	LONG small = ReadPixel(raster, x, y);
	if (small < 0 || small == background)
	{
		printf("FAIL: the smaller screenshot was not visible (pen %ld, background %ld)\n",
			small, background);
		return FALSE;
	}
	if (!checkCenteredPreview(screen, &box, 42, 64))
		return FALSE;
	puts("PASS: the custom preview scaled wide and tall screenshots to fit");
	puts("PASS: the smaller screenshot replaced the larger one and cleared the exposed area");
	if (!Rename("IGAMETEST:igame.iff", "IGAMETEST:default-off.iff"))
	{
		puts("FAIL: could not remove the staged fallback screenshot");
		return FALSE;
	}
	if (!click(io, screen, listX, firstRow + 2 * rowHeight) ||
	    !recordPreviewPixels(screen, "no-fallback", "missing", NULL))
		return FALSE;
	WaitBlit();
	if (ReadPixel(raster, x, y) != background)
	{
		puts("FAIL: the previous screenshot remained visible with no preview available");
		return FALSE;
	}
	puts("PASS: the preview went blank when no screenshot, icon, or fallback was available");
	if (!filterPreviewRows(io, screen, FALSE) ||
	    !recordPreviewPixels(screen, "no-fallback-unselected", "missing", NULL) ||
	    !Rename("IGAMETEST:default-off.iff", "IGAMETEST:igame.iff") ||
	    !filterPreviewRows(io, screen, TRUE) ||
	    !recordPreviewPixels(screen, "restored-default", "default", NULL))
		return FALSE;
	struct WindowState state;
	return snapshot(screen, &state) &&
		click(io, screen, state.left + state.width / 2, state.top + state.borderTop / 2);
}

static BOOL checkReselectedPreviewAssets(struct IOStdReq *io, struct Screen *screen,
	WORD listX, WORD firstRow, WORD rowHeight)
{
	const char *image = "IGAMETEST:Preview Image/igame.iff";
	const char *original = "IGAMETEST:preview-original.iff";
	const char *replacement = "IGAMETEST:preview-replacement.iff";
	if (!click(io, screen, listX, firstRow) ||
	    !expectPreviewGeometry("image", NULL, 80, 48, 64) ||
	    !Rename(image, original) || !Rename(replacement, image))
		return FALSE;
	Delay(50);
	if (!click(io, screen, listX, firstRow) ||
	    !expectPreviewGeometry("image", NULL, 80, 64, 64) ||
	    !recordPreviewPixels(screen, "reselected-image", "image", NULL) ||
	    !Rename(image, replacement) || !Rename(original, image))
		return FALSE;
	const char *icon = "IGAMETEST:Preview Icon/icon.info";
	const char *hidden = "IGAMETEST:preview-icon.off";
	WORD iconRow = firstRow + rowHeight;
	if (!click(io, screen, listX, iconRow) || !expectPreview("icon") || !Rename(icon, hidden))
		return FALSE;
	Delay(50);
	if (!click(io, screen, listX, iconRow) ||
	    !recordPreviewPixels(screen, "reselected-icon-missing", "default", NULL) ||
	    !Rename(hidden, icon))
		return FALSE;
	Delay(50);
	return click(io, screen, listX, iconRow) &&
		recordPreviewPixels(screen, "reselected-icon-restored", "icon", NULL);
}

static BOOL checkMuiSmallPreview(struct IOStdReq *io, struct Screen *screen)
{
	if (!press(io, IECLASS_RAWKEY, 0x4d, FALSE) || !press(io, IECLASS_RAWKEY, 0x4d, TRUE) ||
	    !expectPreview("small"))
		return FALSE;
	Delay(10);
	FILE *file = fopen("IGAMETEST:preview-state.txt", "r");
	int left, top, width, height;
	if (!file)
		return FALSE;
	int fields = fscanf(file, "small 1\nbox %d %d %d %d", &left, &top, &width, &height);
	fclose(file);
	if (fields != 4 || width != 80 || height != 64)
	{
		puts("FAIL: MUI screenshot did not have an 80 x 64 preview area");
		return FALSE;
	}
	struct IBox box = { left, top, width, height };
	struct IBox image;
	WaitBlit();
	if (!measureSolidPreview(&screen->RastPort, &box, &image))
		return FALSE;
	BOOL fitted = image.Width == 42 && (image.Height == 63 || image.Height == 64);
	printf("%s: MUI scaled the small screenshot to %d x %d in its 80 x 64 area\n",
		fitted ? "PASS" : "FAIL", image.Width, image.Height);
	return fitted;
}

struct PaneWidths
{
	int window, minimum, gamesX, gamesWidth, genresX, genresWidth;
};

static BOOL readPaneWidths(const struct WindowState *state, struct PaneWidths *panes)
{
	FILE *file = fopen("IGAMETEST:pane-state.txt", "r");
	if (!file)
		return FALSE;
	int fields = fscanf(file, "%d %d %d %d %d %d", &panes->window, &panes->minimum,
		&panes->gamesX, &panes->gamesWidth, &panes->genresX, &panes->genresWidth);
	fclose(file);
	if (fields == 6 && panes->window == state->width)
		return TRUE;
	puts("FAIL: missing pane geometry at the current window size");
	return FALSE;
}

static BOOL checkSeparatedPanes(const struct PaneWidths *panes)
{
	printf("Window %d (minimum %d), games x=%d width=%d, genres x=%d width=%d\n",
		panes->window, panes->minimum, panes->gamesX, panes->gamesWidth, panes->genresX,
		panes->genresWidth);
	if (panes->gamesX + panes->gamesWidth > panes->genresX ||
	    panes->genresX + panes->genresWidth > panes->window || panes->genresWidth < 180)
	{
		puts("FAIL: the narrow window did not preserve enough room for both panes");
		return FALSE;
	}
	return TRUE;
}

static BOOL dragPreviewHorizontally(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y, WORD end)
{
	return movePointer(io, screen, x, y) &&
		press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, FALSE) &&
		positionPointer(io, screen, end, y, IEQUALIFIER_LEFTBUTTON) &&
		press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE);
}

static BOOL checkNarrowPanes(struct IOStdReq *io, struct Screen *screen, const struct WindowState *initial)
{
	struct PaneWidths starting, panes;
	if (!readPaneWidths(initial, &starting))
		return FALSE;
	WORD divider = initial->left + (starting.gamesX + starting.gamesWidth + starting.genresX) / 2;
	WORD middle = initial->top + initial->height / 2;
	if (!dragPreviewHorizontally(io, screen, divider, middle, initial->left + initial->width - 12))
		return FALSE;
	Delay(15);
	if (!click(io, screen, initial->left + 40, initial->top + initial->borderTop + NATIVE_FIRST_ROW) ||
	    !expectTitle(screen, "iGame - A Screenshot") || !expectPreview("image"))
		return FALSE;
	if (!readPaneWidths(initial, &panes) || !checkSeparatedPanes(&panes))
		return FALSE;
	if (panes.genresWidth >= starting.genresWidth)
	{
		puts("FAIL: dragging the divider did not shrink the genres pane");
		return FALSE;
	}
	puts("PASS: dragging the divider kept room for both panes");

	WORD x = initial->left + initial->width - 5;
	WORD y = initial->top + initial->height - initial->borderBottom / 2;
	if (!dragPreviewHorizontally(io, screen, x, y, initial->left + 120))
		return FALSE;
	Delay(15);
	struct WindowState narrow;
	if (!snapshot(screen, &narrow) || narrow.width >= initial->width)
	{
		puts("FAIL: window did not shrink while checking the pane widths");
		return FALSE;
	}
	if (!click(io, screen, narrow.left + 40,
		   narrow.top + narrow.borderTop + NATIVE_FIRST_ROW + 3 * (narrow.fontHeight + 3)) ||
	    !expectTitle(screen, "iGame - D Small Screenshot"))
		return FALSE;
	struct IBox box;
	if (!expectPreviewGeometry("image", &box, 42, 64, 64) ||
	    !checkCenteredPreview(screen, &box, 42, 64))
		return FALSE;
	if (!readPaneWidths(&narrow, &panes) || !checkSeparatedPanes(&panes))
		return FALSE;
	if (panes.window != panes.minimum)
	{
		puts("FAIL: the resize did not reach the window minimum");
		return FALSE;
	}
	int centerOffset = 2 * (box.Left - narrow.left - panes.genresX) + box.Width - panes.genresWidth;
	if (centerOffset < -1 || centerOffset > 1)
	{
		puts("FAIL: the preview box was not centered over the genres pane");
		return FALSE;
	}
	puts("PASS: both panes remained separate at minimum window width");
	return TRUE;
}

static BOOL exercisePreview(struct IOStdReq *io, struct Screen *screen, BOOL mui)
{
	if (!expectTitle(screen, "iGame") || !expectPreview("default"))
		return FALSE;
	Delay(25);
	struct WindowState state;
	if (!snapshot(screen, &state))
		return FALSE;
	struct IBox box;
	if (!mui && (!expectPreviewGeometry("default", &box, 80, 64, 64) ||
		    !checkCenteredPreview(screen, &box, 80, 64) || !checkDefaultRedraws(io, screen, &state)))
		return FALSE;
	if (mui && !click(io, screen, state.left + state.width / 2, state.top + state.borderTop / 2))
		return FALSE;
	Delay(5);
	const char *sources[] = { "image", "icon", "default" };
	WORD x = state.left + state.width / 3;
	WORD y = state.top + state.borderTop + NATIVE_FIRST_ROW;
	for (int i = 0; i < sizeof(sources) / sizeof(sources[0]); i++)
	{
		BOOL selected = mui ?
			press(io, IECLASS_RAWKEY, 0x4d, FALSE) && press(io, IECLASS_RAWKEY, 0x4d, TRUE) :
			click(io, screen, x, y + i * (state.fontHeight + 3));
		if (!selected || !expectPreview(sources[i]))
			return FALSE;
		if (!mui && !recordPreviewPixels(screen, sources[i], sources[i], NULL))
			return FALSE;
	}
	puts(mui ? "PASS: MUI attached the screenshot, icon and installed fallback images" :
		"PASS: preview drew the scaled file, icon, and installed fallback");
	if (!(mui ? checkMuiSmallPreview(io, screen) :
	    checkReselectedPreviewAssets(io, screen, x, y, state.fontHeight + 3) &&
	    checkPreviewReplacement(io, screen, x, y, state.fontHeight + 3) &&
	    checkNarrowPanes(io, screen, &state)))
		return FALSE;
	if (!pressMenuKey(io, 0x10))
		return FALSE;
	Delay(20);
	return !snapshot(screen, &state);
}
