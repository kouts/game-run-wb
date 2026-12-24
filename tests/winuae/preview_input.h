static BOOL expectPreview(const char *kind)
{
	char line[64] = "";
	for (int attempt = 0; attempt < 50; attempt++)
	{
		FILE *file = fopen("LauncherTest:preview-state.txt", "r");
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

#ifdef SMOKE_PREVIEW_SPANISH
static const char missingPreview[] = "Sin vista previa";
#define DETAIL_GENRE "G\351nero: "
#define DETAIL_PUBLISHER "Editor: "
#define DETAIL_DEVELOPER "Desarrollador: "
#define DETAIL_CHIPSET "Conjunto de chips: "
#else
static const char missingPreview[] = "No preview";
#define DETAIL_GENRE "Genre: "
#define DETAIL_PUBLISHER "Publisher: "
#define DETAIL_DEVELOPER "Developer: "
#define DETAIL_CHIPSET "Chipset: "
#endif

/* All four fields filled, Developer missing above a filled Chipset, and all four missing. */
static const char *const fullDetails[5] = { "A Screenshot",
	DETAIL_GENRE "Action", DETAIL_PUBLISHER "Pixel Forge", DETAIL_DEVELOPER "Pixel Works", DETAIL_CHIPSET "AGA" };
static const char *const partialDetails[5] = {
	"B An Unusually Long Game Title That Must Be Cleared Before Selecting Another Game",
	DETAIL_GENRE "Puzzle", DETAIL_PUBLISHER "Long Title Studio", DETAIL_DEVELOPER "-", DETAIL_CHIPSET "OCS" };
static const char *const sparseDetails[5] = { "C Default",
	DETAIL_GENRE "-", DETAIL_PUBLISHER "-", DETAIL_DEVELOPER "-", DETAIL_CHIPSET "-" };

static BOOL expectPreviewLabel(const char *expected)
{
	for (int attempt = 0; attempt < 50; attempt++)
	{
		FILE *file = fopen("LauncherTest:preview-label.txt", "r");
		if (file)
		{
			char label[80] = "";
			fgets(label, sizeof(label), file);
			fclose(file);
			if (!strcmp(label, expected))
				return TRUE;
		}
		Delay(2);
	}
	printf("FAIL: missing-preview label did not become '%s'\n", expected);
	return FALSE;
}

static BOOL rasterRGBHash(struct Screen *screen, int left, int top, int width, int height, ULONG *hash)
{
	if (left < 0 || top < 0 || width <= 0 || height <= 0 ||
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
	*hash = result;
	return TRUE;
}

static BOOL recordPreviewPixels(struct Screen *screen, const char *label, const char *kind, ULONG *hash)
{
	if (!expectPreview(kind))
		return FALSE;
	FILE *file = fopen("LauncherTest:preview-state.txt", "r");
	if (!file)
		return FALSE;
	char source[16];
	int drawn, left, top, width, height;
	int fields = fscanf(file, "%15s %d\nbox %d %d %d %d", source, &drawn, &left, &top, &width, &height);
	fclose(file);
	ULONG result;
	if (fields != 6 || strcmp(source, kind) || !rasterRGBHash(screen, left, top, width, height, &result))
		return FALSE;
	printf("PREVIEW_PIXELS %s %s %d %d %d %08lx\n", label, source, drawn, width, height, result);
	if (hash)
		*hash = result;
	return TRUE;
}

static BOOL detailTextPixels(struct Screen *screen, ULONG *hash)
{
	int left = -1, top = -1, width = 0, height = 0;
	for (int attempt = 0; attempt < 50; attempt++)
	{
		FILE *file = fopen("LauncherTest:detail-area.txt", "r");
		if (file)
		{
			char line[96];
			while (fgets(line, sizeof(line), file))
				if (sscanf(line, "detail %d %d %d %d", &left, &top, &width, &height) == 4)
					break;
			fclose(file);
		}
		if (left >= 0)
			break;
		Delay(2);
	}
	if (left < 0 || top < 0 || width <= 0 || height <= 0 ||
	    left + width > screen->Width || top + height > screen->Height)
		return FALSE;
	return rasterRGBHash(screen, left, top, width, height, hash);
}

/* Text now starts at the left of the strip. Keep the final column out of the scan for the dotted
 * divider, and check a clear band before it (also required with the native separator). */
static BOOL expectDetailRows(struct Screen *screen, int left, int top, int width, int height)
{
	if (left < 0 || top < 0 || width <= 12 || height <= 0 ||
	    left + width > screen->Width || top + height > screen->Height)
		return FALSE;
	struct RastPort *raster = &screen->RastPort;
	WaitBlit();
	LONG background = ReadPixel(raster, left + width - 1, top);
	int rows = 0, titleRight = left - 1;
	BOOL inRow = FALSE;
	for (int y = top; y < top + height; y++)
	{
		int inkRight = left - 1;
		for (int x = left + width - 2; x >= left; x--)
		{
			if (ReadPixel(raster, x, y) == background)
				continue;
			if (x >= left + width - 8)
			{
				printf("FAIL: Details ink at %d,%d entered the divider padding\n", x, y);
				return FALSE;
			}
			inkRight = x;
			break;
		}
		BOOL ink = inkRight >= left;
		if (ink && !inRow)
			rows++;
		if (rows == 1 && inkRight > titleRight)
			titleRight = inkRight;
		inRow = ink;
	}
	/* Ink on the last line would mean that the bottom row was cut off. */
	if (rows == 5 && !inRow)
	{
		printf("DETAILS title ink right %d, text area right %d, clearance %d\n",
			titleRight, left + width - 1, left + width - 1 - titleRight);
		return TRUE;
	}
	printf("FAIL: Details drew %d of 5 rows in its %d x %d text area%s\n", rows, width, height,
		inRow ? " and cut off the last" : "");
	return FALSE;
}

/* The two areas must fit the current Details pane, with the text beside the list's Title column. */
static BOOL expectDetailLayout(struct Screen *screen, int left, int top, int width, int height)
{
	struct WindowState window;
	struct NativeGeometry layout;
	if (!snapshot(screen, &window) || !readNativeGeometry(&window, &layout) ||
	    !layout.paneObserved || !layout.detailsShown)
		return FALSE;
	FILE *file = fopen("LauncherTest:preview-state.txt", "r");
	if (!file)
		return FALSE;
	char source[16];
	int drawn, artLeft, artTop, artWidth, artHeight;
	int fields = fscanf(file, "%15s %d\nbox %d %d %d %d", source, &drawn,
		&artLeft, &artTop, &artWidth, &artHeight);
	fclose(file);
	if (fields != 6)
		return FALSE;
	int paneLeft = window.left + layout.paneLeft, paneTop = window.top + layout.paneTop;
	int paneRight = paneLeft + layout.paneWidth, paneBottom = paneTop + layout.paneHeight;
	printf("DETAILS window %d x %d, minimum %d x %d, pane %d,%d %d x %d, text %d,%d %d x %d, artwork %d,%d %d x %d\n",
		window.width, window.height, window.minWidth, window.minHeight, paneLeft, paneTop,
		layout.paneWidth, layout.paneHeight, left, top, width, height, artLeft, artTop, artWidth, artHeight);
	if (left < paneLeft || left > paneLeft + window.fontHeight || left + width > artLeft ||
	    top < paneTop || top + height > paneBottom || artTop < paneTop ||
	    artWidth <= 0 || artHeight <= 0 || artLeft + artWidth > paneRight || artTop + artHeight > paneBottom)
	{
		puts("FAIL: Details text and artwork did not fit in their left and right areas");
		return FALSE;
	}
	return TRUE;
}

static BOOL expectDetailLines(struct Screen *screen, const char *const expected[5])
{
	FILE *file = fopen("LauncherTest:detail-area.txt", "r");
	if (!file)
		return FALSE;
	char line[256];
	int left, top, width, height;
	BOOL matches = fgets(line, sizeof(line), file) != NULL &&
		sscanf(line, "detail %d %d %d %d", &left, &top, &width, &height) == 4;
	for (int i = 0; matches && i < 5; i++)
	{
		matches = fgets(line, sizeof(line), file) != NULL;
		if (matches)
		{
			line[strcspn(line, "\n")] = '\0';
			matches = strcmp(line, expected[i]) == 0;
			if (!matches)
				printf("FAIL: Details line %d is '%s', expected '%s'\n", i + 1, line, expected[i]);
		}
	}
	fclose(file);
	return matches && expectDetailLayout(screen, left, top, width, height) &&
		expectDetailRows(screen, left, top, width, height);
}

static BOOL selectPreviewRow(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y)
{
	/* Leave the double-click interval between list clicks, even on a fast guest. */
	Delay(50);
	return click(io, screen, x, y);
}

/* Two-pixel marks in the list below its last row and in the gap above Details. ListBrowser draws over
 * the list mark whenever its selection changes, in 1.0.0 too. Only a window relayout draws over the
 * gap mark, and a Details or row update draws over neither. */
struct RepaintMarkers
{
	WORD x[2], y[2];
	LONG original[2][2], pen[2];
};

static const char *const markerNames[2] = { "list", "gap" };

static BOOL markerShown(struct Screen *screen, const struct RepaintMarkers *markers, int i)
{
	return ReadPixel(&screen->RastPort, markers->x[i], markers->y[i]) == markers->pen[i] &&
		ReadPixel(&screen->RastPort, markers->x[i] + 1, markers->y[i]) == markers->pen[i];
}

static BOOL placeRepaintMarkers(struct Screen *screen, struct RepaintMarkers *markers)
{
	struct WindowState state;
	struct NativeGeometry layout;
	if (!snapshot(screen, &state) || !readNativeGeometry(&state, &layout) || !layout.paneObserved)
		return FALSE;
	const WORD listBottom = layout.listTop + layout.listHeight;
	/* The four fixture rows end below the column titles, well above the list's bottom edge. */
	if (layout.listHeight - 6 <= 2 * state.fontHeight + 5 + 4 * nativeRowHeight(&state) ||
	    layout.paneTop - listBottom < 2)
	{
		printf("FAIL: no room for repaint markers, list %d+%d, Details top %d\n",
			layout.listTop, layout.listHeight, layout.paneTop);
		return FALSE;
	}
	markers->x[0] = state.left + layout.listLeft + layout.listWidth / 4;
	markers->y[0] = state.top + listBottom - 6;
	markers->x[1] = state.left + layout.paneLeft + layout.paneWidth / 4;
	markers->y[1] = state.top + listBottom + (layout.paneTop - listBottom) / 2 - 1;
	struct RastPort raster;
	InitRastPort(&raster);
	raster.BitMap = screen->RastPort.BitMap;
	WaitBlit();
	for (int i = 0; i < 2; i++)
	{
		for (int pixel = 0; pixel < 2; pixel++)
			if ((markers->original[i][pixel] =
			     ReadPixel(&screen->RastPort, markers->x[i] + pixel, markers->y[i])) < 0)
				return FALSE;
		/* A pen neither pixel had, so a repaint cannot leave it by chance. */
		LONG pen = 2;
		while (pen == markers->original[i][0] || pen == markers->original[i][1])
			pen++;
		markers->pen[i] = pen;
		SetAPen(&raster, pen);
		RectFill(&raster, markers->x[i], markers->y[i], markers->x[i] + 1, markers->y[i]);
	}
	WaitBlit();
	for (int i = 0; i < 2; i++)
		if (!markerShown(screen, markers, i))
		{
			printf("FAIL: the %s repaint marker could not be drawn\n", markerNames[i]);
			return FALSE;
		}
	return TRUE;
}

/* Report which markers the app drew over, then put back any it left. Bit 0 is the list, bit 1 the gap. */
static UBYTE takeRepaintMarkers(struct Screen *screen, const struct RepaintMarkers *markers,
	const char *action)
{
	struct RastPort raster;
	InitRastPort(&raster);
	raster.BitMap = screen->RastPort.BitMap;
	WaitBlit();
	UBYTE redrawn = 0;
	for (int i = 0; i < 2; i++)
	{
		BOOL kept = markerShown(screen, markers, i);
		if (!kept)
			redrawn |= 1 << i;
		/* A partly drawn-over mark leaves no marker pixel behind either. */
		for (int pixel = 0; pixel < 2; pixel++)
			if (ReadPixel(&screen->RastPort, markers->x[i] + pixel, markers->y[i]) == markers->pen[i])
			{
				SetAPen(&raster, markers->original[i][pixel]);
				WritePixel(&raster, markers->x[i] + pixel, markers->y[i]);
			}
		printf("REPAINT %s %s %s\n", action, markerNames[i], kept ? "kept" : "redrawn");
	}
	WaitBlit();
	return redrawn;
}

static BOOL expectRepaint(struct Screen *screen, const struct RepaintMarkers *markers, const char *action,
	UBYTE allowed)
{
	UBYTE redrawn = takeRepaintMarkers(screen, markers, action);
	if (redrawn & ~allowed)
	{
		printf("FAIL: %s repainted the %s\n", action, redrawn & ~allowed & 1 ? "whole list" : "window layout");
		return FALSE;
	}
	printf("PASS: %s left the %s unpainted\n", action, allowed ? "window layout" : "list and window layout");
	return TRUE;
}

/* Mark after the double-click wait, so only the click itself can draw over the marks. */
static BOOL selectMarkedRow(struct IOStdReq *io, struct Screen *screen, struct RepaintMarkers *markers,
	WORD x, WORD y)
{
	Delay(50);
	return placeRepaintMarkers(screen, markers) && click(io, screen, x, y);
}

static BOOL expectStableDetailsGeometry(const struct WindowState *window, const struct NativeGeometry *before)
{
	struct NativeGeometry after;
	if (!readNativeGeometry(window, &after) || !after.paneObserved || after.detailsShown != 1)
		return FALSE;
	if (before->listTop + before->listHeight != after.listTop + after.listHeight ||
	    before->paneLeft != after.paneLeft || before->paneTop != after.paneTop ||
	    before->paneWidth != after.paneWidth || before->paneHeight != after.paneHeight)
	{
		printf("FAIL: selection changed list bottom %d to %d and Details bounds %d,%d %dx%d to %d,%d %dx%d\n",
			before->listTop + before->listHeight, after.listTop + after.listHeight,
			before->paneLeft, before->paneTop, before->paneWidth, before->paneHeight,
			after.paneLeft, after.paneTop, after.paneWidth, after.paneHeight);
		return FALSE;
	}
	printf("PASS: selection kept list bottom %d and Details bounds %d,%d %dx%d\n",
		after.listTop + after.listHeight, after.paneLeft, after.paneTop, after.paneWidth, after.paneHeight);
	return TRUE;
}

/* The first fit replaces the 16-pixel placeholder slot that the hidden game page starts with. */
static BOOL expectFittedSlot(void)
{
	int left, top, width = 0, height;
	FILE *file = fopen("LauncherTest:preview-state.txt", "r");
	if (file)
	{
		if (fscanf(file, "missing 0\nbox %d %d %d %d", &left, &top, &width, &height) != 4)
			width = 0;
		fclose(file);
	}
	if (width <= 16)
	{
		printf("FAIL: the first artwork slot is %d pixels wide, not fitted\n", width);
		return FALSE;
	}
	printf("PASS: the first artwork slot was fitted to %d pixels\n", width);
	return TRUE;
}

static BOOL checkDetailsTextRedraw(struct IOStdReq *io, struct Screen *screen,
	WORD listX, WORD shortRow, const struct WindowState *window, const struct NativeGeometry *initial)
{
	ULONG clean, afterLongTitle;
	struct RepaintMarkers markers;
	/* The first game of the session replaces the prompt with the game page. */
	if (remove("LauncherTest:preview-state.txt") != 0 ||
	    !selectMarkedRow(io, screen, &markers, listX, shortRow) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - C Default") || !expectPreview("missing"))
		return FALSE;
	Delay(4);
	/* ListBrowser draws the whole list itself when it takes a click, in 1.0.0 too. The window keeps
	 * its layout. */
	if (!expectRepaint(screen, &markers, "first selection", 1) || !expectFittedSlot() ||
	    !expectStableDetailsGeometry(window, initial) ||
	    !expectDetailLines(screen, sparseDetails) || !detailTextPixels(screen, &clean))
		return FALSE;
	/* A later click on another game draws as the first one now does. */
	if (remove("LauncherTest:preview-state.txt") != 0 ||
	    !selectMarkedRow(io, screen, &markers, listX, shortRow + nativeRowHeight(window)) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - D Small Screenshot") || !expectPreview("image"))
		return FALSE;
	Delay(4);
	if (!expectRepaint(screen, &markers, "later click", 1) ||
	    remove("LauncherTest:preview-state.txt") != 0 || !selectPreviewRow(io, screen, listX, shortRow) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - C Default") || !expectPreview("missing"))
		return FALSE;
	/* A key move sets the list's selection, which ListBrowser draws in full, as in 1.0.0. */
	if (remove("LauncherTest:preview-state.txt") != 0 || !placeRepaintMarkers(screen, &markers) ||
	    !press(io, IECLASS_RAWKEY, 0x4c, FALSE) || !press(io, IECLASS_RAWKEY, 0x4c, TRUE) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - B An Unusually Long Game Title That Must Be Cleared Before Selecting Another Game") ||
	    !expectPreview("icon"))
	{
		puts("FAIL: could not select the long-title game after capturing clean details");
		return FALSE;
	}
	Delay(4);
	if (!expectRepaint(screen, &markers, "key selection", 1) ||
	    !expectDetailLines(screen, partialDetails) || !captureLayout("LauncherTest:preview-icon.ppm") ||
	    remove("LauncherTest:preview-state.txt") != 0 ||
	    !press(io, IECLASS_RAWKEY, 0x4d, FALSE) || !press(io, IECLASS_RAWKEY, 0x4d, TRUE) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - C Default") || !expectPreview("missing"))
	{
		puts("FAIL: could not capture the same game's details text before and after the long title");
		return FALSE;
	}
	Delay(4);
	if (!expectDetailLines(screen, sparseDetails) || !detailTextPixels(screen, &afterLongTitle))
		return FALSE;
	if (clean != afterLongTitle)
	{
		printf("FAIL: details text pixels changed after selecting a long title (%08lx != %08lx)\n",
			clean, afterLongTitle);
		return FALSE;
	}
	printf("PASS: same-game details text pixels are stable after a long title (%08lx)\n", clean);
	return TRUE;
}

static BOOL filterPreviewRows(struct IOStdReq *io, struct Screen *screen, BOOL clear)
{
	if (remove("LauncherTest:preview-state.txt") != 0)
		return FALSE;
	struct WindowState state;
	/* The preview fixture uses Enter to apply search. Refocus before each submission. */
	const UWORD query[] = { 0x36, 0x18, 0x36, 0x44 }; /* non matches no fixture title */
	const UWORD erase[] = { 0x41, 0x41, 0x41, 0x44 };
	return snapshot(screen, &state) && enterSearch(io, screen, nativeSearchX(&state),
		nativeSearchY(&state), clear ? erase : query, sizeof(query) / sizeof(query[0]));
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

/* Compare the drawable box with the live client and layout reserves, then measure the actual pixels. */
static BOOL expectPreviewImage(struct Screen *screen, struct IBox *box, int width, int height)
{
	struct WindowState state;
	if (!expectPreview("image") || !snapshot(screen, &state))
		return FALSE;
	FILE *file = fopen("LauncherTest:preview-state.txt", "r");
	if (!file)
		return FALSE;
	int left, top, w, h, artWidth, artHeight, roomWidth, roomHeight;
	int fields = fscanf(file, "image 1\nbox %d %d %d %d, picture %d x %d\nroom %d %d",
		&left, &top, &w, &h, &artWidth, &artHeight, &roomWidth, &roomHeight);
	fclose(file);
	if (fields != 8)
		return FALSE;
	int maxWidth = (state.width - state.borderLeft - state.borderRight) * 2 / 5;
	int maxHeight = (state.height - state.borderTop - state.borderBottom) * 2 / 5;
	if (maxHeight > roomHeight)
		maxHeight = roomHeight;
	int artworkHeight = 5 * state.fontHeight + 4 * 6 + 2 * 4;
	if (artworkHeight > maxHeight)
		artworkHeight = maxHeight;
	int slotHeight = artworkHeight + 2 * 8;
	if (slotHeight > maxHeight)
		slotHeight = maxHeight;
	printf("PREVIEW window %d x %d, artwork cap %d x %d, room %d x %d, box %d,%d %d x %d, source %d x %d\n",
		state.width, state.height, maxWidth, artworkHeight, roomWidth, roomHeight, left, top, w, h, width, height);
	if (w != (roomWidth < maxWidth ? roomWidth : maxWidth) ||
	    h != slotHeight)
	{
		puts("FAIL: preview slot did not match the automatic bounds");
		return FALSE;
	}
	*box = (struct IBox){ left, top, w, h };
	if (width > w || height > artworkHeight)
	{
		if (width * artworkHeight > height * w)
		{
			height = height * w / width;
			width = w;
		}
		else
		{
			width = width * artworkHeight / height;
			height = artworkHeight;
		}
	}
	if (artWidth != width || artHeight != height)
	{
		printf("FAIL: prepared picture %d x %d, expected %d x %d\n", artWidth, artHeight, width, height);
		return FALSE;
	}
	return checkCenteredPreview(screen, box, width, height);
}

static BOOL checkCenteredText(struct Screen *screen, const struct IBox *box, const char *name)
{
	struct RastPort *raster = &screen->RastPort;
	WaitBlit();
	LONG background = ReadPixel(raster, box->Left, box->Top);
	int left = box->Width, right = -1, top = box->Height, bottom = -1;
	for (int y = 0; y < box->Height; y++)
		for (int x = 0; x < box->Width; x++)
			if (ReadPixel(raster, box->Left + x, box->Top + y) != background)
			{
				if (x < left) left = x;
				if (x > right) right = x;
				if (y < top) top = y;
				if (y > bottom) bottom = y;
			}
	/* Glyph ink can have small side bearings and unused ascender or descender space. */
	if (right < left || bottom - top >= screen->Font->ta_YSize ||
	    abs(left + right - (box->Width - 1)) > 4 || abs(top + bottom - (box->Height - 1)) > 4)
	{
		printf("FAIL: the %s was not alone in the center of its %d x %d area\n",
			name, box->Width, box->Height);
		return FALSE;
	}
	printf("PASS: the %s was drawn alone in the center of its area\n", name);
	return TRUE;
}

/* With games listed and none selected, the prompt replaces the title, all four rows and the artwork. */
static BOOL checkDetailsPrompt(struct Screen *screen)
{
	struct WindowState state;
	struct NativeGeometry layout;
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !snapshot(screen, &state) ||
	    !readNativeGeometry(&state, &layout) || !layout.paneObserved || !layout.detailsShown)
		return FALSE;
	struct IBox pane = { state.left + layout.paneLeft, state.top + layout.paneTop,
		layout.paneWidth, layout.paneHeight };
	return checkCenteredText(screen, &pane, "no-selection prompt") &&
		captureLayout("LauncherTest:preview-prompt.ppm");
}

/* Clear All with a game selected returns to the prompt with nothing selected. Text typed in Search
 * without Return leaves the same rows, so only applied Search text rebuilds the list. */
static BOOL clearAllToPrompt(struct IOStdReq *io, struct Screen *screen, const char *action, UBYTE allowed)
{
	struct WindowState state;
	struct RepaintMarkers markers;
	if (!snapshot(screen, &state) || remove("LauncherTest:preview-state.txt") != 0 ||
	    !placeRepaintMarkers(screen, &markers) ||
	    !click(io, screen, nativeClearX(&state), nativeClearY(&state)) ||
	    !expectTitle(screen, APP_DISPLAY_NAME) || !expectPreview("missing"))
		return FALSE;
	Delay(10);
	return expectRepaint(screen, &markers, action, allowed) && checkDetailsPrompt(screen);
}

static BOOL checkClearAllRedraw(struct IOStdReq *io, struct Screen *screen, WORD listX, WORD firstRow)
{
	struct WindowState state;
	const UWORD pending[] = { 0x32 }; /* x, not applied */
	const UWORD applied[] = { 0x21, 0x33, 0x13, 0x44 }; /* scr and Return */
	if (!snapshot(screen, &state) ||
	    !typeSearchKeys(io, screen, nativeSearchX(&state), nativeSearchY(&state), pending, 1))
		return FALSE;
	/* Clear All is enabled on the next tick. */
	Delay(10);
	WORD rowHeight = nativeRowHeight(&state);
	/* scr lists only the two screenshot games, so D follows A. */
	/* The rows stay, but clearing the highlight draws the list in ListBrowser, as a click does. */
	if (!clearAllToPrompt(io, screen, "Clear All of unapplied Search text", 1) ||
	    !enterSearch(io, screen, nativeSearchX(&state), nativeSearchY(&state), applied, 4) ||
	    remove("LauncherTest:preview-state.txt") != 0 ||
	    !selectPreviewRow(io, screen, listX, firstRow + rowHeight) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - D Small Screenshot") || !expectPreview("image") ||
	    remove("LauncherTest:preview-state.txt") != 0 ||
	    !selectPreviewRow(io, screen, listX, firstRow) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - A Screenshot") || !expectPreview("image"))
		return FALSE;
	/* The rows change, so the list is drawn again, but the window keeps its layout. All four games
	 * return in title order. The next check starts from D with its artwork settled. */
	return clearAllToPrompt(io, screen, "Clear All of applied Search text", 1) &&
		remove("LauncherTest:preview-state.txt") == 0 &&
		selectPreviewRow(io, screen, listX, firstRow + 2 * rowHeight) &&
		expectTitle(screen, APP_DISPLAY_NAME " - C Default") && expectPreview("missing") &&
		remove("LauncherTest:preview-state.txt") == 0 &&
		selectPreviewRow(io, screen, listX, firstRow + 3 * rowHeight) &&
		expectTitle(screen, APP_DISPLAY_NAME " - D Small Screenshot") && expectPreview("image") &&
		remove("LauncherTest:preview-state.txt") == 0;
}

static BOOL checkPreviewReplacement(struct IOStdReq *io, struct Screen *screen,
	WORD listX, WORD firstRow, WORD rowHeight)
{
	struct IBox box;
	if (!selectPreviewRow(io, screen, listX, firstRow) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - A Screenshot") ||
	    !expectPreviewImage(screen, &box, 320, 192) || !expectDetailLines(screen, fullDetails) ||
	    !captureLayout("LauncherTest:preview-opening.ppm"))
		return FALSE;
	if (box.Width < 80 || box.Width >= 320)
	{
		puts("FAIL: expected a reduced picture with room for a background sample");
		return FALSE;
	}
	/* The observer reports screen coordinates for ReadPixel. */
	WORD x = box.Left + box.Width / 2;
	WORD y = box.Top + box.Height / 2;
	struct RastPort *raster = &screen->RastPort;
	/* This point is inside the large image and outside the small image. */
	WaitBlit();
	LONG large = ReadPixel(raster, x - 25, y);
	struct IBox smallBox;
	if (remove("LauncherTest:preview-state.txt") != 0 ||
	    !selectPreviewRow(io, screen, listX, firstRow + 3 * rowHeight) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - D Small Screenshot") ||
	    !expectPreviewImage(screen, &smallBox, 16, 24) ||
	    smallBox.Left != box.Left || smallBox.Top != box.Top ||
	    smallBox.Width != box.Width || smallBox.Height != box.Height ||
	    !captureLayout("LauncherTest:preview-small.ppm"))
		return FALSE;
	WaitBlit();
	/* Only the small image is guaranteed to leave a background sample in every window. */
	LONG background = ReadPixel(raster, box.Left + 2, box.Top + box.Height - 3);
	if (background < 0 || large < 0 || large == background)
	{
		puts("FAIL: the large screenshot did not cover the sample point");
		return FALSE;
	}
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
	puts("PASS: the wide screenshot was reduced to fit and the smaller screenshot stayed at native size");
	puts("PASS: the smaller screenshot replaced the larger one and cleared the exposed area");
	if (!selectPreviewRow(io, screen, listX, firstRow + 2 * rowHeight) ||
	    !recordPreviewPixels(screen, "unavailable", "missing", NULL) ||
	    !expectPreviewLabel(missingPreview) ||
	    !checkCenteredText(screen, &box, "missing-preview label") ||
	    !captureLayout("LauncherTest:preview-unavailable.ppm") ||
	    !filterPreviewRows(io, screen, FALSE) ||
	    !recordPreviewPixels(screen, "unselected", "missing", NULL) ||
	    !expectPreviewLabel("") || !filterPreviewRows(io, screen, TRUE))
		return FALSE;
	puts("PASS: a selected game without a preview shows the label and clearing the selection removes it");
	struct WindowState state;
	return snapshot(screen, &state) &&
		click(io, screen, state.left + state.width / 2, state.top + state.borderTop / 2);
}

static BOOL resizePreviewWindow(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *before, WORD width, WORD height)
{
	WORD x = before->left + before->width - 5;
	WORD y = before->top + before->height - before->borderBottom / 2;
	return remove("LauncherTest:preview-state.txt") == 0 &&
		movePointer(io, screen, x, y) && press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, FALSE) &&
		positionPointer(io, screen, x + width - before->width, y + height - before->height,
			IEQUALIFIER_LEFTBUTTON) && press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE);
}

/* Shrink the padded strip by height alone, then exercise the actual minimum in both axes. */
static BOOL checkPreviewResize(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState main;
	struct IBox box;
	if (!snapshot(screen, &main))
		return FALSE;
	printf("PREVIEW resize %d x %d to minimum %d x %d\n",
		main.width, main.height, main.minWidth, main.minHeight);
	struct WindowState resized = main;
	if (main.height > main.minHeight)
	{
		ULONG before, after;
		if (!rasterRGBHash(screen, main.left, main.top + main.height - main.borderBottom,
				main.width, main.borderBottom, &before) ||
		    !resizePreviewWindow(io, screen, &main, main.width, main.minHeight))
			return FALSE;
		Delay(20);
		if (!expectPreview("image") || !snapshot(screen, &resized) ||
		    resized.width != main.width || resized.height != main.minHeight ||
		    !expectPreviewImage(screen, &box, 160, 88) ||
		    !rasterRGBHash(screen, resized.left, resized.top + resized.height - resized.borderBottom,
				resized.width, resized.borderBottom, &after) ||
		    !captureLayout("LauncherTest:preview-height-only.ppm") || before != after)
		{
			puts("FAIL: height-only resize did not retain the centered artwork and intact bottom frame");
			return FALSE;
		}
		puts("PASS: height-only resize retained the centered artwork and intact bottom frame");
	}
	if (resized.width > main.minWidth &&
	    !resizePreviewWindow(io, screen, &resized, main.minWidth, main.minHeight))
		return FALSE;
	Delay(20);
	struct WindowState compact;
	if (!expectPreview("image") || !snapshot(screen, &compact) ||
	    compact.width != main.minWidth || compact.height != main.minHeight ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - A Screenshot") ||
	    !expectPreviewImage(screen, &box, 160, 88) ||
	    !captureLayout("LauncherTest:preview-compact.ppm"))
	{
		puts("FAIL: selected preview did not settle at the window minimum");
		return FALSE;
	}
	Delay(50);
	struct NativeGeometry layout;
	if (!readNativeGeometry(&compact, &layout) || !layout.paneObserved ||
	    layout.listHeight < 3 * nativeRowHeight(&compact) ||
	    layout.listTop + layout.listHeight > layout.paneTop ||
	    layout.paneTop + layout.paneHeight > compact.height - compact.borderBottom ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - A Screenshot") || !expectDetailLines(screen, fullDetails) ||
	    !captureLayout("LauncherTest:preview-compact-settled.ppm"))
		return FALSE;
	printf("PASS: minimum %d x %d retained the selected row, list height %d and Details height %d\n",
		compact.width, compact.height, layout.listHeight, layout.paneHeight);
	if (!filterPreviewRows(io, screen, FALSE) || !expectPreview("missing") ||
	    !filterPreviewRows(io, screen, TRUE))
		return FALSE;
	Delay(10);
	return checkDetailsPrompt(screen) && expectStableDetailsGeometry(&compact, &layout) &&
		selectPreviewRow(io, screen, nativeGameX(&compact), nativeFirstRowY(&compact)) &&
		expectPreviewImage(screen, &box, 160, 88) && expectStableDetailsGeometry(&compact, &layout);
}

static BOOL checkReselectedPreviewAssets(struct IOStdReq *io, struct Screen *screen,
	WORD listX, WORD firstRow, WORD rowHeight)
{
	const char *image = "LauncherTest:Preview Image/preview.iff";
	const char *removed = "LauncherTest:preview-image.off";
	const char *original = "LauncherTest:preview-original.iff";
	const char *replacement = "LauncherTest:preview-replacement.iff";
	WORD iconRow = firstRow + rowHeight;
	struct IBox box;
	if (!selectPreviewRow(io, screen, listX, firstRow) ||
	    !expectPreviewImage(screen, &box, 320, 192) ||
	    !Rename(image, original) || !Rename(replacement, image))
		return FALSE;
	if (remove("LauncherTest:preview-state.txt") != 0 || !selectPreviewRow(io, screen, listX, firstRow) ||
	    !expectPreviewImage(screen, &box, 160, 88) ||
	    !captureLayout("LauncherTest:preview-replacement.ppm") ||
	    !recordPreviewPixels(screen, "reselected-image", "image", NULL))
		return FALSE;
	if (!Rename(image, removed) ||
	    !selectPreviewRow(io, screen, listX, iconRow) || !expectPreview("icon") ||
	    !selectPreviewRow(io, screen, listX, firstRow) || !expectPreview("missing") ||
	    !Rename(removed, image) ||
	    !selectPreviewRow(io, screen, listX, iconRow) || !expectPreview("icon") ||
	    !selectPreviewRow(io, screen, listX, firstRow) || !expectPreview("image"))
		return FALSE;
	puts("PASS: a removed screenshot used the missing-preview state and returned when restored");
	const char *icon = "LauncherTest:Preview Icon/icon.info";
	const char *hidden = "LauncherTest:preview-icon.off";
	if (!selectPreviewRow(io, screen, listX, iconRow) || !expectPreview("icon") || !Rename(icon, hidden))
		return FALSE;
	if (!selectPreviewRow(io, screen, listX, iconRow) ||
	    !recordPreviewPixels(screen, "reselected-icon-missing", "missing", NULL) ||
	    !Rename(hidden, icon))
		return FALSE;
	return selectPreviewRow(io, screen, listX, iconRow) &&
		recordPreviewPixels(screen, "reselected-icon-restored", "icon", NULL) &&
		selectPreviewRow(io, screen, listX, firstRow) && expectTitle(screen, APP_DISPLAY_NAME " - A Screenshot") &&
		expectPreviewImage(screen, &box, 160, 88) && checkPreviewResize(io, screen) &&
		Rename(image, replacement) && Rename(original, image);
}

static BOOL exercisePreview(struct IOStdReq *io, struct Screen *screen)
{
	if (!expectTitle(screen, APP_DISPLAY_NAME) || !expectPreview("missing"))
		return FALSE;
	Delay(25);
	struct WindowState state;
	if (!snapshot(screen, &state))
		return FALSE;
	if (!click(io, screen, state.left + state.width / 2, state.top + state.borderTop / 2))
		return FALSE;
	Delay(5);
	const char *sources[] = { "image", "icon", "missing" };
	WORD x = nativeGameX(&state);
	WORD y = nativeFirstRowY(&state);
	WORD rowHeight = nativeRowHeight(&state);
	struct NativeGeometry initial;
	if (!readNativeGeometry(&state, &initial) || !initial.paneObserved || initial.detailsShown != 1 ||
	    !checkDetailsTextRedraw(io, screen, x, y + 2 * rowHeight, &state, &initial) ||
	    !expectStableDetailsGeometry(&state, &initial) || !checkClearAllRedraw(io, screen, x, y) ||
	    !expectStableDetailsGeometry(&state, &initial))
		return FALSE;
	if (!checkPreviewReplacement(io, screen, x, y, rowHeight))
		return FALSE;
	Delay(50);
	if (!checkDetailsPrompt(screen) || !expectStableDetailsGeometry(&state, &initial))
		return FALSE;
	for (int i = 0; i < sizeof(sources) / sizeof(sources[0]); i++)
	{
		if (!selectPreviewRow(io, screen, x, y + i * rowHeight) || !expectPreview(sources[i]) ||
		    !recordPreviewPixels(screen, sources[i], sources[i], NULL) ||
		    !expectPreviewLabel(i == 2 ? missingPreview : ""))
			return FALSE;
	}
	puts("PASS: preview drew the scaled file and icon and used the missing-preview state");
	return checkReselectedPreviewAssets(io, screen, x, y, rowHeight) && exitWorkflow(io, screen);
}
