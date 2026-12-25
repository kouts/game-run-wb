/* Test-only geometry observer and real input for the native game dialogs. */

static const char editValuesFile[] = "LauncherTest:game-edit-values.txt";

static BOOL captureGameEditForm(const char *filename, const char *title)
{
	char command[220];
	snprintf(command, sizeof(command),
		"LauncherTest:snapshot-frame LauncherTest:%s.ppm ACTIVE \"%s\" "
		">LauncherTest:%s.log", filename, title, filename);
	if (SystemTagList(command, NULL) != 0)
	{
		printf("FAIL: could not capture %s form\n", title);
		return FALSE;
	}
	return TRUE;
}

#if defined(SMOKE_GAME_EDIT_GEOMETRY)

/* Include after the EDIT_* action enum in the disposable build. */
static Object *gameEditButtons[32];
static ULONG gameEditGenreSelection;

static Object *rememberGameEditButton(Object *object, ULONG id)
{
	if (id < 32)
		gameEditButtons[id] = object;
	return object;
}

#undef Button
#define Button(text, id) rememberGameEditButton( \
	ButtonObject, GA_Text, text, GA_ID, id, GA_RelVerify, TRUE, End, id)
#define newNativeButton(text, id) rememberGameEditButton(newNativeButton(text, id), id)
#define newCatalogButton(label, id) rememberGameEditButton(newCatalogButton(label, id), id)

static void recordGameEditGeometry(struct Window *window, Object *const *controls, size_t count)
{
	FILE *file = fopen("LauncherTest:game-edit-controls.txt", "w");
	if (!file)
		return;
	FILE *values = fopen(editValuesFile, "w");
	for (size_t i = 0; i < count; i++)
	{
		struct Gadget *gadget = (struct Gadget *)controls[i];
		if (!gadget)
			break;
		int targetX = gadget->Width / 2;
		fprintf(file, "%d %d\n", window->LeftEdge + gadget->LeftEdge + targetX,
			window->TopEdge + gadget->TopEdge + gadget->Height / 2);
		ULONG id = 0, text = 0, selected = 0;
		if (values && GetAttr(GA_ID, controls[i], &id) &&
		    (id == EDIT_PATH || (id >= EDIT_TITLE && id <= EDIT_CHIPSET) || id == 13))
		{
			if (id == EDIT_INFO_GENRE)
				fprintf(values, "%lu\t%lu\n", id, gameEditGenreSelection);
			else if (GetAttr(CHOOSER_Selected, controls[i], &selected))
				fprintf(values, "%lu\t%lu\n", id, selected);
			else if (GetAttr(STRINGA_TextVal, controls[i], &text))
				fprintf(values, "%lu\t%s\n", id, text ? (const char *)text : "");
		}
	}
	fclose(file);
	if (values)
		fclose(values);
}

static const char *recordGameEditAlert(const char *message)
{
	FILE *file = fopen(editValuesFile, "w");
	if (file)
	{
		fprintf(file, "alert\t%s\n", message);
		fclose(file);
	}
	return message;
}

#define showNativeMessage(window, title, message) \
	showNativeMessage(window, title, recordGameEditAlert(message))

static const char *recordGameEditTitleLabel(const char *label)
{
	FILE *file = fopen("LauncherTest:game-info-title-label.txt", "w");
	if (file)
	{
		fputs(label ? label : "", file);
		fclose(file);
	}
	return label;
}

static void recordEditorGenres(struct Window *window, Object *chooser, const struct GenreChoices *choices)
{
	FILE *file = fopen("LauncherTest:editor-genres.tsv", "a");
	if (!file)
		return;
	ULONG selected = ~0UL;
	if (!GetAttr(CHOOSER_Selected, chooser, &selected))
		selected = choices->selected;
	fprintf(file, "%s\t%lu", window->Title, selected);
	for (size_t i = 0; i < choices->count; i++)
		fprintf(file, "\t%s", choices->labels[i]);
	fputc('\n', file);
	fclose(file);
}

static void recordGenrePicker(struct Window *window, Object *browser, const struct GenreChoices *choices,
	Object *const *buttons)
{
	FILE *file = fopen("LauncherTest:genre-picker.txt", "w");
	if (!file)
		return;
	struct Gadget *gadget = (struct Gadget *)browser;
	ULONG selected = ~0UL, top = ~0UL, visible = ~0UL, total = ~0UL;
	GetAttr(LISTBROWSER_Selected, browser, &selected);
	GetAttr(LISTBROWSER_VPropTop, browser, &top);
	GetAttr(LISTBROWSER_VPropVisible, browser, &visible);
	GetAttr(LISTBROWSER_VPropTotal, browser, &total);
	fprintf(file, "%d %d %d %d %d %d %d %d %lu %lu %lu %lu %lu\n",
		window->LeftEdge, window->TopEdge, window->Width, window->Height,
		gadget->LeftEdge, gadget->TopEdge, gadget->Width, gadget->Height,
		selected, top, visible, total, (ULONG)choices->count);
	for (size_t i = 0; i < choices->count; i++)
		fprintf(file, "%s\n", choices->labels[i]);
	for (size_t i = 0; buttons && i < 2; i++)
	{
		gadget = (struct Gadget *)buttons[i];
		fprintf(file, "button %d %d\n", window->LeftEdge + gadget->LeftEdge + gadget->Width / 2,
			window->TopEdge + gadget->TopEdge + gadget->Height / 2);
	}
	fclose(file);
}

static void recordIconTooltypes(struct Window *window, Object *editor)
{
	if (!editor)
		return;
	char *text = (char *)DoGadgetMethod((struct Gadget *)editor, window, NULL, GM_TEXTEDITOR_ExportText, NULL);
	if (!text)
		return;
	FILE *file = fopen("LauncherTest:real-icon-tooltypes.txt", "w");
	if (file)
	{
		fputs(text, file);
		fclose(file);
	}
	FreeVec(text);
}

#else

enum { GE_FIRST, GE_SECOND, GE_THIRD, GE_FOURTH, GE_SAVE, GE_CANCEL, GE_COUNT };
enum { GE_INFO_TITLE, GE_INFO_GENRE, GE_INFO_PUBLISHER, GE_INFO_DEVELOPER,
	GE_INFO_YEAR, GE_INFO_PLAYERS, GE_INFO_CHIPSET, GE_INFO_SAVE, GE_INFO_CANCEL, GE_INFO_COUNT };
#define EDITED_INFO_TITLE "edited\";title"
static const char editInfoTitle[] = "Game Information";
static const char editPropertiesTitle[] = "Game Launch Options";
static const char editAddTitle[] = "Add Game";
static const char editGeometryFile[] = "LauncherTest:game-edit-controls.txt";
static const char editOldPath[] = "LauncherTest:edits/old.slave";
static const char editNewPath[] = "LauncherTest:edits/new.slave";
static const char editAddedPath[] = "LauncherTest:edits/extra";
static BOOL waitForGameEditWindow(struct Screen *screen, const char *title, struct WindowState *dialog);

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
		else if (ch == '_')
		{
			key = 0x0b;
			qualifier = IEQUALIFIER_LSHIFT;
		}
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
		puts("FAIL: the launcher parent window was unavailable");
	else
		printf("FAIL: expected input-ready '%s', got '%s' (active %d, requester %d, IDCMP 0x%lx)\n",
			expected ? expected : APP_DISPLAY_NAME " parent", main->title, main->active,
			main->requesting, (unsigned long)main->inputEvents);
	return FALSE;
}

static BOOL openGameEditProbeCount(struct IOStdReq *io, struct Screen *screen, UWORD menuKey,
	const char *title, int positions[][2], int count)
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
		BOOL ready = snapshotWindow(screen, &dialog, title) && windowAcceptsInput(&dialog);
		if (ready)
		{
			FILE *file = fopen(editGeometryFile, "r");
			if (file)
			{
				int points = 0;
				while (points < count && fscanf(file, "%d %d", &positions[points][0], &positions[points][1]) == 2)
					points++;
				fclose(file);
				if (points == count)
				{
					for (int i = 0; i < count; i++)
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

static BOOL openGameEditProbe(struct IOStdReq *io, struct Screen *screen, UWORD menuKey,
	const char *title, int positions[GE_COUNT][2])
{
	return openGameEditProbeCount(io, screen, menuKey, title, positions, GE_COUNT);
}

static BOOL openGameInformationProbeNamed(struct IOStdReq *io, struct Screen *screen, const char *title,
	int positions[GE_INFO_COUNT][2])
{
	remove(editValuesFile);
	return openGameEditProbeCount(io, screen, 0x17, title, positions, GE_INFO_COUNT);
}

static BOOL openGameInformationProbe(struct IOStdReq *io, struct Screen *screen,
	int positions[GE_INFO_COUNT][2])
{
	return openGameInformationProbeNamed(io, screen, editInfoTitle, positions);
}

static BOOL expectGameInformationValues(const char *const expected[7])
{
	static const ULONG ids[] = { 6, 7, 8, 13, 9, 10, 11 };
	FILE *file = fopen(editValuesFile, "r");
	if (!file)
		return FALSE;
	char line[160], value[112];
	for (unsigned i = 0; i < 7; i++)
	{
		if (!fgets(line, sizeof(line), file))
		{
			fclose(file);
			return FALSE;
		}
		char *tab = strchr(line, '\t');
		if (!tab)
		{
			fclose(file);
			return FALSE;
		}
		*tab++ = '\0';
		unsigned long id = strtoul(line, NULL, 10);
		tab[strcspn(tab, "\r\n")] = '\0';
		snprintf(value, sizeof(value), "%s", tab);
		if (id != ids[i] || strcmp(value, expected[i]))
		{
			printf("FAIL: editor field %u did not reopen with '%s'\n", i, expected[i]);
			fclose(file);
			return FALSE;
		}
	}
	BOOL complete = fgetc(file) == EOF;
	fclose(file);
	return complete;
}

static BOOL expectInstanceTitleLabel(void)
{
#ifdef SMOKE_EXPECT_FRENCH_EDITOR_TITLE_LABEL
	FILE *file = fopen("LauncherTest:game-info-title-label.txt", "r");
	char label[64] = "";
	BOOL matched = file && fgets(label, sizeof(label), file) && !strcmp(label, "Titre :");
	if (file)
		fclose(file);
	if (!matched)
		printf("FAIL: translated Edit Information Title label was '%s'\n", label);
	return matched;
#else
	return TRUE;
#endif
}

static BOOL clickGameEditControl(struct IOStdReq *io, struct Screen *screen, int positions[][2], int control)
{
	return click(io, screen, positions[control][0], positions[control][1]);
}

static BOOL replaceGameEditField(struct IOStdReq *io, struct Screen *screen,
	int positions[][2], int control, const char *before, const char *after)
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

static BOOL chooseGameInfoOption(struct IOStdReq *io, struct Screen *screen,
	int positions[][2], int control, ULONG previous, ULONG next)
{
	struct WindowState editor;
	if (!snapshotWindow(screen, &editor, editInfoTitle) || !windowAcceptsInput(&editor))
		return FALSE;
	if (previous == next)
		return TRUE;
	struct Window *known[32];
	int count = listScreenWindows(screen, known, 32);
	WORD x = positions[control][0], y = positions[control][1];
	if (!movePointer(io, screen, x, y) || !press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, FALSE))
		return FALSE;
	struct IBox popup;
	for (int attempt = 0; attempt < 25; attempt++)
	{
		if (findPopupWindow(screen, known, count, &popup))
		{
			/* PAL can move the whole list away from the editor control to keep it on screen. */
			ULONG labels = control == GE_INFO_PLAYERS ? 13 + (previous == 13) : 4 + (previous == 4);
			BOOL reached = positionPointer(io, screen, popup.Left + popup.Width / 2,
				popup.Top + popup.Height * (2 * next + 1) / (2 * labels), IEQUALIFIER_LEFTBUTTON);
			Delay(5);
			return press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE) && reached;
		}
		Delay(2);
	}
	if (!press(io, IECLASS_RAWMOUSE, IECODE_LBUTTON, TRUE))
		return FALSE;
	WORD rowHeight = editor.fontHeight + 3;
	while (previous != next)
	{
		ULONG step = next < previous ? previous - 1 : previous + 1;
		if (!choosePopup(io, screen, positions[control][0], positions[control][1],
			rowHeight, previous, step))
			return FALSE;
		previous = step;
	}
	return TRUE;
}

static BOOL chooseNestedGenre(struct IOStdReq *io, struct Screen *screen, int positions[][2], int control,
	ULONG index, BOOL accept)
{
	struct WindowState picker;
	if (!clickGameEditControl(io, screen, positions, control))
		return FALSE;
	BOOL ready = FALSE;
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		if (snapshotWindow(screen, &picker, "Genre") && windowAcceptsInput(&picker))
		{
			ready = TRUE;
			break;
		}
		Delay(GAME_EDIT_POLL_TICKS);
	}
	if (!ready)
		return FALSE;
	if (index == 144)
	{
		if (!gameEditKey(io, 0x71, 0))
			return FALSE;
	}
	else
	{
		if (!gameEditKey(io, 0x70, 0))
			return FALSE;
		for (ULONG row = 0; row < index; row++)
			if (!gameEditKey(io, 0x4d, 0))
				return FALSE;
	}
	if (!gameEditKey(io, accept ? KEY_RETURN : 0x45, 0))
		return FALSE;
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		if (!snapshotWindow(screen, &picker, "Genre"))
		{
			Delay(2);
			return TRUE;
		}
		Delay(GAME_EDIT_POLL_TICKS);
	}
	puts("FAIL: Genre picker stayed open after its keyboard action");
	return FALSE;
}

static BOOL cancelNestedGenre(struct IOStdReq *io, struct Screen *screen, int positions[][2], int control,
	const char *editorTitle)
{
	struct WindowState picker;
	if (!clickGameEditControl(io, screen, positions, control))
		return FALSE;
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		if (snapshotWindow(screen, &picker, "Genre") && windowAcceptsInput(&picker))
			return gameEditKey(io, 0x45, 0) && waitForGameEditWindow(screen, editorTitle, &picker);
		Delay(GAME_EDIT_POLL_TICKS);
	}
	return FALSE;
}

static BOOL chooseGameInfoValues(struct IOStdReq *io, struct Screen *screen,
	int positions[][2], BOOL save)
{
	/* Walk through the long list so the 29-byte label is rendered, then save at its end. */
	ULONG genre = save ? 143 : 11;
	return chooseNestedGenre(io, screen, positions, GE_INFO_GENRE, genre, TRUE) &&
		chooseGameInfoOption(io, screen, positions, GE_INFO_PLAYERS, 13, save ? 3 : 0) &&
		chooseGameInfoOption(io, screen, positions, GE_INFO_CHIPSET, 4, save ? 3 : 0);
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
	printf("FAIL: %s stayed open\n", title ? title : "the launcher parent");
	return FALSE;
}

static BOOL launchAddedExecutable(struct IOStdReq *io, struct Screen *screen)
{
	remove("LauncherTest:edits/played.marker");
	struct WindowState main;
	if (!waitForGameEditMain(screen, &main, APP_DISPLAY_NAME " - added") ||
	    !pickMenuItemAt(io, screen, "Game", 0, "Play", 0))
		return FALSE;
	for (int attempt = 0; attempt < 100; attempt++)
	{
		FILE *marker = fopen("LauncherTest:edits/played.marker", "r");
		if (marker)
		{
			char value[16];
			BOOL played = fgets(value, sizeof(value), marker) && !strcmp(value, "played\n");
			fclose(marker);
			if (played)
				return waitForGameEditMain(screen, &main, APP_DISPLAY_NAME " - added");
			return FALSE;
		}
		Delay(5);
	}
	puts("FAIL: the manually added executable did not write its play marker");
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

static BOOL dismissGameEditWarning(struct IOStdReq *io, struct Screen *screen)
{
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		struct WindowState alert;
		if (snapshotWindow(screen, &alert, APP_DISPLAY_NAME) && alert.active && windowAcceptsInput(&alert))
		{
			if (!click(io, screen, alert.left + alert.width / 2,
			    alert.top + alert.height - alert.borderBottom - 8))
				return FALSE;
			struct WindowState editor;
			for (int retry = 0; retry < GAME_EDIT_POLL_ATTEMPTS; retry++)
			{
				if (snapshotWindow(screen, &editor, editInfoTitle) && windowAcceptsInput(&editor))
					return TRUE;
				Delay(GAME_EDIT_POLL_TICKS);
			}
			return FALSE;
		}
		Delay(GAME_EDIT_POLL_TICKS);
	}
	puts("FAIL: protected Edit Information save did not show its result");
	return FALSE;
}

static BOOL editInfoFixture(struct IOStdReq *io, struct Screen *screen, BOOL save, BOOL protectedAttempt)
{
	int positions[GE_INFO_COUNT][2];
	static const char *const initial[] = { "alpha", "144", "Fixture Publisher", "", "1992", "13", "4" };
	if (!openGameInformationProbe(io, screen, positions) ||
	    !expectGameInformationValues(initial) ||
	    !captureGameEditForm("game-information", editInfoTitle) ||
	    !chooseGameInfoValues(io, screen, positions, save) ||
	    !replaceGameEditField(io, screen, positions, GE_INFO_TITLE, "alpha", save ? EDITED_INFO_TITLE : "draft") ||
	    !replaceGameEditField(io, screen, positions, GE_INFO_PUBLISHER, "Fixture Publisher", "Updated Studio") ||
	    !replaceGameEditField(io, screen, positions, GE_INFO_DEVELOPER, "", save ? "Fixture Developer" : "Draft Developer") ||
	    !replaceGameEditField(io, screen, positions, GE_INFO_YEAR, "1992", "1995") ||
	    !clickGameEditControl(io, screen, positions, save ? GE_INFO_SAVE : GE_INFO_CANCEL))
		return FALSE;
	if (protectedAttempt)
		return dismissGameEditWarning(io, screen) &&
			clickGameEditControl(io, screen, positions, GE_INFO_CANCEL) &&
			waitForGameEditClose(screen, editInfoTitle);
	if (!waitForGameEditClose(screen, editInfoTitle))
		return FALSE;
	if (!save)
		return TRUE;
	/* Favourite and Hidden are Game menu quick edits of the same highlighted row. Each saves at once.
	 * Add to Favourites keeps the row in All Games, then Hide Game takes it out of the view. */
	struct WindowState main;
	return waitForGameEditMain(screen, &main, APP_DISPLAY_NAME " - " EDITED_INFO_TITLE) &&
		pressWindowMenuKey(io, screen, &main, GL_KEY_FAVOURITE) && captureSmokeList("info-favourite", 2) &&
		expectTitle(screen, APP_DISPLAY_NAME " - " EDITED_INFO_TITLE) &&
		snapshot(screen, &main) && pressWindowMenuKey(io, screen, &main, GL_KEY_HIDE_GAME);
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
	snprintf(command, sizeof(command), "LauncherTest:snapshot-frame LauncherTest:%s.ppm ACTIVE "
		"\"Choose a Game File\" >LauncherTest:%s.log", capture, capture);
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
	    !captureGameEditForm("launch-options-tooltypes", editPropertiesTitle) ||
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

static BOOL expectGameEditRecord(const char *expected)
{
	for (int attempt = 0; attempt < GAME_EDIT_POLL_ATTEMPTS; attempt++)
	{
		FILE *file = fopen(editValuesFile, "r");
		if (file)
		{
			char actual[64];
			BOOL read = fgets(actual, sizeof(actual), file) && strchr(actual, '\n');
			fclose(file);
			if (read)
				return !strcmp(actual, expected);
		}
		Delay(GAME_EDIT_POLL_TICKS);
	}
	return FALSE;
}

static BOOL expectOptionsRejection(struct IOStdReq *io, struct Screen *screen, int positions[GE_COUNT][2],
	const char *alert, const char *capture)
{
	remove(editValuesFile);
	struct WindowState state;
	return clickGameEditControl(io, screen, positions, GE_SAVE) &&
		waitForGameEditWindow(screen, APP_DISPLAY_NAME, &state) &&
		expectGameEditRecord(alert) &&
		(!capture || captureGameEditForm(capture, APP_DISPLAY_NAME)) &&
		click(io, screen, state.left + state.width / 2,
			state.top + state.height - state.borderBottom - 8) &&
		waitForGameEditWindow(screen, editPropertiesTitle, &state);
}

static BOOL rejectLaunchPath(struct IOStdReq *io, struct Screen *screen, int positions[GE_COUNT][2],
	const char *current, const char *collision, const char *capture)
{
	return replaceGameEditField(io, screen, positions, GE_FIRST, current, collision) &&
		expectOptionsRejection(io, screen, positions, "alert\tThis file is already in your library.\n", capture);
}

static BOOL launchCollisionAliasMatches(const char *alias)
{
	BPTR exact = Lock(editNewPath, ACCESS_READ), alternate = Lock(alias, ACCESS_READ);
	char direct[256], resolved[256];
	BOOL matches = exact && alternate && NameFromLock(exact, direct, sizeof(direct)) &&
		NameFromLock(alternate, resolved, sizeof(resolved)) &&
		!strcmp(direct, editNewPath) && !strcmp(resolved, direct);
	if (alternate)
		UnLock(alternate);
	if (exact)
		UnLock(exact);
	return matches;
}

static BOOL checkLaunchPathCollision(struct IOStdReq *io, struct Screen *screen)
{
	static const char assign[] = "GameEditCollision";
	static const char alias[] = "GameEditCollision:new.slave";
	BPTR drawer = Lock("LauncherTest:edits", ACCESS_READ);
	if (!drawer || !AssignLock(assign, drawer))
	{
		if (drawer)
			UnLock(drawer);
		puts("FAIL: could not assign the launch path collision fixture drawer");
		return FALSE;
	}
	int positions[GE_COUNT][2];
	BOOL retained = launchCollisionAliasMatches(alias) &&
		openGameEditProbe(io, screen, 0x19, editPropertiesTitle, positions) &&
		rejectLaunchPath(io, screen, positions, editAddedPath, editNewPath, "launch-collision-exact") &&
		rejectLaunchPath(io, screen, positions, editNewPath, alias, "launch-collision-alias") &&
		clickGameEditControl(io, screen, positions, GE_CANCEL) &&
		waitForGameEditClose(screen, editPropertiesTitle);
	if (!AssignLock(assign, 0) || !retained)
	{
		puts("FAIL: Launch Options did not reject both spellings of the scanned game's file");
		return FALSE;
	}

	remove(editValuesFile);
	char expected[64];
	snprintf(expected, sizeof(expected), "4\t%s\n", editAddedPath);
	if (!openGameEditProbe(io, screen, 0x19, editPropertiesTitle, positions) ||
	    !expectGameEditRecord(expected) ||
	    !clickGameEditControl(io, screen, positions, GE_CANCEL) ||
	    !waitForGameEditClose(screen, editPropertiesTitle) ||
	    !captureSmokeList("properties-collision", 5))
	{
		puts("FAIL: could not verify the retained standalone launch path after a rejected save");
		return FALSE;
	}
	puts("PASS: Launch Options rejected exact and assign-spelled duplicates and retained the standalone path");
	return TRUE;
}

static BOOL addGameEditFixture(struct IOStdReq *io, struct Screen *screen, BOOL save)
{
	int positions[GE_COUNT][2];
	if (!openGameEditProbe(io, screen, 0x20, editAddTitle, positions) ||
	    !captureGameEditForm("add-game-form", editAddTitle) ||
	    (!save && !cancelNestedGenre(io, screen, positions, GE_FOURTH, editAddTitle)) ||
	    !replaceGameEditField(io, screen, positions, GE_FIRST, "", "added") ||
	    !replaceGameEditField(io, screen, positions, GE_SECOND, "", editAddedPath) ||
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
			!strcmp(active->Title, APP_DISPLAY_NAME);
		UnlockIBase(lock);
		if (ready)
			return gameEditKey(io, 0x4d, 0) && expectTitle(screen, APP_DISPLAY_NAME " - alpha");
		Delay(4);
	}
	puts("FAIL: the launcher parent did not become active with its requester released");
	return FALSE;
}

static BOOL exerciseHiddenGenres(struct IOStdReq *io, struct Screen *screen)
{
	int positions[GE_COUNT][2];
	if (!expectTitle(screen, APP_DISPLAY_NAME) ||
	    !openGameEditProbe(io, screen, 0x20, editAddTitle, positions) ||
	    !clickGameEditControl(io, screen, positions, GE_CANCEL) ||
	    !waitForGameEditClose(screen, editAddTitle))
		return FALSE;
	if (!selectHiddenGenreAlpha(io, screen))
	{
		puts("FAIL: could not select alpha after cancelling Add Standalone Game");
		return FALSE;
	}
	int infoPositions[GE_INFO_COUNT][2];
	if (!openGameInformationProbe(io, screen, infoPositions) ||
	    !chooseNestedGenre(io, screen, infoPositions, GE_INFO_GENRE, 1, TRUE))
		return FALSE;
	FILE *genres = fopen("LauncherTest:genre-suggestions.txt", "a");
	if (!genres)
		return FALSE;
	BOOL written = fputs("Fresh File\n", genres) >= 0;
	if (fclose(genres) || !written ||
	    !clickGameEditControl(io, screen, infoPositions, GE_INFO_SAVE) || !waitForGameEditClose(screen, editInfoTitle) ||
	    !waitForSavedGenre("LauncherTest:edits/focus.slave", "Strategy") ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - alpha") ||
	    !openGameEditProbe(io, screen, 0x20, editAddTitle, positions) ||
	    !clickGameEditControl(io, screen, positions, GE_CANCEL) ||
	    !waitForGameEditClose(screen, editAddTitle))
		return FALSE;

	struct WindowState main;
	if (!snapshot(screen, &main) || !scanRepositoriesExpectSuccess(io, screen, &main) ||
	    !waitForSavedList("LauncherTest:scanned fixture/Game.slave") ||
	    !expectTitle(screen, APP_DISPLAY_NAME))
		return FALSE;
	if (!selectHiddenGenreAlpha(io, screen))
	{
		puts("FAIL: could not select alpha after scanning");
		return FALSE;
	}
	if (!openGameInformationProbe(io, screen, infoPositions) ||
	    !clickGameEditControl(io, screen, infoPositions, GE_INFO_CANCEL) ||
	    !waitForGameEditClose(screen, editInfoTitle))
		return FALSE;
	puts("PASS: recorded both hidden-panel choosers before and after the saved edit and scan");
	return snapshot(screen, &main) && pressWindowMenuKey(io, screen, &main, KEY_QUIT) &&
		waitForGameEditClose(screen, APP_DISPLAY_NAME " - alpha");
}

static BOOL chooseGenre(struct IOStdReq *io, struct Screen *screen,
	const struct WindowState *window, ULONG previous, ULONG next);

static BOOL verifyEditedGameView(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState main;
	/* Adventure replaces the last Arcade record. Other follows Adventure. */
	if (!snapshot(screen, &main) || !chooseGenre(io, screen, &main, 0, 2) ||
	    !click(io, screen, nativeHeaderX(&main, 78), nativeHeaderY(&main)) ||
	    !click(io, screen, nativeGameX(&main), nativeFirstRowY(&main)) ||
	    !waitForGameEditMain(screen, &main, APP_DISPLAY_NAME " - beta"))
		return FALSE;
	int positions[GE_COUNT][2];
	int infoPositions[GE_INFO_COUNT][2];
	if (!openGameInformationProbe(io, screen, infoPositions) ||
	    !replaceGameEditField(io, screen, infoPositions, GE_INFO_TITLE, "beta", "renamed") ||
	    !clickGameEditControl(io, screen, infoPositions, GE_INFO_SAVE) ||
	    !waitForGameEditClose(screen, editInfoTitle))
		return FALSE;
	if (!captureSmokeList("rename-save", 8))
		return FALSE;
	if (!waitForGameEditMain(screen, &main, APP_DISPLAY_NAME " - renamed"))
	{
		puts("FAIL: Game Information did not reselect the edited game under its genre filter");
		return FALSE;
	}
	/* If Genre reset, the added game would now precede beta in Year order. */
	if (!gameEditKey(io, 0x4c, 0) || !expectStableTitle(screen, APP_DISPLAY_NAME " - renamed"))
		return FALSE;
	puts("PASS: filtered and sorted edits retained the selected game and its genre filter");
	return TRUE;
}

static BOOL startTooltypeLine(struct IOStdReq *io, struct Screen *screen, int controls[GE_COUNT][2])
{
	if (!clickGameEditControl(io, screen, controls, GE_SECOND))
		return FALSE;
	/* Move to the beginning of the editable text before inserting a line. */
	for (int i = 0; i < 32; i++)
		if (!gameEditKey(io, 0x4f, 0))
			return FALSE;
	return TRUE;
}

static BOOL editTiedIcon(struct IOStdReq *io, struct Screen *screen, int controls[GE_COUNT][2])
{
	remove(editValuesFile);
	return openGameEditProbe(io, screen, 0x19, editPropertiesTitle, controls) &&
		expectGameEditRecord("4\tLauncherTest:edits/tied.slave\n") && startTooltypeLine(io, screen, controls);
}

static BOOL saveTiedIcon(struct IOStdReq *io, struct Screen *screen, BOOL recent)
{
	int controls[GE_COUNT][2];
	struct WindowState main;
	/* A rejected edit must leave the previous icon and saved list intact. */
	if (recent && (!editTiedIcon(io, screen, controls) || !typeGameEditText(io, "IM1=X") ||
	    !expectOptionsRejection(io, screen, controls,
		"alert\tRemove reserved image tooltypes from your edits.\n", NULL) ||
	    !clickGameEditControl(io, screen, controls, GE_CANCEL) ||
	    !waitForGameEditClose(screen, editPropertiesTitle) ||
	    !waitForGameEditMain(screen, &main, APP_DISPLAY_NAME " - tied") ||
	    !captureSmokeList("reserved-cancel", 6) ||
	    SystemTagList("LauncherTest:game-edit-fixture VERIFY-TIED", NULL) != 0))
		return FALSE;
	if (!editTiedIcon(io, screen, controls) ||
	    !typeGameEditText(io, recent ? "CUSTOM3=9" : "CUSTOM2=8") ||
	    (recent && !gameEditKey(io, KEY_RETURN, 0)) ||
	    !clickGameEditControl(io, screen, controls, GE_SAVE) ||
	    !waitForGameEditClose(screen, editPropertiesTitle) ||
	    !captureSmokeList(recent ? "recent-icon" : "tied-icon", recent ? 7 : 6) ||
	    !waitForGameEditMain(screen, &main, APP_DISPLAY_NAME " - tied"))
		return FALSE;
	return SystemTagList(recent ? "LauncherTest:game-edit-fixture VERIFY-RECENT" :
		"LauncherTest:game-edit-fixture VERIFY-TIED", NULL) == 0;
}

static BOOL exerciseIconSaves(struct IOStdReq *io, struct Screen *screen, struct WindowState *main)
{
	/* From added, Right jumps to the first game of each following initial. */
	WORD title = nativeHeaderX(main, 20), year = nativeHeaderX(main, 78), y = nativeHeaderY(main);
	if (!gameEditKey(io, 0x4e, 0) || !expectTitle(screen, APP_DISPLAY_NAME " - beta") ||
	    !gameEditKey(io, 0x4e, 0) || !expectTitle(screen, APP_DISPLAY_NAME " - scroll 00") ||
	    !gameEditKey(io, 0x4e, 0) || !expectTitle(screen, APP_DISPLAY_NAME " - tied") ||
	    !clickListHeader(io, screen, title, y) || !saveTiedIcon(io, screen, FALSE) ||
	    !gameEditKey(io, 0x4c, 0) || !expectTitle(screen, APP_DISPLAY_NAME " - scroll 39"))
	{
		puts("FAIL: scrolled tooltype Save or subsequent Up selected the wrong game");
		return FALSE;
	}
	/* Year reverses the two tied paths. Forward Title keeps that tie until All is rebuilt. */
	if (!clickListHeader(io, screen, year, y) || !clickListHeader(io, screen, title, y) ||
	    !chooseGroup(io, screen, main, GROUP_ALL, GROUP_RECENTLY_PLAYED) ||
	    !expectTitle(screen, APP_DISPLAY_NAME) ||
	    !selectGameEditFirstRow(io, screen, APP_DISPLAY_NAME " - added") ||
	    !chooseGroup(io, screen, main, GROUP_RECENTLY_PLAYED, GROUP_ALL) ||
	    !expectTitle(screen, APP_DISPLAY_NAME) ||
	    !selectGameEditFirstRow(io, screen, APP_DISPLAY_NAME " - added") ||
	    !chooseGroup(io, screen, main, GROUP_ALL, GROUP_RECENTLY_PLAYED) ||
	    !expectTitle(screen, APP_DISPLAY_NAME) ||
	    !click(io, screen, nativeGameX(main), nativeFirstRowY(main) + nativeRowHeight(main)) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - tied") || !saveTiedIcon(io, screen, TRUE) ||
	    !chooseGroup(io, screen, main, GROUP_RECENTLY_PLAYED, GROUP_ALL) ||
	    !expectTitle(screen, APP_DISPLAY_NAME))
	{
		puts("FAIL: tied title round trip or Recently Played tooltype Save failed");
		return FALSE;
	}
	puts("PASS: both same-path Saves retained the highlighted game and wrote the expected icon data");
	return TRUE;
}

static BOOL exerciseGameEdit(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState main;
	if (!waitForNativeList(screen, &main) || !waitForGameEditMain(screen, &main, APP_DISPLAY_NAME) ||
	    !selectGameEditFirstRow(io, screen, APP_DISPLAY_NAME " - alpha"))
		return FALSE;
	if (!editInfoFixture(io, screen, FALSE, FALSE) || !waitForGameEditMain(screen, &main, APP_DISPLAY_NAME " - alpha") ||
	    !captureSmokeList("info-cancel", 0))
	{
		puts("FAIL: cancelling Game Information changed the title or saved list");
		return FALSE;
	}
	/* Hide Game takes the edited row out of All Games and clears the title and selection. */
	if (!editInfoFixture(io, screen, TRUE, FALSE) || !captureSmokeList("info-save", 3) ||
	    !waitForGameEditMain(screen, &main, APP_DISPLAY_NAME) ||
	    !selectGameEditFirstRow(io, screen, APP_DISPLAY_NAME " - beta"))
	{
		puts("FAIL: saving Game Information didn't apply the title and hidden change");
		return FALSE;
	}
	puts("PASS: Game Information Cancel preserves the entry and Save updates it");
	if (!editPropertiesFixture(io, screen, FALSE) || !captureSmokeList("properties-cancel", 3))
	{
		puts("FAIL: cancelling Game Launch Options changed the saved list");
		return FALSE;
	}
	if (!editPropertiesFixture(io, screen, TRUE) || !captureSmokeList("properties-save", 4))
	{
		puts("FAIL: saving Game Launch Options didn't update the file path");
		return FALSE;
	}
	puts("PASS: Game Launch Options opens ASL and saves the new path on confirmation");
	if (!addGameEditFixture(io, screen, FALSE) || !captureSmokeList("add-cancel", 4))
	{
		puts("FAIL: cancelling Add Standalone Game changed the saved list");
		return FALSE;
	}
	if (!addGameEditFixture(io, screen, TRUE) || !captureSmokeList("add-save", 5) ||
	    !waitForGameEditMain(screen, &main, APP_DISPLAY_NAME " - added"))
	{
		puts("FAIL: Add Standalone Game didn't save the executable and list the new title");
		return FALSE;
	}
	if (!checkLaunchPathCollision(io, screen) || !launchAddedExecutable(io, screen))
		return FALSE;
	if (!captureSmokeList("standalone-launch", 5) || !snapshot(screen, &main) ||
	    !exerciseIconSaves(io, screen, &main))
		return FALSE;
	puts("PASS: playing the manually added executable ran its program and returned to the library");
	puts("PASS: Add Standalone Game opens ASL and saves the title, executable and genre");
	if (!verifyEditedGameView(io, screen))
		return FALSE;
	if (!waitForGameEditMain(screen, &main, APP_DISPLAY_NAME " - renamed") ||
	    !click(io, screen, main.left + 5, main.top + main.borderTop / 2))
		return FALSE;
	return waitForGameEditClose(screen, NULL);
}

static BOOL exerciseGameEditInstanceTitle(struct IOStdReq *io, struct Screen *screen)
{
	struct WindowState main;
	int positions[GE_INFO_COUNT][2];
	static const char *const displayed[] = { "alpha [2]", "144", "", "", "1992", "13", "4" };
	if (!waitForNativeList(screen, &main) ||
	    !selectGameEditFirstRow(io, screen, APP_DISPLAY_NAME " - alpha [2]") ||
	    !openGameInformationProbe(io, screen, positions) ||
	    !expectGameInformationValues(displayed) || !expectInstanceTitleLabel() ||
	    !clickGameEditControl(io, screen, positions, GE_INFO_CANCEL) ||
	    !waitForGameEditClose(screen, editInfoTitle) ||
	    !openGameInformationProbe(io, screen, positions) ||
	    !expectGameInformationValues(displayed) ||
	    !chooseNestedGenre(io, screen, positions, GE_INFO_GENRE, 143, TRUE) ||
	    !chooseNestedGenre(io, screen, positions, GE_INFO_GENRE, 144, TRUE) ||
	    !clickGameEditControl(io, screen, positions, GE_INFO_SAVE) ||
	    !waitForGameEditClose(screen, editInfoTitle) ||
	    !captureSmokeList("instance-title-save", 1) ||
	    !expectTitle(screen, APP_DISPLAY_NAME " - alpha [2]"))
		return FALSE;
	puts("PASS: saving the displayed alpha [2] title left custom Title empty");
	return exitWorkflow(io, screen);
}

static BOOL checkRealIconEditor(BOOL edited)
{
	FILE *file = fopen("LauncherTest:real-icon-tooltypes.txt", "r");
	if (!file)
		return FALSE;
	char text[800];
	size_t size = fread(text, 1, sizeof(text) - 1, file);
	BOOL complete = fgetc(file) == EOF && !ferror(file);
	fclose(file);
	text[size] = '\0';
	const char *expected = edited ? "CUSTOM1=7\nIMAGE=foo\nSLAVE=Sqrxz.Slave\nPRELOAD\n" :
		"SLAVE=Sqrxz.Slave\nPRELOAD\n";
	if (!complete || strncmp(text, expected, strlen(expected)) ||
	    (!edited && strstr(text, "IMAGE=foo")) ||
	    strstr(text, "*** DON'T EDIT") || strstr(text, "IM1=") || strstr(text, "IM2="))
	{
		puts("FAIL: the real Sqrxz icon did not expose only its editable tooltypes");
		return FALSE;
	}
	return TRUE;
}

static BOOL captureCancelledIcon(void)
{
	FILE *icon = fopen("LauncherTest:Sqrxz/Sqrxz.info", "rb");
	if (!icon)
		return FALSE;
	FILE *copy = fopen("LauncherTest:Sqrxz-after-cancel.info", "wb");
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
	if (!expectTitle(screen, APP_DISPLAY_NAME))
		return FALSE;
	Delay(30);
	if (!selectGameEditFirstRow(io, screen, APP_DISPLAY_NAME " - Sqrxz") ||
	    !openGameEditProbe(io, screen, 0x19, editPropertiesTitle, controls) ||
	    !checkRealIconEditor(FALSE) || !clickGameEditControl(io, screen, controls, GE_CANCEL) ||
	    !waitForGameEditClose(screen, editPropertiesTitle) || !captureCancelledIcon())
		return FALSE;
	puts("PASS: Properties loaded Sqrxz's editable tooltypes and captured the icon after Cancel");
	if (!openGameEditProbe(io, screen, 0x19, editPropertiesTitle, controls) ||
	    !startTooltypeLine(io, screen, controls) ||
	    !typeGameEditText(io, "CUSTOM1=7") || !gameEditKey(io, 0x44, 0) ||
	    !typeGameEditText(io, "IMAGE=foo") || !gameEditKey(io, 0x44, 0) ||
	    !clickGameEditControl(io, screen, controls, GE_SAVE) ||
	    !waitForGameEditClose(screen, editPropertiesTitle))
		return FALSE;
	remove("LauncherTest:real-icon-tooltypes.txt");
	if (!openGameEditProbe(io, screen, 0x19, editPropertiesTitle, controls) ||
	    !checkRealIconEditor(TRUE) || !clickGameEditControl(io, screen, controls, GE_CANCEL) ||
	    !waitForGameEditClose(screen, editPropertiesTitle))
		return FALSE;
	puts("PASS: reopening Properties showed IMAGE=foo in order and hid the NewIcons payloads");
	struct WindowState state;
	return snapshot(screen, &state) && pressWindowMenuKey(io, screen, &state, KEY_QUIT) &&
		waitForGameEditClose(screen, APP_DISPLAY_NAME " - Sqrxz");
}

#endif
