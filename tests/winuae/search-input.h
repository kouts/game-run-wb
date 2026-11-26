/* Guest input for Enter-triggered and live search. */

static BOOL searchFocusedKey(struct IOStdReq *io, UWORD code)
{
	if (!press(io, IECLASS_RAWKEY, code, FALSE) || !press(io, IECLASS_RAWKEY, code, TRUE))
		return FALSE;
	/* Allow the native tick to settle before observing rows. */
	Delay(30);
	return TRUE;
}

static BOOL searchClickedKey(struct IOStdReq *io, struct Screen *screen,
	WORD x, WORD y, UWORD code)
{
	return click(io, screen, x, y) && searchFocusedKey(io, code);
}

static BOOL recordSearchRows(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *main, const char *stage)
{
	struct WindowState previous;
	if (!snapshot(screen, &previous))
		return FALSE;
	char titles[4][128];
	int count = 0;
	WORD x = nativeGameX(main);
	WORD y = nativeFirstRowY(main);
	for (; count < 4; count++, y += nativeRowHeight(main))
	{
		if (!click(io, screen, x, y))
			return FALSE;
		Delay(15);
		struct WindowState current;
		if (!snapshot(screen, &current))
			return FALSE;
		/* The first click after keyboard focus moves can leave the previous row selected. */
		if (!count && !strcmp(previous.title, current.title) && strcmp(current.title, "GameLaunch"))
		{
			Delay(50); /* Keep the retry outside the double-click interval. */
			if (!click(io, screen, x, y))
				return FALSE;
			Delay(15);
			if (!snapshot(screen, &current))
				return FALSE;
		}
		if (!strcmp(previous.title, current.title) && (count > 0 || !strcmp(current.title, "GameLaunch")))
			break;
		if (strncmp(current.title, "GameLaunch - ", 13))
			return FALSE;
		strncpy(titles[count], current.title + 13, sizeof(titles[count]) - 1);
		titles[count][sizeof(titles[count]) - 1] = '\0';
		previous = current;
	}
	if (count == 4)
	{
		puts("FAIL: search fixture exceeded the row observer limit");
		return FALSE;
	}
	FILE *trace = fopen("GameLaunchTest:rows.tsv", "a");
	if (!trace)
		return FALSE;
	fprintf(trace, "%s\t0\t0\t%d", stage, count);
	for (int i = 0; i < count; i++)
		fprintf(trace, "\t%s", titles[i]);
	fputc('\n', trace);
	return fclose(trace) == 0;
}

static BOOL exerciseSearch(struct IOStdReq *io, struct Screen *screen, BOOL live)
{
	struct WindowState main;
	for (int attempt = 0; !snapshot(screen, &main); attempt++)
	{
		if (attempt == 150)
		{
			puts("FAIL: GameLaunch did not open for the search check");
			return FALSE;
		}
		Delay(5);
	}
	Delay(50);
	if (!snapshot(screen, &main))
		return FALSE;
	WORD queryX = nativeSearchX(&main);
	WORD queryY = nativeSearchY(&main);
	if (!nativeLayoutCalibrated(&main))
	{
		printf("FAIL: search calibration mismatch: %dx%d, font height %d\n",
		       main.width, main.height, main.fontHeight);
		return FALSE;
	}

	if (!recordSearchRows(io, screen, &main, "initial") ||
	    !searchClickedKey(io, screen, queryX, queryY, 0x22) || /* d */
	    !recordSearchRows(io, screen, &main, "one") ||
	    !searchClickedKey(io, screen, queryX, queryY, 0x16) || /* u */
	    !recordSearchRows(io, screen, &main, "two") ||
	    !searchClickedKey(io, screen, queryX, queryY, 0x36) || /* n */
	    !recordSearchRows(io, screen, &main, "three"))
		return FALSE;

	if (live)
	{
		if (!searchClickedKey(io, screen, queryX, queryY, 0x41) || /* Backspace to du */
		    !recordSearchRows(io, screen, &main, "short-again") ||
		    !searchClickedKey(io, screen, queryX, queryY, 0x41) ||
		    !searchClickedKey(io, screen, queryX, queryY, 0x41) ||
		    !recordSearchRows(io, screen, &main, "cleared"))
			return FALSE;
	}
	else
	{
		/* Tab leaves the query pending. Changing group should apply the typed text. */
		if (!searchClickedKey(io, screen, queryX, queryY, 0x42) ||
		    !recordSearchRows(io, screen, &main, "tab") ||
		    !chooseGroup(io, screen, &main, GROUP_ALL, GROUP_FAVOURITES))
			return FALSE;
		Delay(30);
		if (!recordSearchRows(io, screen, &main, "group"))
			return FALSE;
		static const char *const refinedTitles[] = { "Dune II", NULL };
		if (!chooseGroup(io, screen, &main, GROUP_FAVOURITES, GROUP_ALL) ||
		    /* Submit "dunx", which matches no rows. */
		    !searchClickedKey(io, screen, queryX, queryY, 0x32) || /* x */
		    !searchFocusedKey(io, 0x44) || /* Return */
		    /* Keep the search focused while changing the query to "dune ". */
		    !searchFocusedKey(io, 0x41) || /* Backspace */
		    !searchFocusedKey(io, 0x12) || /* e */
		    !searchFocusedKey(io, 0x40) || /* Space */
		    !searchFocusedKey(io, 0x44)) /* Return */
			return FALSE;
		if (!expectHistoryRows(io, screen, &main, nativeRowHeight(&main), refinedTitles))
		{
			puts("FAIL: editing and submitting again after Return did not show only Dune II");
			return FALSE;
		}
		puts("PASS: editing and submitting again after Return showed only Dune II");
	}
	puts("PASS: search interaction stages recorded");
	return click(io, screen, main.left + 8, main.top + main.borderTop / 2);
}
