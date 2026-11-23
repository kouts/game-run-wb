/* Compare equivalent rendered lists reached by different input sequences. */
struct UiListRaster { ULONG body, edge; };

static BOOL readUiListRaster(struct IOStdReq *io, struct Screen *screen, const struct WindowState *window,
	struct MsgPort *reply, BOOL scrolled, struct UiListRaster *raster)
{
	if (!movePointer(io, screen, window->left + window->width / 2, window->top + window->borderTop / 2))
		return FALSE;
	Delay(10);
	if (!requestUiPerf(reply, UI_PERF_LIST_BOX, 0))
		return FALSE;
	const int x = uiPerfRequest.listX, y = uiPerfRequest.listY;
	const int w = uiPerfRequest.listW, h = uiPerfRequest.listH;
	const int edgeWidth = 24;
	struct ColorMap *colors = screen->ViewPort.ColorMap;
	static ULONG rgb[256 * 3];
	if ((uiPerfRequest.listTop != 0) != scrolled || x < 0 || y < 0 || w <= edgeWidth || h <= 0 ||
	    x + w > screen->Width || y + h > screen->Height || !colors || !colors->Count || colors->Count > 256)
	{
		printf("FAIL: raster bounds %d,%d %dx%d, top %lu, selected %ld\n",
		       x, y, w, h, uiPerfRequest.listTop, uiPerfRequest.selectedIndex);
		return FALSE;
	}
	WaitBlit();
	GetRGB32(colors, 0, colors->Count, rgb);
	raster->body = raster->edge = 2166136261UL;
	for (int row = y; row < y + h; row++)
		for (int col = x; col < x + w; col++)
		{
			LONG pen = ReadPixel(&screen->RastPort, col, row);
			if (pen < 0 || pen >= colors->Count)
				return FALSE;
			ULONG *hash = col < x + w - edgeWidth ? &raster->body : &raster->edge;
			for (int component = 0; component < 3; component++)
				*hash = (*hash ^ rgb[pen * 3 + component]) * 16777619UL;
		}
	return TRUE;
}

static BOOL uiRasterSearch(struct IOStdReq *io, struct Screen *screen, struct MsgPort *reply,
	unsigned int erase, const char *input, const char *query, ULONG rows)
{
	if (!requestUiPerf(reply, UI_PERF_STATE, 0) ||
	    !click(io, screen, uiPerfRequest.searchX, uiPerfRequest.searchY))
		return FALSE;
	Delay(4);
	for (unsigned int i = 0; i < erase; i++)
		if (!sendUiKey(io, 0x41))
			return FALSE;
	return typeGameEditText(io, input) && checkUiRows(reply, query, GROUP_ALL, rows);
}

static BOOL checkUiListRaster(struct IOStdReq *io, struct Screen *screen, const struct WindowState *window,
	struct MsgPort *reply, ULONG total)
{
	struct UiListRaster favourites, full, scrolled, reset, zero, one, repeatedZero, repeatedOne;
	if (!chooseGroup(io, screen, window, GROUP_ALL, GROUP_FAVOURITES) ||
	    !checkUiRows(reply, "", GROUP_FAVOURITES, total / 4) ||
	    !readUiListRaster(io, screen, window, reply, FALSE, &favourites) ||
	    !chooseGroup(io, screen, window, GROUP_FAVOURITES, GROUP_ALL) ||
	    !checkUiRows(reply, "", GROUP_ALL, total) ||
	    !readUiListRaster(io, screen, window, reply, FALSE, &full))
		return FALSE;
	const WORD firstX = uiPerfRequest.listX + uiPerfRequest.listW / 4;
	const WORD firstY = uiPerfRequest.listY + 2 + (window->fontHeight + 3) * 3 / 2;
	if (!click(io, screen, firstX, firstY) ||
	    !waitUiState(reply, "", GROUP_ALL, total, 1, UI_DEFAULT_PICTURE) ||
	    !sendUiKey(io, 0x4e) ||
	    !waitUiState(reply, "", GROUP_ALL, total, total / 2 + 1, UI_DEFAULT_PICTURE) ||
	    !readUiListRaster(io, screen, window, reply, TRUE, &scrolled) ||
	    !chooseGroup(io, screen, window, GROUP_ALL, GROUP_FAVOURITES) ||
	    !checkUiRows(reply, "", GROUP_FAVOURITES, total / 4) ||
	    !readUiListRaster(io, screen, window, reply, FALSE, &reset))
		return FALSE;
	if (full.edge == scrolled.edge || favourites.body != reset.body || favourites.edge != reset.edge)
	{
		printf("FAIL: right-edge and filter raster full=%08lx scrolled=%08lx "
		       "Favourites=%08lx/%08lx reset=%08lx/%08lx\n",
		       full.edge, scrolled.edge, favourites.body, favourites.edge, reset.body, reset.edge);
		return FALSE;
	}
	if (!chooseGroup(io, screen, window, GROUP_FAVOURITES, GROUP_ALL) ||
	    !checkUiRows(reply, "", GROUP_ALL, total) ||
	    !uiRasterSearch(io, screen, reply, 0, "0001", "0001", 1) ||
	    !readUiListRaster(io, screen, window, reply, FALSE, &one) ||
	    !uiRasterSearch(io, screen, reply, 0, "x", "0001x", 0) ||
	    !readUiListRaster(io, screen, window, reply, FALSE, &zero) ||
	    !uiRasterSearch(io, screen, reply, 1, "", "0001", 1) ||
	    !readUiListRaster(io, screen, window, reply, FALSE, &repeatedOne) ||
	    !uiRasterSearch(io, screen, reply, 4, "", "", total) ||
	    !uiRasterSearch(io, screen, reply, 0, "non", "non", 0) ||
	    !readUiListRaster(io, screen, window, reply, FALSE, &repeatedZero))
		return FALSE;
	if (zero.body == one.body || zero.body != repeatedZero.body || zero.edge != repeatedZero.edge ||
	    one.body != repeatedOne.body || one.edge != repeatedOne.edge)
	{
		printf("FAIL: zero raster %08lx/%08lx then %08lx/%08lx, one raster %08lx/%08lx then %08lx/%08lx\n",
		       zero.body, zero.edge, repeatedZero.body, repeatedZero.edge,
		       one.body, one.edge, repeatedOne.body, repeatedOne.edge);
		return FALSE;
	}
	puts("UI_RASTER_VERIFIED zero, one and scrolled-to-filter reset");
	return TRUE;
}
