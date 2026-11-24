/* Guest input for comparing Enter-triggered and live search against MUI. */

static BOOL searchFocusedKey(struct IOStdReq *io, UWORD code)
{
	if (!press(io, IECLASS_RAWKEY, code, FALSE) || !press(io, IECLASS_RAWKEY, code, TRUE))
		return FALSE;
	/* Allow the native tick and MUI notification to settle before observing rows. */
	Delay(30);
	return TRUE;
}

static BOOL searchParityKey(struct IOStdReq *io, struct Screen *screen,
	WORD x, WORD y, UWORD code)
{
	return click(io, screen, x, y) && searchFocusedKey(io, code);
}

static BOOL recordSearchParity(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *main, const char *stage, BOOL mui)
{
	if (mui)
	{
		if (!setParityStep(stage) || !click(io, screen, main->left + main->width / 2,
		    main->top + main->borderTop / 2))
			return FALSE;
		Delay(30);
		/* Later input must not overwrite the current stage in the observer. */
		return setParityStep("idle");
	}

	struct WindowState previous;
	if (!snapshot(screen, &previous))
		return FALSE;
	char titles[4][128];
	int count = 0;
	WORD x = main->left + main->width / 3;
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
		if (!count && !strcmp(previous.title, current.title) && strcmp(current.title, "iGame"))
		{
			Delay(50); /* Keep the retry outside the double-click interval. */
			if (!click(io, screen, x, y))
				return FALSE;
			Delay(15);
			if (!snapshot(screen, &current))
				return FALSE;
		}
		if (!strcmp(previous.title, current.title) && (count > 0 || !strcmp(current.title, "iGame")))
			break;
		if (strncmp(current.title, "iGame - ", 8))
			return FALSE;
		strncpy(titles[count], current.title + 8, sizeof(titles[count]) - 1);
		titles[count][sizeof(titles[count]) - 1] = '\0';
		previous = current;
	}
	if (count == 4)
	{
		puts("FAIL: search fixture exceeded the row observer limit");
		return FALSE;
	}
	FILE *trace = fopen("IGAMETEST:parity-rows.tsv", "a");
	if (!trace)
		return FALSE;
	fprintf(trace, "%s\t0\t0\t%d", stage, count);
	for (int i = 0; i < count; i++)
		fprintf(trace, "\t%s", titles[i]);
	fputc('\n', trace);
	return fclose(trace) == 0;
}

static BOOL exerciseSearchParity(struct IOStdReq *io, struct Screen *screen, BOOL mui, BOOL live)
{
	struct WindowState main;
	for (int attempt = 0; !snapshot(screen, &main); attempt++)
	{
		if (attempt == 150)
		{
			puts("FAIL: iGame did not open for the search comparison");
			return FALSE;
		}
		Delay(5);
	}
	Delay(50);
	if (!snapshot(screen, &main) || !recordParityWindow(&main))
		return FALSE;
	WORD queryX = main.left + main.width / 3;
	WORD queryY = main.top + main.borderTop + 8;
	WORD groupX = 0, groupY = 0;
	if (mui)
	{
		long x[3], y[3], width[3], height[3];
		FILE *rects = fopen("IGAMETEST:parity-rects.txt", "r");
		if (!rects)
			return FALSE;
		BOOL valid = TRUE;
		for (int i = 0; i < 3; i++)
			if (fscanf(rects, "%ld %ld %ld %ld", &x[i], &y[i], &width[i], &height[i]) != 4)
				valid = FALSE;
		fclose(rects);
		if (!valid)
			return FALSE;
		groupX = main.left + x[1] + 12;
		groupY = main.top + y[1] + height[1] / 2;
		queryX = main.left + x[2] + width[2] / 2;
		queryY = main.top + y[2] + height[2] / 2;
	}
	else if (!nativeLayoutCalibrated(&main))
	{
		printf("FAIL: search calibration mismatch: %dx%d, font height %d\n",
		       main.width, main.height, main.fontHeight);
		return FALSE;
	}

	if (!recordSearchParity(io, screen, &main, "initial", mui) ||
	    !searchParityKey(io, screen, queryX, queryY, 0x22) || /* d */
	    !recordSearchParity(io, screen, &main, "one", mui) ||
	    !searchParityKey(io, screen, queryX, queryY, 0x16) || /* u */
	    !recordSearchParity(io, screen, &main, "two", mui) ||
	    !searchParityKey(io, screen, queryX, queryY, 0x36) || /* n */
	    !recordSearchParity(io, screen, &main, "three", mui))
		return FALSE;

	if (live)
	{
		if (!searchParityKey(io, screen, queryX, queryY, 0x41) || /* Backspace to du */
		    !recordSearchParity(io, screen, &main, "short-again", mui) ||
		    !searchParityKey(io, screen, queryX, queryY, 0x41) ||
		    !searchParityKey(io, screen, queryX, queryY, 0x41) ||
		    !recordSearchParity(io, screen, &main, "cleared", mui))
			return FALSE;
	}
	else
	{
		/* Tab leaves the query pending. Changing group should apply the typed text. */
		if (!searchParityKey(io, screen, queryX, queryY, 0x42) ||
		    !recordSearchParity(io, screen, &main, "tab", mui) ||
		    !(mui ? click(io, screen, groupX, groupY) :
		      chooseGroup(io, screen, &main, GROUP_ALL, GROUP_FAVOURITES)))
			return FALSE;
		Delay(30);
		if (!recordSearchParity(io, screen, &main, "group", mui))
			return FALSE;
		if (!mui)
		{
			static const char *const refinedTitles[] = { "Dune II", NULL };
			if (!chooseGroup(io, screen, &main, GROUP_FAVOURITES, GROUP_ALL) ||
			    /* Submit "dunx", which matches no rows. */
			    !searchParityKey(io, screen, queryX, queryY, 0x32) || /* x */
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
	}
	puts("PASS: search interaction stages recorded");
	return click(io, screen, main.left + 8, main.top + main.borderTop / 2);
}
