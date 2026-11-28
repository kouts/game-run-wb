/* Test-only geometry observer and real input for the native game dialogs. */

#if defined(GAMELAUNCH_GAME_EDIT_GEOMETRY)

/* Include after the EDIT_* action enum in the disposable build. */
static Object *gameEditButtons[EDIT_POUET + 1];

static Object *rememberGameEditButton(Object *object, ULONG id)
{
	gameEditButtons[id] = object;
	return object;
}

#undef Button
#define Button(text, id) rememberGameEditButton( \
	ButtonObject, GA_Text, text, GA_ID, id, GA_RelVerify, TRUE, End, id)

static void recordGameEditGeometry(struct Window *window, Object *const *controls, size_t count)
{
	FILE *file = fopen("GameLaunchTest:game-edit-controls.txt", "w");
	if (!file)
		return;
	for (size_t i = 0; i < count; i++)
	{
		struct Gadget *gadget = (struct Gadget *)controls[i];
		if (!gadget)
			break;
		int targetX = !strcmp(window->Title, "Game Information") && (i == 2 || i == 3) ?
			5 : gadget->Width / 2;
		fprintf(file, "%d %d\n", window->LeftEdge + gadget->LeftEdge + targetX,
			window->TopEdge + gadget->TopEdge + gadget->Height / 2);
	}
	fclose(file);
}

static void recordGameInformation(struct Window *window, Object *const *fields)
{
	FILE *file = fopen("GameLaunchTest:game-information.txt", "w");
	if (!file)
		return;
	for (int i = 0; i < 5; i++)
	{
		ULONG text = 0, readOnly = 0;
		GetAttr(STRINGA_TextVal, fields[i], &text);
		GetAttr(GA_ReadOnly, fields[i], &readOnly);
		fprintf(file, "%d %s\n", readOnly != 0, text ? (const char *)text : "");
	}
	for (int i = EDIT_LEMON; i <= EDIT_POUET; i++)
	{
		struct Gadget *button = (struct Gadget *)gameEditButtons[i];
		if (button)
			fprintf(file, "%d %d\n", window->LeftEdge + button->LeftEdge + button->Width / 2,
				window->TopEdge + button->TopEdge + button->Height / 2);
	}
	fclose(file);
}

static void recordEditorGenres(struct Window *window, Object *chooser, const struct GenreChoices *choices)
{
	FILE *file = fopen("GameLaunchTest:editor-genres.tsv", "a");
	if (!file)
		return;
	ULONG selected = ~0UL;
	GetAttr(CHOOSER_Selected, chooser, &selected);
	fprintf(file, "%s\t%lu", window->Title, selected);
	for (size_t i = 0; i < choices->count; i++)
		fprintf(file, "\t%s", choices->labels[i]);
	fputc('\n', file);
	fclose(file);
}

static void recordIconTooltypes(struct Window *window, Object *editor)
{
	if (!editor)
		return;
	char *text = (char *)DoGadgetMethod((struct Gadget *)editor, window, NULL, GM_TEXTEDITOR_ExportText, NULL);
	if (!text)
		return;
	FILE *file = fopen("GameLaunchTest:real-icon-tooltypes.txt", "w");
	if (file)
	{
		fputs(text, file);
		fclose(file);
	}
	FreeVec(text);
}

#else

enum { GE_FIRST, GE_SECOND, GE_THIRD, GE_FOURTH, GE_SAVE, GE_CANCEL, GE_COUNT };
static const char editInfoTitle[] = "Game Information";
static const char editPropertiesTitle[] = "Game Launch Options";
static const char editAddTitle[] = "Add a Standalone Game";
static const char editGeometryFile[] = "GameLaunchTest:game-edit-controls.txt";
static const char editOldPath[] = "GameLaunchTest:edits/old.slave";
static const char editNewPath[] = "gamelaunchtest:edits/new.slave";

static BOOL gameEditKey(struct IOStdReq *io, UWORD code, UWORD qualifier)
{
	struct InputEvent event = { 0 };
	event.ie_Class = IECLASS_RAWKEY;
	event.ie_Code = code;
	event.ie_Qualifier = qualifier;
	if (!sendEvent(io, &event))
		return FALSE;
	event.ie_Code |= IECODE_UP_PREFIX;
	return sendEvent(io, &event);
}

static BOOL typeGameEditText(struct IOStdReq *io, const char *text)
{
	static const char keyboardTop[] = "qwertyuiop";
	static const char keyboardMiddle[] = "asdfghjkl";
	static const char keyboardBottom[] = "zxcvbnm";
	for (; *text; text++)
	{
		UWORD qualifier = 0;
		char ch = *text;
		if (ch >= 'A' && ch <= 'Z')
		{
			qualifier = IEQUALIFIER_LSHIFT;
			ch += 'a' - 'A';
		}
		UWORD key;
		const char *at;
		if ((at = strchr(keyboardTop, ch)) != NULL)
			key = 0x10 + (at - keyboardTop);
		else if ((at = strchr(keyboardMiddle, ch)) != NULL)
			key = 0x20 + (at - keyboardMiddle);
		else if ((at = strchr(keyboardBottom, ch)) != NULL)
			key = 0x31 + (at - keyboardBottom);
		else if (ch >= '1' && ch <= '9')
			key = ch - '0';
		else if (ch == '0')
			key = 0x0a;
		else if (ch == '=')
			key = 0x0c;
		else if (ch == ':' || ch == ';')
		{
			key = 0x29;
			if (ch == ':')
				qualifier = IEQUALIFIER_LSHIFT;
		}
		else if (ch == '"')
		{
			key = 0x2a;
			qualifier = IEQUALIFIER_LSHIFT;
		}
		else if (ch == '/')
			key = 0x3a;
		else if (ch == '.')
			key = 0x39;
		else if (ch == ' ')
			key = 0x40;
		else
			return FALSE;
		if (!gameEditKey(io, key, qualifier))
			return FALSE;
	}
	return TRUE;
}

enum { GAME_EDIT_POLL_ATTEMPTS = 75, GAME_EDIT_POLL_TICKS = 4 };

static BOOL waitForGameEditMain(struct Screen *screen, struct WindowState *main, const char *expected)
{
	BOOL found = FALSE;
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		found = snapshot(screen, main);
		if (found && (main->inputEvents & IDCMP_MENUPICK) && windowAcceptsInput(main) &&
		    (!expected || !strcmp(main->title, expected)))
			return TRUE;
		Delay(GAME_EDIT_POLL_TICKS);
	}
	if (!found)
		puts("FAIL: the GameLaunch parent window was unavailable");
	else
		printf("FAIL: expected input-ready '%s', got '%s' (active %d, requester %d, IDCMP 0x%lx)\n",
			expected ? expected : "GameLaunch parent", main->title, main->active,
			main->requesting, (unsigned long)main->inputEvents);
	return FALSE;
}

static BOOL openGameEditProbe(struct IOStdReq *io, struct Screen *screen, UWORD menuKey,
	const char *title, int positions[GE_COUNT][2])
{
	remove(editGeometryFile);
	struct WindowState main;
	if (!snapshot(screen, &main) ||
	    !click(io, screen, main.left + main.width / 2, main.top + main.borderTop / 2))
		return FALSE;
	if (!waitForGameEditMain(screen, &main, NULL) || !pressMenuKey(io, menuKey))
		return FALSE;
	struct WindowState dialog;
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		if (snapshotWindow(screen, &dialog, title) && windowAcceptsInput(&dialog))
		{
			FILE *file = fopen(editGeometryFile, "r");
			if (file)
			{
				int count = 0;
				while (count < GE_COUNT && fscanf(file, "%d %d", &positions[count][0], &positions[count][1]) == 2)
					count++;
				fclose(file);
				if (count == GE_COUNT)
				{
					for (int i = 0; i < GE_COUNT; i++)
						if (positions[i][0] < dialog.left || positions[i][0] >= dialog.left + dialog.width ||
						    positions[i][1] < dialog.top || positions[i][1] >= dialog.top + dialog.height)
						{
							printf("FAIL: control %d is outside the %s window\n", i, title);
							return FALSE;
						}
					return TRUE;
				}
			}
		}
		Delay(GAME_EDIT_POLL_TICKS);
	}
	printf("FAIL: could not open %s with recorded controls\n", title);
	ULONG lock = LockIBase(0);
	for (const struct Window *window = screen->FirstWindow; window; window = window->NextWindow)
		if (window->Title)
			printf("  %s, bounds %d,%d %dx%d, active %d\n", window->Title,
			       window->LeftEdge, window->TopEdge, window->Width, window->Height,
			       window == IntuitionBase->ActiveWindow);
	UnlockIBase(lock);
	return FALSE;
}

static BOOL clickGameEditControl(struct IOStdReq *io, struct Screen *screen, int positions[GE_COUNT][2], int control)
{
	return click(io, screen, positions[control][0], positions[control][1]);
}

static BOOL replaceGameEditField(struct IOStdReq *io, struct Screen *screen,
	int positions[GE_COUNT][2], int control, const char *before, const char *after)
{
	if (!clickGameEditControl(io, screen, positions, control))
		return FALSE;
	Delay(4);
	for (const char *ch = before; *ch; ch++)
		if (!gameEditKey(io, 0x4e, 0))
			return FALSE;
	for (const char *ch = before; *ch; ch++)
		if (!gameEditKey(io, 0x41, 0))
			return FALSE;
	return typeGameEditText(io, after);
}

static BOOL waitForGameEditClose(struct Screen *screen, const char *title)
{
	struct WindowState dialog;
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		if (!snapshotWindow(screen, &dialog, title))
			return TRUE;
		Delay(GAME_EDIT_POLL_TICKS);
	}
	printf("FAIL: %s stayed open\n", title ? title : "the GameLaunch parent");
	return FALSE;
}

static BOOL selectGameEditFirstRow(struct IOStdReq *io, struct Screen *screen, const char *expected)
{
	struct WindowState main;
	if (!waitForGameEditMain(screen, &main, NULL))
		return FALSE;
	WORD x = main.left + main.width / 3, y = nativeFirstRowY(&main);
	if (!click(io, screen, x, y) || !waitForGameEditMain(screen, &main, expected))
	{
		printf("FAIL: first game row at %d,%d did not select '%s'\n", x, y, expected);
		return FALSE;
	}
	return TRUE;
}

static BOOL checkCsvValidation(struct IOStdReq *io, struct Screen *screen,
	int positions[GE_COUNT][2], const char *original, const char *editorTitle, const char *capture)
{
	static const char invalidTitle[] = "invalid\";title";
	if (!replaceGameEditField(io, screen, positions, GE_FIRST, original, invalidTitle) ||
	    !clickGameEditControl(io, screen, positions, GE_SAVE))
		return FALSE;

	struct WindowState alert;
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		if (snapshotWindow(screen, &alert, "GameLaunch") && alert.active)
		{
			char command[180];
			snprintf(command, sizeof(command),
				"GameLaunchTest:snapshot-frame GameLaunchTest:%s.ppm ACTIVE \"GameLaunch\" "
				">GameLaunchTest:%s.log", capture, capture);
			if (SystemTagList(command, NULL) != 0 ||
			    !click(io, screen, alert.left + alert.width / 2,
			    alert.top + alert.height - alert.borderBottom - 8))
				return FALSE;
			struct WindowState editor;
			for (int retry = 0; retry < GAME_EDIT_POLL_ATTEMPTS; retry++)
			{
				if (snapshotWindow(screen, &editor, editorTitle) && windowAcceptsInput(&editor))
					return replaceGameEditField(io, screen, positions, GE_FIRST, invalidTitle, original);
				Delay(GAME_EDIT_POLL_TICKS);
			}
			break;
		}
		Delay(GAME_EDIT_POLL_TICKS);
	}
	printf("FAIL: %s did not reject the invalid CSV title and return to the editor\n", editorTitle);
	return FALSE;
}

static BOOL editInfoFixture(struct IOStdReq *io, struct Screen *screen, BOOL save)
{
	int positions[GE_COUNT][2];
	if (!openGameEditProbe(io, screen, 0x17, editInfoTitle, positions) ||
	    (!save && !checkCsvValidation(io, screen, positions, "alpha", editInfoTitle, "csv-info-alert")) ||
	    !replaceGameEditField(io, screen, positions, GE_FIRST, "alpha", "edited") ||
	    !replaceGameEditField(io, screen, positions, GE_SECOND, "Arcade", "Adventure") ||
	    !clickGameEditControl(io, screen, positions, GE_THIRD) ||
	    !clickGameEditControl(io, screen, positions, GE_FOURTH) ||
	    !clickGameEditControl(io, screen, positions, save ? GE_SAVE : GE_CANCEL))
		return FALSE;
	return waitForGameEditClose(screen, editInfoTitle);
}

static BOOL waitForGameEditWindow(struct Screen *screen, const char *title, struct WindowState *window)
{
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		if (snapshotWindow(screen, window, title) && windowAcceptsInput(window))
			return TRUE;
		Delay(GAME_EDIT_POLL_TICKS);
	}
	printf("FAIL: '%s' did not become ready for input\n", title);
	return FALSE;
}

static BOOL cancelGameEditPicker(struct IOStdReq *io, struct Screen *screen, int positions[GE_COUNT][2],
	int browse, const char *editorTitle, const char *capture)
{
	const char *title = "Choose a Game File";
	struct WindowState picker, editor;
	if (!clickGameEditControl(io, screen, positions, browse) ||
	    !waitForGameEditWindow(screen, title, &picker))
		return FALSE;
	if (picker.top + picker.height > screen->Height)
	{
		if (!dragVertically(io, screen, picker.left + picker.width / 2,
		    picker.top + picker.borderTop / 2, 16 - picker.top) ||
		    !waitForGameEditWindow(screen, title, &picker))
			return FALSE;
	}
	/* Capture the visible requester before sending the Cancel click. */
	char command[180];
	snprintf(command, sizeof(command), "GameLaunchTest:snapshot-frame GameLaunchTest:%s.ppm ACTIVE "
		"\"Choose a Game File\" >GameLaunchTest:%s.log", capture, capture);
	if (SystemTagList(command, NULL) != 0)
		return FALSE;
	printf("%s picker was %d,%d %dx%d, border bottom %d, input classes %08lx\n",
	       editorTitle, picker.left, picker.top, picker.width, picker.height, picker.borderBottom, picker.inputEvents);
	return click(io, screen, picker.left + picker.width * 8 / 9,
	             picker.top + picker.height - picker.borderBottom - 8) &&
		waitForGameEditClose(screen, title) && waitForGameEditWindow(screen, editorTitle, &editor);
}

static BOOL editPropertiesFixture(struct IOStdReq *io, struct Screen *screen, BOOL save)
{
	int positions[GE_COUNT][2];
	if (!openGameEditProbe(io, screen, 0x19, editPropertiesTitle, positions) ||
	    (!save && !cancelGameEditPicker(io, screen, positions, GE_THIRD, editPropertiesTitle, "asl-picker")) ||
	    !replaceGameEditField(io, screen, positions, GE_FIRST, editOldPath, editNewPath) ||
	    !gameEditKey(io, 0x44, 0))
		return FALSE;
	Delay(8);
	if (!clickGameEditControl(io, screen, positions, GE_SECOND) ||
	    !typeGameEditText(io, save ? "CUSTOM1=7" : "CUSTOM1=8") ||
	    !clickGameEditControl(io, screen, positions, save ? GE_SAVE : GE_CANCEL))
		return FALSE;
	return waitForGameEditClose(screen, editPropertiesTitle);
}

static BOOL addGameEditFixture(struct IOStdReq *io, struct Screen *screen, BOOL save)
{
	int positions[GE_COUNT][2];
	if (!openGameEditProbe(io, screen, 0x20, editAddTitle, positions) ||
	    (!save && !cancelGameEditPicker(io, screen, positions, GE_FOURTH, editAddTitle, "add-game-picker")) ||
	    (!save && !checkCsvValidation(io, screen, positions, "", editAddTitle, "csv-add-alert")) ||
	    !replaceGameEditField(io, screen, positions, GE_FIRST, "", "added") ||
	    !replaceGameEditField(io, screen, positions, GE_SECOND, "", "gamelaunchtest:edits/extra") ||
	    !replaceGameEditField(io, screen, positions, GE_THIRD, "Unknown", "Adventure") ||
	    !clickGameEditControl(io, screen, positions, save ? GE_SAVE : GE_CANCEL))
		return FALSE;
	return waitForGameEditClose(screen, editAddTitle);
}

static BOOL selectHiddenGenreAlpha(struct IOStdReq *io, struct Screen *screen)
{
	/* The parent can still have a requester after the editor window disappears. */
	for (int attempt = 0; attempt < 75; attempt++)
	{
		ULONG lock = LockIBase(0);
		const struct Window *active = IntuitionBase->ActiveWindow;
		BOOL ready = active && active->WScreen == screen && active->ReqCount == 0 && active->Title &&
			!strcmp(active->Title, "GameLaunch");
		UnlockIBase(lock);
		if (ready)
			return gameEditKey(io, 0x4d, 0) && expectTitle(screen, "GameLaunch - alpha");
		Delay(4);
	}
	puts("FAIL: the GameLaunch parent did not become active with its requester released");
	return FALSE;
}

static BOOL exerciseHiddenGenres(struct IOStdReq *io, struct Screen *screen)
{
	int positions[GE_COUNT][2];
	if (!expectTitle(screen, "GameLaunch") ||
	    !openGameEditProbe(io, screen, 0x20, editAddTitle, positions) ||
	    !clickGameEditControl(io, screen, positions, GE_CANCEL) ||
	    !waitForGameEditClose(screen, editAddTitle))
		return FALSE;
	if (!selectHiddenGenreAlpha(io, screen))
	{
		puts("FAIL: could not select alpha after cancelling Add a Standalone Game");
		return FALSE;
	}
	if (!openGameEditProbe(io, screen, 0x17, editInfoTitle, positions) ||
	    !replaceGameEditField(io, screen, positions, GE_SECOND, "Arcade", "Edited Genre"))
		return FALSE;
	FILE *genres = fopen("GameLaunchTest:genres", "a");
	if (!genres)
		return FALSE;
	BOOL written = fputs("Fresh File\n", genres) >= 0;
	if (fclose(genres) || !written ||
	    !clickGameEditControl(io, screen, positions, GE_SAVE) || !waitForGameEditClose(screen, editInfoTitle) ||
	    !waitForSavedList("\"Edited Genre\"") || !expectTitle(screen, "GameLaunch - alpha") ||
	    !openGameEditProbe(io, screen, 0x20, editAddTitle, positions) ||
	    !clickGameEditControl(io, screen, positions, GE_CANCEL) ||
	    !waitForGameEditClose(screen, editAddTitle))
		return FALSE;

	struct WindowState main;
	if (!snapshot(screen, &main) || !scanRepositories(io, screen, &main) ||
	    !waitForSavedList("\"scanned fixture\"") || !expectTitle(screen, "GameLaunch"))
		return FALSE;
	if (!selectHiddenGenreAlpha(io, screen))
	{
		puts("FAIL: could not select alpha after scanning");
		return FALSE;
	}
	if (!openGameEditProbe(io, screen, 0x17, editInfoTitle, positions) ||
	    !clickGameEditControl(io, screen, positions, GE_CANCEL) ||
	    !waitForGameEditClose(screen, editInfoTitle))
		return FALSE;
	puts("PASS: recorded both hidden-panel choosers before and after the saved edit and scan");
	return snapshot(screen, &main) && pressWindowMenuKey(io, screen, &main, KEY_QUIT) &&
		waitForGameEditClose(screen, "GameLaunch - alpha");
}

static BOOL verifyEditedGameView(struct IOStdReq *io, struct Screen *screen, const char *library)
{
	struct WindowState main;
	struct NativeGeometry geometry;
	if (!snapshot(screen, &main) || !readNativeGeometry(&main, &geometry) || geometry.compact)
	{
		puts("FAIL: the wide genre list was unavailable after editing the game");
		return FALSE;
	}
	WORD y = nativeFirstRowY(&main);
	WORD rowHeight = nativeRowHeight(&main);
	WORD genreX = main.left + geometry.genreX;
	WORD firstGenre = main.top + geometry.genreTop + 2 * main.fontHeight + 4;
	WORD rowX = nativeGameX(&main);
	/* Adventure replaces the last Arcade record. Other follows Adventure. */
	if (!click(io, screen, genreX, firstGenre + 2 * rowHeight) ||
	    !click(io, screen, nativeHeaderX(&main, 78), nativeHeaderY(&main)) ||
	    !click(io, screen, rowX, y) || !waitForGameEditMain(screen, &main, "GameLaunch - beta"))
		return FALSE;
	int positions[GE_COUNT][2];
	if (!openGameEditProbe(io, screen, 0x17, editInfoTitle, positions) ||
	    !replaceGameEditField(io, screen, positions, GE_FIRST, "beta", "renamed") ||
	    !clickGameEditControl(io, screen, positions, GE_SAVE) ||
	    !waitForGameEditClose(screen, editInfoTitle))
		return FALSE;
	if (!captureSmokeList(library, "rename-save", 4))
		return FALSE;
	if (!waitForGameEditMain(screen, &main, "GameLaunch - renamed"))
	{
		puts("FAIL: Game Information did not reselect the edited game under its genre filter");
		return FALSE;
	}
	/* If Genre reset, the added game would now precede beta in Year order. */
	if (!gameEditKey(io, 0x4c, 0) || !expectStableTitle(screen, "GameLaunch - renamed"))
		return FALSE;
	puts("PASS: filtered and sorted edits retained the selected game and its genre filter");
	return TRUE;
}

static BOOL exerciseGameEdit(struct IOStdReq *io, struct Screen *screen, const char *library)
{
	struct WindowState main;
	if (!waitForNativeList(screen, &main) || !waitForGameEditMain(screen, &main, "GameLaunch") ||
	    !selectGameEditFirstRow(io, screen, "GameLaunch - alpha"))
		return FALSE;
	if (!editInfoFixture(io, screen, FALSE) || !waitForGameEditMain(screen, &main, "GameLaunch - alpha") ||
	    !captureSmokeList(library, "info-cancel", 0))
	{
		puts("FAIL: cancelling Game Information changed the title or saved list");
		return FALSE;
	}
	/* The save marker precedes the list rebuild. Hiding alpha clears the title after reattachment. */
	if (!editInfoFixture(io, screen, TRUE) || !captureSmokeList(library, "info-save", 1) ||
	    !waitForGameEditMain(screen, &main, "GameLaunch") ||
	    !selectGameEditFirstRow(io, screen, "GameLaunch - beta"))
	{
		puts("FAIL: saving Game Information didn't apply the title and hidden change");
		return FALSE;
	}
	puts("PASS: Game Information Cancel preserves the entry and Save updates it");
	if (!editPropertiesFixture(io, screen, FALSE) || !captureSmokeList(library, "properties-cancel", 1))
	{
		puts("FAIL: cancelling Game Launch Options changed the saved list");
		return FALSE;
	}
	if (!editPropertiesFixture(io, screen, TRUE) || !captureSmokeList(library, "properties-save", 2))
	{
		puts("FAIL: saving Game Launch Options didn't update the file path");
		return FALSE;
	}
	puts("PASS: Game Launch Options opens ASL and saves the new path on confirmation");
	if (!addGameEditFixture(io, screen, FALSE) || !captureSmokeList(library, "add-cancel", 2))
	{
		puts("FAIL: cancelling Add a Standalone Game changed the saved list");
		return FALSE;
	}
	if (!addGameEditFixture(io, screen, TRUE) || !captureSmokeList(library, "add-save", 3) ||
	    !waitForGameEditMain(screen, &main, "GameLaunch - added"))
	{
		puts("FAIL: Add a Standalone Game didn't save the executable and list the new title");
		return FALSE;
	}
	puts("PASS: Add a Standalone Game opens ASL and saves the title, executable and genre");
	if (!verifyEditedGameView(io, screen, library))
		return FALSE;
	if (!waitForGameEditMain(screen, &main, "GameLaunch - renamed") ||
	    !click(io, screen, main.left + 5, main.top + main.borderTop / 2))
		return FALSE;
	return waitForGameEditClose(screen, NULL);
}

static BOOL waitForOpenURL(int index, const char *expected)
{
	for (int attempt = 0; attempt < 60; attempt++)
	{
		FILE *log = fopen("GameLaunchTest:openurl.log", "r");
		if (log)
		{
			char line[160];
			BOOL read = TRUE;
			for (int i = 0; i <= index; i++)
				if (!fgets(line, sizeof(line), log))
				{
					read = FALSE;
					break;
				}
			fclose(log);
			if (read)
			{
				line[strcspn(line, "\r\n")] = '\0';
				if (!strcmp(line, expected))
					return TRUE;
				printf("FAIL: OpenURL capture got '%s', expected '%s'\n", line, expected);
				return FALSE;
			}
		}
		Delay(5);
	}
	printf("FAIL: OpenURL capture did not receive '%s'\n", expected);
	return FALSE;
}

static BOOL exerciseGameInformation(struct IOStdReq *io, struct Screen *screen, BOOL links)
{
	int controls[GE_COUNT][2];
	if (!links)
	{
		BPTR library = Lock("LIBS:openurl.library", SHARED_LOCK);
		if (library)
		{
			UnLock(library);
			puts("FAIL: LIBS:openurl.library is present in the no-OpenURL scenario");
			return FALSE;
		}
	}
	if (!expectTitle(screen, "GameLaunch"))
		return FALSE;
	Delay(30);
	if (!selectGameEditFirstRow(io, screen, "GameLaunch - alpha") ||
	    !openGameEditProbe(io, screen, 0x17, editInfoTitle, controls))
		return FALSE;
	FILE *file = fopen("GameLaunchTest:game-information.txt", "r");
	if (!file)
		return FALSE;
	const char *expected[] = { "1 1992\n", "1 Fixture Publisher\n", "1 AGA\n", "1 2\n", "1 4\n" };
	char value[80] = "";
	for (unsigned i = 0; i < sizeof(expected) / sizeof(expected[0]); i++)
		if (!fgets(value, sizeof(value), file) || strcmp(value, expected[i]))
		{
			printf("FAIL: read-only information row %u got %s, expected %s", i, value, expected[i]);
			fclose(file);
			return FALSE;
		}
	int buttons[3][2];
	for (int i = 0; links && i < 3; i++)
		if (fscanf(file, "%d %d", &buttons[i][0], &buttons[i][1]) != 2)
		{
			puts("FAIL: OpenURL link buttons were unavailable");
			fclose(file);
			return FALSE;
		}
	/* Without OpenURL the observer records no link buttons after the five fields. */
	int next;
	while ((next = fgetc(file)) == '\n' || next == ' ')
		;
	BOOL extra = next != EOF;
	fclose(file);
	if (extra)
	{
		puts(links ? "FAIL: Information recorded more than three link buttons" :
			"FAIL: Information showed link buttons without OpenURL");
		return FALSE;
	}
	puts("PASS: Information displayed the expected five read-only fields");
	const char *urls[] = {
		"https://www.lemonamiga.com/games/details.php?id=101",
		"https://amiga.abime.net/games/view/game/id/202",
		"https://www.pouet.net/prod.php?which=303"
	};
	for (int i = 0; links && i < 3; i++)
		if (!click(io, screen, buttons[i][0], buttons[i][1]) || !waitForOpenURL(i, urls[i]))
			return FALSE;
	puts(links ? "PASS: the local OpenURL receiver observed all three information links" :
		"PASS: Information omitted all three link buttons without OpenURL");
	/* The parent is reactivated after the dialog closes. Quit only once it accepts input, then
	 * confirm that the app exited. */
	struct WindowState main;
	return clickGameEditControl(io, screen, controls, GE_CANCEL) &&
		waitForGameEditClose(screen, editInfoTitle) &&
		waitForGameEditMain(screen, &main, "GameLaunch - alpha") && pressMenuKey(io, 0x10) &&
		waitForGameEditClose(screen, NULL);
}

static BOOL checkRealIconEditor(BOOL edited)
{
	FILE *file = fopen("GameLaunchTest:real-icon-tooltypes.txt", "r");
	if (!file)
		return FALSE;
	char text[800];
	size_t size = fread(text, 1, sizeof(text) - 1, file);
	BOOL complete = fgetc(file) == EOF && !ferror(file);
	fclose(file);
	text[size] = '\0';
	if (!complete || !strstr(text, "SLAVE=Sqrxz.Slave") || !strstr(text, "PRELOAD") ||
	    strstr(text, "IM1=") || strstr(text, "IM2=") || (!!strstr(text, "CUSTOM1=7") != edited))
	{
		puts("FAIL: the real Sqrxz icon did not expose only its editable tooltypes");
		return FALSE;
	}
	return TRUE;
}

static BOOL captureCancelledIcon(void)
{
	FILE *icon = fopen("GameLaunchTest:Sqrxz/Sqrxz.info", "rb");
	if (!icon)
		return FALSE;
	FILE *copy = fopen("GameLaunchTest:Sqrxz-after-cancel.info", "wb");
	BOOL success = copy != NULL;
	if (copy)
	{
		unsigned char bytes[512];
		size_t count;
		while ((count = fread(bytes, 1, sizeof(bytes), icon)) != 0)
		{
			if (fwrite(bytes, 1, count, copy) != count)
			{
				success = FALSE;
				break;
			}
		}
		if (fclose(copy))
			success = FALSE;
	}
	if (ferror(icon))
		success = FALSE;
	if (fclose(icon))
		success = FALSE;
	return success;
}

static BOOL exerciseRealIcon(struct IOStdReq *io, struct Screen *screen)
{
	int controls[GE_COUNT][2];
	if (!expectTitle(screen, "GameLaunch"))
		return FALSE;
	Delay(30);
	if (!selectGameEditFirstRow(io, screen, "GameLaunch - Sqrxz") ||
	    !openGameEditProbe(io, screen, 0x19, editPropertiesTitle, controls) ||
	    !checkRealIconEditor(FALSE) || !clickGameEditControl(io, screen, controls, GE_CANCEL) ||
	    !waitForGameEditClose(screen, editPropertiesTitle) || !captureCancelledIcon())
		return FALSE;
	puts("PASS: Properties loaded Sqrxz's editable tooltypes and captured the icon after Cancel");
	if (!openGameEditProbe(io, screen, 0x19, editPropertiesTitle, controls) ||
	    !clickGameEditControl(io, screen, controls, GE_SECOND))
		return FALSE;
	/* Move to the beginning of the editable text before inserting a line. */
	for (int i = 0; i < 32; i++)
		if (!gameEditKey(io, 0x4f, 0))
			return FALSE;
	if (!typeGameEditText(io, "CUSTOM1=7") || !gameEditKey(io, 0x44, 0) ||
	    !clickGameEditControl(io, screen, controls, GE_SAVE) ||
	    !waitForGameEditClose(screen, editPropertiesTitle))
		return FALSE;
	remove("GameLaunchTest:real-icon-tooltypes.txt");
	if (!openGameEditProbe(io, screen, 0x19, editPropertiesTitle, controls) ||
	    !checkRealIconEditor(TRUE) || !clickGameEditControl(io, screen, controls, GE_CANCEL) ||
	    !waitForGameEditClose(screen, editPropertiesTitle))
		return FALSE;
	puts("PASS: reopening Properties showed the saved tooltype and hid the NewIcons payloads");
	struct WindowState state;
	return snapshot(screen, &state) && pressWindowMenuKey(io, screen, &state, KEY_QUIT) &&
		waitForGameEditClose(screen, "GameLaunch - Sqrxz");
}

#endif
