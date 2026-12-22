/* Real input for filter smoke, with synchronized observations from the app. */

struct ChoiceState
{
	ULONG serial, group, genre, chipset;
};

static BOOL requestChoices(const char *stage, ULONG minimum)
{
	/* Polling an old response would hold it open and could block the app's next one. */
	remove("LauncherTest:choice-response.txt");
	FILE *request = fopen("LauncherTest:choice-request.txt", "w");
	if (!request)
		return FALSE;
	fprintf(request, "%s %lu\n", stage, minimum);
	return !fclose(request);
}

static BOOL awaitChoices(const char *stage, ULONG minimum, struct ChoiceState *state)
{
	for (int retry = 0; retry < 75; retry++)
	{
		FILE *response = fopen("LauncherTest:choice-response.txt", "r");
		if (response)
		{
			char observed[40];
			int fields = fscanf(response, "%39s %lu %lu %lu %lu", observed,
				&state->serial, &state->group, &state->genre, &state->chipset);
			fclose(response);
			if (fields == 5 && !strcmp(observed, stage))
				return TRUE;
		}
		Delay(4);
	}
	printf("FAIL: no attached gadget state for %s at refresh %lu\n", stage, minimum);
	return FALSE;
}

static BOOL captureChoices(const char *stage, ULONG minimum, struct ChoiceState *state)
{
	return requestChoices(stage, minimum) && awaitChoices(stage, minimum, state);
}

static BOOL readNativeGeometryWithRetry(const struct WindowState *window, struct NativeGeometry *geometry)
{
	if (readNativeGeometry(window, geometry))
		return TRUE;
	for (int retry = 0; retry < 5; retry++)
	{
		Delay(1);
		if (readNativeGeometry(window, geometry))
			return TRUE;
	}
	printf("FAIL: native window geometry remained unavailable after 5 retries\n");
	return FALSE;
}

static BOOL chooseGenre(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *window, ULONG previous, ULONG next)
{
	struct NativeGeometry geometry;
	return readNativeGeometryWithRetry(window, &geometry) &&
		choosePopup(io, screen, window->left + geometry.genreX,
			window->top + geometry.genreTop + geometry.genreHeight / 2,
			window->fontHeight + 3, previous, next);
}

static BOOL chooseChipset(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *window, ULONG previous, ULONG next)
{
	struct NativeGeometry geometry;
	return readNativeGeometryWithRetry(window, &geometry) &&
		choosePopup(io, screen, window->left + geometry.chipsetX, window->top + geometry.chipsetY,
			window->fontHeight + 3, previous, next);
}

static BOOL selectObservedGame(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *window, const char *path)
{
	FILE *trace = fopen("LauncherTest:choice-states.tsv", "r");
	if (!trace)
		return FALSE;
	int row = 0, selected = -1;
	char line[768];
	char selectionTitle[144];
	while (fgets(line, sizeof(line), trace))
	{
		if (!strncmp(line, "H\t", 2))
		{
			row = 0;
			selected = -1;
		}
		else if (!strncmp(line, "R\t", 2))
		{
			char *end = strchr(line + 2, '\t');
			if (end)
			{
				*end = '\0';
				char *title = strchr(end + 1, '\t');
				char *titleEnd = title ? strchr(++title, '\t') : NULL;
				if (!strcmp(path, line + 2) && titleEnd)
				{
					*titleEnd = '\0';
					snprintf(selectionTitle, sizeof(selectionTitle), APP_DISPLAY_NAME " - %s", title);
					selected = row;
				}
			}
			row++;
		}
	}
	fclose(trace);
	return selected >= 0 && click(io, screen, nativeGameX(window),
		nativeFirstRowY(window) + selected * nativeRowHeight(window)) && expectTitle(screen, selectionTitle);
}

static BOOL resizeChoiceLayout(struct IOStdReq *io, struct Screen *screen,
	struct WindowState *window, WORD width, WORD height)
{
	WORD x = window->left + window->width - 5;
	WORD y = window->top + window->height - window->borderBottom / 2;
	if (!movePointer(io, screen, x, y) || !press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, FALSE) ||
	    !positionPointer(io, screen, x + width - window->width, y + height - window->height,
		IEQUALIFIER_LEFTBUTTON))
		return FALSE;
	Delay(10);
	if (!press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE))
		return FALSE;
	for (int retry = 0; retry < 30; retry++)
	{
		struct NativeGeometry geometry;
		if (snapshot(screen, window) && window->width == width &&
		    readNativeGeometry(window, &geometry))
			return TRUE;
		Delay(4);
	}
	printf("FAIL: window never reached requested filter width %d (observed %d)\n",
		width, window->width);
	return FALSE;
}

static BOOL closeChoiceWindow(struct IOStdReq *io, struct Screen *screen, struct WindowState *window)
{
	return click(io, screen, window->left + 8, window->top + window->borderTop / 2) &&
		waitForGameEditClose(screen, NULL);
}

static BOOL exerciseGenreChoices(struct IOStdReq *io, struct Screen *screen, struct WindowState *window)
{
	static const UWORD query[] = { 0x17, 0x17, KEY_RETURN }; /* ii, Return */
	static const UWORD clear[] = { 0x41, 0x41, KEY_RETURN };
	struct ChoiceState state;
	WORD wideWidth = window->width, wideHeight = window->height;
	if (!chooseGenre(io, screen, window, 0, 2) ||
	    !captureChoices("strategy", 1, &state) ||
	    !chooseGroup(io, screen, window, GROUP_ALL, GROUP_FAVOURITES) ||
	    !captureChoices("favourites", state.serial + 1, &state) ||
	    !resizeChoiceLayout(io, screen, window, window->minWidth, wideHeight - 28) ||
	    !captureChoices("compact-favourites", state.serial, &state) ||
	    !chooseGenre(io, screen, window, state.genre, 3) ||
	    !captureChoices("compact-unknown", state.serial + 1, &state) ||
	    !chooseGenre(io, screen, window, state.genre, 2) ||
	    !captureChoices("compact-strategy", state.serial + 1, &state) ||
	    !resizeChoiceLayout(io, screen, window, wideWidth, wideHeight) ||
	    !captureChoices("wide-strategy", state.serial, &state) ||
	    !enterSearch(io, screen, nativeSearchX(window), nativeSearchY(window), query, 3) ||
	    !captureChoices("query", state.serial + 1, &state) ||
	    !enterSearch(io, screen, nativeSearchX(window), nativeSearchY(window), clear, 3))
		return FALSE;
	static const char *const stages[] = { "unknown", "custom", "lowercase", "arcade" };
	static const ULONG choices[] = { 3, 4, 5, 1 };
	for (size_t step = 0; step < sizeof(choices) / sizeof(choices[0]); step++)
		if (!chooseGenre(io, screen, window, state.genre, choices[step]) ||
		    !captureChoices(stages[step], state.serial + 1, &state))
			return FALSE;
	return closeChoiceWindow(io, screen, window);
}

static BOOL openChoiceGameEditor(struct IOStdReq *io, struct Screen *screen, const struct WindowState *window,
	const char *path, int positions[GE_INFO_COUNT][2])
{
	if (!selectObservedGame(io, screen, window, path))
		return FALSE;
	Delay(12);
	return openGameInformationProbe(io, screen, positions);
}

static BOOL saveChoiceGame(struct IOStdReq *io, struct Screen *screen, int positions[GE_INFO_COUNT][2])
{
	return clickGameEditControl(io, screen, positions, GE_INFO_SAVE) &&
		waitForGameEditClose(screen, editInfoTitle);
}

static BOOL renameChoiceGame(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *window, const char *path, struct ChoiceState *state)
{
	int positions[GE_INFO_COUNT][2];
	return openChoiceGameEditor(io, screen, window, path, positions) &&
		replaceGameEditField(io, screen, positions, GE_INFO_TITLE, "Sky Chase", "Dune Arcade") &&
		saveChoiceGame(io, screen, positions) &&
		captureChoices("compact-rename", state->serial + 1, state);
}

static BOOL editChoiceGenre(struct IOStdReq *io, struct Screen *screen, const struct WindowState *window,
	const char *path, ULONG genre, const char *stage, struct ChoiceState *state)
{
	int positions[GE_INFO_COUNT][2];
	return openChoiceGameEditor(io, screen, window, path, positions) &&
		chooseNestedGenre(io, screen, positions, GE_INFO_GENRE, genre, TRUE) &&
		saveChoiceGame(io, screen, positions) &&
		captureChoices(stage, state->serial + 1, state);
}

static BOOL copyChoiceLibrary(const char *stage)
{
	char command[128];
	snprintf(command, sizeof(command), "C:Copy " SMOKE_LIST_PATH " LauncherTest:%s.csv", stage);
	return SystemTagList(command, NULL) == 0;
}

static BOOL changeChipsetRecord(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *window)
{
	static const char path[] = "LauncherTest:Repository With Spaces/Fixture Game/Space Test.slave";
	int positions[GE_INFO_COUNT][2];
	return openChoiceGameEditor(io, screen, window, path, positions) &&
		chooseGameInfoOption(io, screen, positions, GE_INFO_CHIPSET, 1, 2) && /* OCS to ECS */
		saveChoiceGame(io, screen, positions);
}

static BOOL exerciseChipsetChoices(struct IOStdReq *io, struct Screen *screen, struct WindowState *window)
{
	static const char sky[] = "Games:Chipset/SkyChase.slave";
	static const UWORD clearDune[] = { 0x41, 0x41, 0x41, 0x41, KEY_RETURN };
	struct ChoiceState state;
	if (!moveWindowDown(io, screen, window) ||
	    !click(io, screen, nativeHeaderX(window, 92), nativeHeaderY(window)))
		return FALSE;
	Delay(10);
	if (!click(io, screen, nativeHeaderX(window, 92), nativeHeaderY(window)) ||
	    !chooseGenre(io, screen, window, 0, 2) ||
	    !chooseChipset(io, screen, window, 0, 2) ||
	    !chooseGroup(io, screen, window, GROUP_ALL, GROUP_FAVOURITES) ||
	    !captureChoices("wide", 3, &state) ||
	    !chooseChipset(io, screen, window, 2, 3) ||
	    !chooseChipset(io, screen, window, 3, 4) ||
	    !chooseChipset(io, screen, window, 4, 5) ||
	    !chooseChipset(io, screen, window, 5, 6) ||
	    !captureChoices("mixed-unspecified", state.serial + 4, &state) ||
	    !chooseChipset(io, screen, window, 6, 5) ||
	    !chooseChipset(io, screen, window, 5, 4) ||
	    !chooseChipset(io, screen, window, 4, 3) ||
	    !chooseChipset(io, screen, window, 3, 2) ||
	    !captureChoices("mixed-unspecified-reset", state.serial + 4, &state) ||
	    !selectObservedGame(io, screen, window, sky) ||
	    !captureChoices("wide-selected", state.serial, &state))
		return FALSE;

	WORD wideWidth = window->width, wideHeight = window->height;
	if (!resizeChoiceLayout(io, screen, window, window->minWidth, window->height - 28) ||
	    !captureChoices("compact-selected", state.serial, &state) ||
	    !chooseGenre(io, screen, window, state.genre, state.genre) ||
	    !captureChoices("compact-repeated", state.serial, &state) ||
	    !searchForDune(io, screen, nativeSearchX(window), nativeSearchY(window)) ||
	    !captureChoices("compact-search", state.serial + 1, &state) ||
	    !enterSearch(io, screen, nativeSearchX(window), nativeSearchY(window), clearDune, 5) ||
	    !captureChoices("compact-cleared", state.serial + 1, &state) ||
	    !renameChoiceGame(io, screen, window, sky, &state) ||
	    !resizeChoiceLayout(io, screen, window, wideWidth, wideHeight) ||
	    !captureChoices("wide-restored", state.serial, &state))
		return FALSE;

	/* Right Amiga+H opens Hidden Games and keeps Genre and Chipset. */
	if (!pressWindowMenuKey(io, screen, window, GL_KEY_HIDDEN_VIEW) ||
	    !captureChoices("hidden-aga", state.serial + 1, &state) ||
	    !chooseChipset(io, screen, window, state.chipset, 0) ||
	    !captureChoices("hidden-chipset-reset", state.serial + 1, &state) ||
	    !chooseGenre(io, screen, window, state.genre, 0) ||
	    !captureChoices("hidden-genre-reset", state.serial + 1, &state) ||
	    !chooseGenre(io, screen, window, state.genre, 2) ||
	    !captureChoices("hidden-genre-arcade", state.serial + 1, &state) ||
	    !chooseChipset(io, screen, window, 0, 2) ||
	    !chooseChipset(io, screen, window, 2, 5) ||
	    !captureChoices("hidden-cd32", state.serial + 2, &state) ||
	    !selectObservedGame(io, screen, window, "Games:Chipset/ArcadeHidden.slave") ||
	    !captureChoices("hidden-selected", state.serial, &state) ||
	    !resizeChoiceLayout(io, screen, window, window->minWidth, wideHeight - 28) ||
	    !captureChoices("hidden-compact-cd32", state.serial, &state) ||
	    !chooseChipset(io, screen, window, state.chipset, 2) ||
	    !captureChoices("hidden-compact-aga", state.serial + 1, &state) ||
	    !resizeChoiceLayout(io, screen, window, wideWidth, wideHeight) ||
	    !captureChoices("hidden-reset", state.serial, &state) ||
	    /* Right Amiga+H returns from Hidden Games to All Games with the same Genre, Chipset and sort.
	     * Favourites is then chosen again. */
	    !pressWindowMenuKey(io, screen, window, GL_KEY_HIDDEN_VIEW) ||
	    !captureChoices("visible-all", state.serial + 1, &state) ||
	    !chooseGroup(io, screen, window, GROUP_ALL, GROUP_FAVOURITES) ||
	    !captureChoices("visible-restored", state.serial + 1, &state))
		return FALSE;

	if (!copyChoiceLibrary("before-scan") ||
	    !scanRepositoriesExpectSuccess(io, screen, window) ||
	    !captureChoices("scan-reordered", state.serial + 1, &state) ||
	    !copyChoiceLibrary("scan-reordered") ||
	    !chooseChipset(io, screen, window, state.chipset, 4) ||
	    !captureChoices("before-scan", state.serial + 1, &state) ||
	    !changeChipsetRecord(io, screen, window) || !scanRepositoriesExpectSuccess(io, screen, window) ||
	    !captureChoices("after-scan", state.serial + 1, &state) ||
	    !copyChoiceLibrary("scan-updated") ||
	    !chooseChipset(io, screen, window, state.chipset, 1) ||
	    !captureChoices("scanned", state.serial + 1, &state))
		return FALSE;

	if (!chooseChipset(io, screen, window, state.chipset, 2) ||
	    !chooseGenre(io, screen, window, state.genre, 3) ||
	    !captureChoices("file-genre", state.serial + 2, &state) ||
	    !editChoiceGenre(io, screen, window, "Games:Chipset/FileSolo.slave", 1, "file-genre-edited", &state) ||
	    !resizeChoiceLayout(io, screen, window, window->minWidth, window->height - 28) ||
	    !captureChoices("compact-file-genre", state.serial, &state) ||
	    /* Adjacent choices avoid accumulated popup row-height differences. */
	    !chooseGenre(io, screen, window, state.genre, 1) ||
	    !chooseGenre(io, screen, window, 1, 2) ||
	    !chooseGenre(io, screen, window, 2, 3) ||
	    !chooseGenre(io, screen, window, 3, 4) ||
	    !captureChoices("record-genre", state.serial + 4, &state) ||
	    !editChoiceGenre(io, screen, window, "Games:Chipset/RecordSolo.slave", 2, "record-genre-edited", &state))
		return FALSE;
	return closeChoiceWindow(io, screen, window);
}

static BOOL openChoiceWindow(struct IOStdReq *io, struct Screen *screen, struct WindowState *window)
{
	int atMinimum = 0;
	for (int retry = 0; retry < 150; retry++)
	{
		struct NativeGeometry geometry;
		if (!snapshot(screen, window) || window->requesting || !readNativeGeometry(window, &geometry))
			atMinimum = 0;
		else if (window->width > window->minWidth)
			return TRUE;
		/* A locale whose controls need the whole opening width correctly opens at its minimum. Once it
		 * has settled there, grow it on this screen so the wide and compact states stay distinct. */
		else if (++atMinimum == 10)
		{
			WORD width = window->minWidth + 64;
			if (window->left + width > screen->Width)
				width = screen->Width - window->left;
			if (width <= window->minWidth)
				break;
			printf("Choice window opened at its %d px minimum; growing it to %d px\n", window->minWidth, width);
			return resizeChoiceLayout(io, screen, window, width, window->height);
		}
		Delay(5);
	}
	puts("FAIL: wide filter controls did not open");
	return FALSE;
}

static BOOL exerciseFilters(struct IOStdReq *io, struct Screen *screen, BOOL chipset)
{
	struct WindowState window;
	if (!openChoiceWindow(io, screen, &window))
		return FALSE;
	if (chipset)
		return exerciseChipsetChoices(io, screen, &window);
	return moveWindowDown(io, screen, &window) &&
		click(io, screen, nativeHeaderX(&window, 92), nativeHeaderY(&window)) &&
		exerciseGenreChoices(io, screen, &window);
}

static BOOL exerciseLibraryChoices(struct IOStdReq *io, struct Screen *screen, BOOL assigned)
{
	struct WindowState window;
	struct ChoiceState state;
	if (!openChoiceWindow(io, screen, &window) || !captureChoices("initial", 0, &state))
		return FALSE;
	if (!assigned)
		return chooseGenre(io, screen, &window, state.genre, 0) &&
			chooseChipset(io, screen, &window, state.chipset, 0) &&
			captureChoices("all", state.serial, &state) &&
			closeChoiceWindow(io, screen, &window);
	return chooseGenre(io, screen, &window, state.genre, 1) &&
		captureChoices("genre-selected", state.serial + 1, &state) &&
		chooseChipset(io, screen, &window, state.chipset, 1) &&
		captureChoices("both-selected", state.serial + 1, &state) &&
		chooseGenre(io, screen, &window, state.genre, 0) &&
		captureChoices("genre-cleared", state.serial + 1, &state) &&
		chooseChipset(io, screen, &window, state.chipset, 0) &&
		captureChoices("all", state.serial + 1, &state) &&
		closeChoiceWindow(io, screen, &window);
}

/* Filters put All first; the editors put unset first and omit its stored value. */
enum LocaleGenreFilter { LOCALE_ALL, LOCALE_GERMAN, LOCALE_FRENCH, LOCALE_UNSET, LOCALE_ENGLISH };

static BOOL observeLocaleGenre(struct IOStdReq *io, struct Screen *screen, const struct WindowState *window,
	struct ChoiceState *state, ULONG genre, const char *filterStage, const char *path, const char *selectedStage)
{
	return chooseGenre(io, screen, window, state->genre, genre) &&
		captureChoices(filterStage, state->serial + 1, state) &&
		selectObservedGame(io, screen, window, path) &&
		captureChoices(selectedStage, state->serial, state);
}

static BOOL editLocalizedChoice(struct IOStdReq *io, struct Screen *screen,
	const char *dialog, ULONG genre, BOOL save)
{
	int controls[GE_COUNT][2];
	return openGameEditProbe(io, screen, GL_KEY_EDIT_INFO, dialog, controls) &&
		chooseNestedGenre(io, screen, controls, GE_SECOND, genre, TRUE) &&
		clickGameEditControl(io, screen, controls, save ? GE_SAVE : GE_CANCEL) &&
		waitForGameEditClose(screen, dialog);
}

static BOOL addLocalizedChoice(struct IOStdReq *io, struct Screen *screen,
	const char *dialog, ULONG literal, BOOL unset, BOOL save)
{
	int controls[GE_COUNT][2];
	const char *title = unset ? "Added Unset" : "Added Literal";
	const char *path = unset ? "LauncherTest:locunset.slave" : "LauncherTest:locliteral.slave";
	if (!openGameEditProbe(io, screen, GL_KEY_ADD_GAME, dialog, controls) ||
	    !replaceGameEditField(io, screen, controls, GE_FIRST, "", title) ||
	    !replaceGameEditField(io, screen, controls, GE_SECOND, "", path))
		return FALSE;
	return chooseNestedGenre(io, screen, controls, GE_FOURTH, literal, TRUE) &&
		(!unset || chooseNestedGenre(io, screen, controls, GE_FOURTH, 0, TRUE)) &&
		clickGameEditControl(io, screen, controls, save ? GE_SAVE : GE_CANCEL) &&
		waitForGameEditClose(screen, dialog);
}

static BOOL exerciseLocalizedEdits(struct IOStdReq *io, struct Screen *screen, struct WindowState *window,
	struct ChoiceState *state, BOOL french)
{
	const char *info = french ? "Informations sur le jeu" : "Spielinformationen";
	const char *add = french ? "Ajouter un jeu" : "Spiel hinzuf\374gen";
	const char *edit = french ? "Games:Genres/EditFrench.slave" : "Games:Genres/EditGerman.slave";
	const char *selected = french ? APP_DISPLAY_NAME " - Edit French" : APP_DISPLAY_NAME " - Edit German";
	ULONG literal = french ? LOCALE_FRENCH : LOCALE_GERMAN;
	return observeLocaleGenre(io, screen, window, state, literal, "locale-edit-filter", edit, "locale-edit-target") &&
		editLocalizedChoice(io, screen, info, 0, FALSE) &&
		captureSmokeList("info-cancel", 0) &&
		expectTitle(screen, selected) &&
		editLocalizedChoice(io, screen, info, 0, TRUE) &&
		captureChoices("locale-info-unset", state->serial + 1, state) &&
		captureSmokeList("info-unset-save", 1) &&
		observeLocaleGenre(io, screen, window, state, LOCALE_UNSET, "locale-reedit-filter",
			"Games:Genres/EditUnset.slave", "locale-reedit-target") &&
		editLocalizedChoice(io, screen, info, literal, TRUE) &&
		captureChoices("locale-info-literal", state->serial + 1, state) &&
		captureSmokeList("info-literal-save", 2) &&
		chooseGenre(io, screen, window, state->genre, LOCALE_ALL) &&
		captureChoices("locale-add-start", state->serial + 1, state) &&
		addLocalizedChoice(io, screen, add, literal, FALSE, FALSE) &&
		captureSmokeList("add-cancel", 2) &&
		addLocalizedChoice(io, screen, add, literal, FALSE, TRUE) &&
		captureSmokeList("add-literal", 3) &&
		addLocalizedChoice(io, screen, add, literal, TRUE, TRUE) &&
		captureSmokeList("add-unset", 4);
}

static BOOL exerciseLocalizedChoices(struct IOStdReq *io, struct Screen *screen, const char *mode)
{
	struct WindowState window;
	struct ChoiceState state;
	if (!openChoiceWindow(io, screen, &window))
		return FALSE;
	printf("Choice locale Workbench screen: %dx%d, wide window: %dx%d\n",
		screen->Width, screen->Height, window.width, window.height);
	if (!captureChoices("locale-wide-all", 0, &state) ||
	    !observeLocaleGenre(io, screen, &window, &state, LOCALE_UNSET, "locale-unset-filter",
		"Games:Genres/Blank.slave", "locale-blank") ||
	    !selectObservedGame(io, screen, &window, "Games:Genres/Legacy.slave") ||
	    !captureChoices("locale-legacy", state.serial, &state) ||
	    !moveWindowDown(io, screen, &window) ||
	    !resizeChoiceLayout(io, screen, &window, window.minWidth, window.height - 28) ||
	    !captureChoices("locale-compact-unset", state.serial, &state) ||
	    !observeLocaleGenre(io, screen, &window, &state, LOCALE_FRENCH, "locale-french-filter",
		"Games:Genres/French.slave", "locale-french") ||
	    !observeLocaleGenre(io, screen, &window, &state, LOCALE_GERMAN, "locale-german-filter",
		"Games:Genres/German.slave", "locale-german") ||
	    !observeLocaleGenre(io, screen, &window, &state, LOCALE_ENGLISH, "locale-english-filter",
		"Games:Genres/English.slave", "locale-english"))
		return FALSE;

	if (!strstr(mode, "-reopen") &&
	    !exerciseLocalizedEdits(io, screen, &window, &state, !strcmp(mode, "choice-fr")))
		return FALSE;
	return closeChoiceWindow(io, screen, &window);
}
