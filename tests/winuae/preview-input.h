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

static BOOL previewStateHasLine(const char *marker)
{
	FILE *file = fopen("LauncherTest:preview-state.txt", "r");
	if (!file)
		return FALSE;
	char line[128];
	BOOL found = FALSE;
	while (fgets(line, sizeof(line), file))
		if (!strcmp(line, marker))
		{
			found = TRUE;
			break;
		}
	fclose(file);
	return found;
}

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

static BOOL expectPreviewGeometry(const char *kind, struct IBox *box,
	ULONG width, ULONG height, WORD areaHeight)
{
	char source[16] = "";
	int drawn, left, top, boxWidth = 0, boxHeight = 0;
	ULONG pictureWidth = 0, pictureHeight = 0;
	for (int attempt = 0; attempt < 50; attempt++)
	{
		FILE *file = fopen("LauncherTest:preview-state.txt", "r");
		if (file)
		{
			int fields = fscanf(file, "%15s %d\nbox %d %d %d %d, picture %lu x %lu",
				source, &drawn, &left, &top, &boxWidth, &boxHeight, &pictureWidth, &pictureHeight);
			fclose(file);
			if (fields == 8 && drawn && !strcmp(source, kind) &&
			    pictureWidth == width && pictureHeight == height &&
			    boxWidth >= width && boxHeight >= height && boxHeight >= areaHeight)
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

static BOOL expectDetailLines(const char *const expected[5])
{
	FILE *file = fopen("LauncherTest:detail-area.txt", "r");
	if (!file)
		return FALSE;
	char line[256];
	BOOL matches = fgets(line, sizeof(line), file) != NULL;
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
	return matches;
}

static BOOL checkDetailsTextRedraw(struct IOStdReq *io, struct Screen *screen,
	WORD listX, WORD shortRow)
{
	const char *const sparse[5] = { "C Default", "", "", "", "" };
	const char *const dense[5] = {
		"B An Unusually Long Game Title That Must Be Cleared Before Selecting Another Game",
		"Genre: Puzzle", "Publisher: Long Title Studio", "Chipset: OCS", ""
	};
	ULONG clean, afterLongTitle;
	if (remove("LauncherTest:preview-state.txt") != 0 ||
	    !click(io, screen, listX, shortRow) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - C Default") || !expectPreview("missing"))
		return FALSE;
	Delay(4);
	if (!expectDetailLines(sparse) || !detailTextPixels(screen, &clean) ||
	    remove("LauncherTest:preview-state.txt") != 0 ||
	    !press(io, IECLASS_RAWKEY, 0x4c, FALSE) || !press(io, IECLASS_RAWKEY, 0x4c, TRUE) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - B An Unusually Long Game Title That Must Be Cleared Before Selecting Another Game") ||
	    !expectPreview("icon"))
	{
		puts("FAIL: could not select the long-title game after capturing clean details");
		return FALSE;
	}
	Delay(4);
	if (!expectDetailLines(dense) || remove("LauncherTest:preview-state.txt") != 0 ||
	    !press(io, IECLASS_RAWKEY, 0x4d, FALSE) || !press(io, IECLASS_RAWKEY, 0x4d, TRUE) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - C Default") || !expectPreview("missing"))
	{
		puts("FAIL: could not capture the same game's details text before and after the long title");
		return FALSE;
	}
	Delay(4);
	if (!expectDetailLines(sparse) || !detailTextPixels(screen, &afterLongTitle))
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

static BOOL checkPreviewPlaceholder(struct Screen *screen, const struct IBox *box)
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
		printf("FAIL: missing-preview label was not centered in the %d x %d preview slot\n",
			box->Width, box->Height);
		return FALSE;
	}
	puts("PASS: missing-preview text was drawn in the center of the image slot");
	return TRUE;
}

static BOOL checkPreviewReplacement(struct IOStdReq *io, struct Screen *screen,
	WORD listX, WORD firstRow, WORD rowHeight)
{
	struct IBox box;
	if (!click(io, screen, listX, firstRow) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - A Screenshot") ||
	    !expectPreviewGeometry("image", &box, 80, 48, 64))
		return FALSE;
	if (box.Width < 80)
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
	/* The background is sampled below the wide image. */
	LONG background = ReadPixel(raster, box.Left + 2, box.Top + box.Height - 3);
	LONG large = ReadPixel(raster, x - 25, y);
	if (background < 0 || large < 0 || large == background)
	{
		puts("FAIL: the large screenshot did not cover the sample point");
		return FALSE;
	}
	if (!click(io, screen, listX, firstRow + 3 * rowHeight) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - D Small Screenshot") ||
	    !expectPreviewGeometry("image", NULL, 16, 24, 64))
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
	if (!checkCenteredPreview(screen, &box, 16, 24))
		return FALSE;
	puts("PASS: the wide screenshot was reduced to fit and the smaller screenshot stayed at native size");
	puts("PASS: the smaller screenshot replaced the larger one and cleared the exposed area");
	BOOL slot = previewStateHasLine("preview-slot\n");
	const char *label = slot ? "No preview" : "No preview available";
	if (!click(io, screen, listX, firstRow + 2 * rowHeight) ||
	    !recordPreviewPixels(screen, "unavailable", "missing", NULL) ||
	    !expectPreviewLabel(label) ||
	    (slot && !checkPreviewPlaceholder(screen, &box)) ||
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

static BOOL checkReselectedPreviewAssets(struct IOStdReq *io, struct Screen *screen,
	WORD listX, WORD firstRow, WORD rowHeight)
{
	const char *image = "LauncherTest:Preview Image/preview.iff";
	const char *removed = "LauncherTest:preview-image.off";
	const char *original = "LauncherTest:preview-original.iff";
	const char *replacement = "LauncherTest:preview-replacement.iff";
	WORD iconRow = firstRow + rowHeight;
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
	if (!Rename(image, removed) ||
	    !click(io, screen, listX, iconRow) || !expectPreview("icon") ||
	    !click(io, screen, listX, firstRow) || !expectPreview("missing") ||
	    !Rename(removed, image) ||
	    !click(io, screen, listX, iconRow) || !expectPreview("icon") ||
	    !click(io, screen, listX, firstRow) || !expectPreview("image"))
		return FALSE;
	puts("PASS: a removed screenshot used the missing-preview state and returned when restored");
	const char *icon = "LauncherTest:Preview Icon/icon.info";
	const char *hidden = "LauncherTest:preview-icon.off";
	if (!click(io, screen, listX, iconRow) || !expectPreview("icon") || !Rename(icon, hidden))
		return FALSE;
	Delay(50);
	if (!click(io, screen, listX, iconRow) ||
	    !recordPreviewPixels(screen, "reselected-icon-missing", "missing", NULL) ||
	    !Rename(hidden, icon))
		return FALSE;
	Delay(50);
	return click(io, screen, listX, iconRow) &&
		recordPreviewPixels(screen, "reselected-icon-restored", "icon", NULL);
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
	const char *missing = previewStateHasLine("preview-slot\n") ? "No preview" : "No preview available";
	const char *sources[] = { "image", "icon", "missing" };
	WORD x = nativeGameX(&state);
	WORD y = nativeFirstRowY(&state);
	WORD rowHeight = nativeRowHeight(&state);
	if (!checkDetailsTextRedraw(io, screen, x, y + 2 * rowHeight))
		return FALSE;
	/* The artwork checks also click the short-title row. Let the click interval expire. */
	Delay(50);
	if (!checkPreviewReplacement(io, screen, x, y, rowHeight))
		return FALSE;
	Delay(50);
	for (int i = 0; i < sizeof(sources) / sizeof(sources[0]); i++)
	{
		if (!click(io, screen, x, y + i * rowHeight) || !expectPreview(sources[i]) ||
		    !recordPreviewPixels(screen, sources[i], sources[i], NULL) ||
		    !expectPreviewLabel(i == 2 ? missing : ""))
			return FALSE;
	}
	puts("PASS: preview drew the scaled file and icon and used the missing-preview state");
	if (!checkReselectedPreviewAssets(io, screen, x, y, rowHeight))
		return FALSE;
	if (!pressMenuKey(io, 0x10))
		return FALSE;
	Delay(20);
	return !snapshot(screen, &state);
}
