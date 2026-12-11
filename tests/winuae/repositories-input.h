#ifndef REPOSITORIES_INPUT_H
#define REPOSITORIES_INPUT_H

enum { RP_LIST, RP_DRAWER, RP_PATH = RP_DRAWER, RP_REMOVE, RP_SAVE, RP_CANCEL,
	RP_SCAN = RP_SAVE, RP_CONTROLS = 5 };
static const char repositoryGeometryFile[] = "LauncherTest:repository-controls.txt";
static const char pathCancelFile[] = "LauncherTest:repository-path-cancel.txt";

#ifdef SMOKE_REPOSITORY_GEOMETRY

/* Record the disposable build's actual layout and ListBrowser state. */
static Object *repositoryButtons[REPO_CANCEL + 1];

static Object *rememberRepositoryButton(Object *button, ULONG id)
{
	repositoryButtons[id] = button;
	return button;
}

#undef Button
#define Button(text, id) rememberRepositoryButton( \
	ButtonObject, GA_Text, text, GA_ID, id, GA_RelVerify, TRUE, End, id)
#define newNativeButton(text, id) rememberRepositoryButton(newNativeButton(text, id), id)
#define newCatalogButton(message, id) rememberRepositoryButton(newCatalogButton(message, id), id)

static void recordRepositoryGeometry(struct Window *window, Object *browser, Object *remove,
	Object *primary, const struct List *rows)
{
	const Object *controls[RP_CONTROLS] = { browser, repositoryButtons[REPO_DRAWER], remove,
		primary, repositoryButtons[REPO_CANCEL] };
	/* The driver polls this file. VBCC opens "w" with an exclusive lock, which fails while a poll
	 * holds its shared lock, and the editor may then sleep without another rewrite. Retry briefly
	 * and keep a separate trace that the driver never reads. */
	FILE *file = NULL;
	int retries = 0;
	while (!(file = fopen(repositoryGeometryFile, "w")) && retries < 50)
	{
		retries++;
		Delay(1);
	}
	if (retries)
	{
		FILE *trace = fopen("LauncherTest:repository-geometry.log", "a");
		if (trace)
		{
			fprintf(trace, "%s after %d retries\n", file ? "rewrote" : "FAILED to rewrite", retries);
			fclose(trace);
		}
	}
	if (!file)
		return;
	for (int i = 0; i < RP_CONTROLS; i++)
	{
		const struct Gadget *gadget = (const struct Gadget *)controls[i];
		if (!gadget)
		{
			fprintf(file, "0 0 0 0 1\n");
			continue;
		}
		fprintf(file, "%d %d %d %d %d\n", window->LeftEdge + gadget->LeftEdge,
			window->TopEdge + gadget->TopEdge, gadget->Width, gadget->Height,
			(gadget->Flags & GFLG_DISABLED) != 0);
	}
	ULONG selected = ~0UL, top = 0, visible = 0, total = 0;
	GetAttr(LISTBROWSER_Selected, browser, &selected);
	GetAttr(LISTBROWSER_VPropTop, browser, &top);
	GetAttr(LISTBROWSER_VPropVisible, browser, &visible);
	GetAttr(LISTBROWSER_VPropTotal, browser, &total);
	fprintf(file, "%ld %lu %lu %lu\n", (long)selected, (unsigned long)top, (unsigned long)visible,
		(unsigned long)total);
	for (struct Node *node = rows->lh_Head; node->ln_Succ; node = node->ln_Succ)
	{
		ULONG label = 0;
		GetListBrowserNodeAttrs(node, LBNA_Column, 0, LBNCA_Text, &label, TAG_DONE);
		fprintf(file, "%s\n", label ? (const char *)label : "");
	}
	fclose(file);
}

#else

static const char *repositoriesTitle;
static const char *drawerPickerTitle;
static const char *repositoryPathTitle;

static BOOL captureRepositoryFrame(const char *path, const char *title)
{
	BPTR helper = Lock("LauncherTest:snapshot-frame", ACCESS_READ);
	if (!helper)
		return TRUE;
	UnLock(helper);
	char command[192];
	snprintf(command, sizeof(command), "LauncherTest:snapshot-frame %s ACTIVE \"%s\"", path, title);
	return SystemTags(command, TAG_DONE) == 0;
}

static const char initialRepositories[] = "BENCH:Games\nBENCH:Empty\nBENCH:Games\n";
static const char savedRepositories[] = "BENCH:Empty\nBENCH:Games\nLauncherTest:Added\nRTEST:\nOFFLINE:Archive\n";
static const char consolidatedSavedRepositories[] = "BENCH:Empty\nBENCH:Games\nLauncherTest:Added\nOFFLINE:Archive\n";
static const char addedGameTitle[] = "Added Repository Game";
static const char existingGameTitle[] = "Existing Repository Game";

struct RepositoryControl { int x, y, width, height, disabled; };
struct RepositoryState
{
	struct WindowState window;
	struct RepositoryControl control[RP_CONTROLS];
};

static BOOL dismissOfflineRepository(struct IOStdReq *io, struct Screen *screen);
static BOOL dismissOfflineRepositoryWarning(struct IOStdReq *io, struct Screen *screen);
static BOOL exitWorkflow(struct IOStdReq *io, struct Screen *screen);

static BOOL repositoriesShortcutReady(struct Screen *screen)
{
	if (hasScanDialog(screen))
		return TRUE;
	BOOL ready = FALSE;
	ULONG lock = LockIBase(0);
	const struct Window *window = IntuitionBase->ActiveWindow;
	if (window && window->WScreen == screen && window->UserPort && !window->FirstRequest &&
	    (window->IDCMPFlags & IDCMP_MENUPICK) && window->Title &&
	    !strncmp(window->Title, APP_DISPLAY_NAME, sizeof(APP_DISPLAY_NAME) - 1))
	{
		for (const struct Menu *menu = window->MenuStrip; menu; menu = menu->NextMenu)
		{
			if (!(menu->Flags & MENUENABLED) || strcmp(menu->MenuName, "Library"))
				continue;
			for (const struct MenuItem *item = menu->FirstItem; item; item = item->NextItem)
			{
				const UWORD flags = ITEMENABLED | ITEMTEXT | COMMSEQ;
				if ((item->Flags & flags) == flags && item->ItemFill &&
				    (item->Command == 'E' || item->Command == 'e') &&
				    !strcmp(((const struct IntuiText *)item->ItemFill)->IText, "Scan Drawers..."))
				{
					ready = TRUE;
					break;
				}
			}
			break;
		}
	}
	UnlockIBase(lock);
	return ready;
}

static BOOL waitForRepositoriesMenu(struct Screen *screen)
{
	for (int retry = 0; retry < GAME_EDIT_POLL_ATTEMPTS; retry++)
	{
		if (repositoriesShortcutReady(screen))
			return TRUE;
		Delay(GAME_EDIT_POLL_TICKS);
	}
	puts("FAIL: Library did not install its repository scan menu item");
	return FALSE;
}

static BOOL openRepositoriesEditor(struct IOStdReq *io, struct Screen *screen)
{
	static BOOL captured;
	struct WindowState main;
	if (!waitForNativeList(screen, &main) ||
	    !click(io, screen, main.left + main.width / 2, main.top + main.borderTop / 2))
		return FALSE;

	/* A visible main window can precede the live menu strip on full-speed startup. */
	for (int retry = 0; !repositoriesShortcutReady(screen); retry++)
	{
		if (retry == GAME_EDIT_POLL_ATTEMPTS)
		{
			puts("FAIL: Library did not enable the Scan Drawers shortcut");
			return FALSE;
		}
		Delay(GAME_EDIT_POLL_TICKS);
	}
	remove(repositoryGeometryFile);
	BOOL unified = hasScanDialog(screen);
	repositoriesTitle = unified ? scanDialogTitle : "Drawers to Scan";
	drawerPickerTitle = unified ? "Choose a Scan Location" : "Choose a Scan Drawer";
	repositoryPathTitle = unified ? "Enter a Scan Path" : "Enter a Scan Drawer Path";
	if (!(unified ? pressMenuKey(io, KEY_SCAN) : pressMenuKey(io, LEGACY_KEY_SCAN_DRAWERS)))
	{
		puts("FAIL: could not send the repository scan shortcut");
		return FALSE;
	}
	if (unified && !waitForScanDialog(screen))
		return FALSE;

	for (int retry = 0; retry < GAME_EDIT_POLL_ATTEMPTS; retry++)
	{
		struct WindowState dialog;
		if (snapshotWindow(screen, &dialog, repositoriesTitle) && windowAcceptsInput(&dialog))
		{
			if (!captured)
				captured = captureRepositoryFrame("LauncherTest:scan-locations-initial.ppm", repositoriesTitle);
			printf("PASS: Right Amiga+%c opened %s\n", unified ? 'R' : 'E', repositoriesTitle);
			return TRUE;
		}
		if (snapshotWindow(screen, &dialog, APP_DISPLAY_NAME " Error"))
		{
			puts("FAIL: the repository scan shortcut opened launcher Error");
			return FALSE;
		}
		Delay(GAME_EDIT_POLL_TICKS);
	}
	printf("FAIL: the repository scan shortcut did not open %s\n", repositoriesTitle);
	return FALSE;
}

static BOOL readRepositoryContents(FILE *file, const char *expected)
{
	char actual[512];
	size_t length = fread(actual, 1, sizeof(actual), file);
	return !ferror(file) && length == strlen(expected) && !memcmp(actual, expected, length);
}

static BOOL expectRepositoriesFile(const char *expected, const char *stage)
{
	BOOL matches = FALSE;
	for (int retry = 0; retry < 50 && !matches; retry++)
	{
		char bytes[4096];
		FILE *file = fopen("LauncherTest:gameslist.csv", "rb");
		size_t length = file ? fread(bytes, 1, sizeof(bytes) - 1, file) : 0;
		BOOL complete = file && length < sizeof(bytes) - 1 && !ferror(file);
		if (file)
			fclose(file);
		bytes[length] = '\0';
		matches = complete;
		if (matches && length && !strncmp(bytes, "@locations\n", 11))
		{
			char *at = bytes + 11;
			const char *want = expected;
			while (matches && *at == 'P')
			{
				char *end = strchr(at, '\n');
				if (!end || !*want)
				{
					matches = FALSE;
					break;
				}
				size_t pathLength = (size_t)(end - at - 1);
				const char *wantEnd = strchr(want, '\n');
				size_t wantLength = wantEnd ? (size_t)(wantEnd - want) : strlen(want);
				matches = pathLength == wantLength && !memcmp(at + 1, want, pathLength);
				if (!matches || end[1] != 'D')
					break;
				char *resolvedEnd = strchr(end + 1, '\n');
				if (!resolvedEnd)
				{
					matches = FALSE;
					break;
				}
				at = resolvedEnd + 1;
				want = wantEnd ? wantEnd + 1 : want + wantLength;
			}
			matches = matches && *at == '@' && at[1] == '\n' && !*want;
		}
		else if (matches)
			matches = !length && !*expected;
		if (!matches)
			Delay(1);
	}
	if (!matches)
		printf("FAIL: saved location header did not match after %s\n", stage);
	return matches;
}

static BOOL readRepositoryState(struct RepositoryState *state, const char *expected, LONG selection, BOOL appended)
{
	FILE *file = fopen(repositoryGeometryFile, "r");
	if (!file)
		return FALSE;
	BOOL valid = TRUE;
	for (int i = 0; i < RP_CONTROLS; i++)
	{
		struct RepositoryControl *control = &state->control[i];
		if (fscanf(file, "%d %d %d %d %d", &control->x, &control->y, &control->width,
		    &control->height, &control->disabled) != 5)
		{
			valid = FALSE;
			break;
		}
	}
	long selected;
	unsigned long top, visible, total;
	valid = valid && fscanf(file, "%ld %lu %lu %lu", &selected, &top, &visible, &total) == 4 &&
		fgetc(file) == '\n' && selected == selection &&
		state->control[RP_REMOVE].disabled == (selection < 0) &&
		readRepositoryContents(file, expected);
	fclose(file);
	if (valid && appended)
	{
		unsigned long rows = 0;
		for (const char *at = expected; *at; at++)
			rows += *at == '\n';
		/* These fixture rows have uniform height. All prop values use pixels. */
		unsigned long rowHeight = rows ? total / rows : 0;
		valid = rowHeight && top <= total - rowHeight && (!visible || total - top <= visible);
	}
	return valid;
}

static BOOL expectRepositoryPrimaryState(const struct RepositoryState *state, BOOL disabled,
	const char *stage)
{
	if (state->control[RP_SAVE].disabled != disabled)
	{
		printf("FAIL: primary scan action was %s after %s\n",
			state->control[RP_SAVE].disabled ? "disabled" : "enabled", stage);
		return FALSE;
	}
	return TRUE;
}

static BOOL expectRepositoryState(struct Screen *screen, struct RepositoryState *state,
	const char *expected, LONG selection, BOOL appended, const char *stage)
{
	static BOOL capturedPopulated;
	for (int retry = 0; retry < 75; retry++)
	{
		if (snapshotWindow(screen, &state->window, repositoriesTitle) &&
		    readRepositoryState(state, expected, selection, appended))
		{
			if (expected[0] && state->control[RP_SCAN].width && !capturedPopulated)
				capturedPopulated = captureRepositoryFrame("LauncherTest:scan-locations-populated.ppm",
					repositoriesTitle);
			return TRUE;
		}
		Delay(4);
	}
	printf("FAIL: repository rows, selection, or Remove state after %s (expected selection %ld)\n",
		stage, (long)selection);
	return FALSE;
}

static BOOL checkRepositoryLayout(struct Screen *screen, const struct RepositoryState *state)
{
	const struct RepositoryControl *controls = state->control;
	const struct RepositoryControl *list = &controls[RP_LIST];
	for (int i = 0; i < RP_CONTROLS; i++)
	{
		const struct RepositoryControl *control = &controls[i];
		if (control->width <= 0 || control->height <= 0 || control->x < state->window.left ||
		    control->y < state->window.top + state->window.borderTop ||
		    control->x + control->width > state->window.left + state->window.width ||
		    control->y + control->height > state->window.top + state->window.height - state->window.borderBottom ||
		    control->x < 0 || control->y < 0 || control->x + control->width > screen->Width ||
		    control->y + control->height > screen->Height)
		{
			printf("FAIL: repository control %d lies outside the client area or screen\n", i);
			return FALSE;
		}
	}
	if (list->width < state->window.width - 24 || list->height <= state->window.height / 2 ||
	    list->y + list->height > controls[RP_DRAWER].y ||
	    controls[RP_DRAWER].y != controls[RP_REMOVE].y ||
	    controls[RP_DRAWER].x + controls[RP_DRAWER].width > controls[RP_REMOVE].x ||
	    controls[RP_REMOVE].y + controls[RP_REMOVE].height > controls[RP_SAVE].y ||
	    controls[RP_SAVE].y != controls[RP_CANCEL].y ||
	    controls[RP_SAVE].x + controls[RP_SAVE].width > controls[RP_CANCEL].x)
	{
		puts("FAIL: repository list and action rows do not occupy their expected bands");
		return FALSE;
	}
	return TRUE;
}

static BOOL clickRepositoryControl(struct IOStdReq *io, struct Screen *screen,
	const struct RepositoryState *state, int id)
{
	const struct RepositoryControl *control = &state->control[id];
	return click(io, screen, control->x + control->width / 2, control->y + control->height / 2);
}

static BOOL waitForRepositoryWindow(struct Screen *screen, const char *title, struct WindowState *window)
{
	for (int retry = 0; retry < 75; retry++)
	{
		if (snapshotWindow(screen, window, title))
		{
			Delay(6);
			return TRUE;
		}
		Delay(4);
	}
	printf("FAIL: '%s' did not open\n", title);
	return FALSE;
}

/* The approved requester shown when Remove is chosen, in button order. */
enum LocationRemovalChoice { REMOVAL_BACK_UP, REMOVAL_WITHOUT_BACKUP, REMOVAL_CANCEL, REMOVAL_CHOICES };
static const char removalTitle[] = "Remove scan location?";
static const char *const removalLines[] = {
	"After Save & Scan, games found only here will leave your library.",
	"You'll lose their favourites, play counts and edits.",
	"The game files stay on disk.",
	"Back up your game data first?"
};
static const char *const removalButtons[REMOVAL_CHOICES] = { "Back up...", "Remove without backup", "Cancel" };
static const char removalFrame[] = "LauncherTest:location-removal.ppm";
/* Only the location-removal workflow stages snapshot-frame by default and requires the frame.
 * Other workflows capture it when --capture stages the tool. */
static BOOL removalFrameRequired;

struct RemovalButton { WORD left, top, width, height; const char *label; };

/* Read the active requester's buttons in left-to-right order and its client width. */
static int snapshotRemovalButtons(struct Screen *screen, struct RemovalButton *buttons, WORD *inner)
{
	int count = 0;
	ULONG lock = LockIBase(0);
	const struct Window *active = IntuitionBase->ActiveWindow;
	if (active && active->WScreen == screen && active->Title && !strcmp(active->Title, removalTitle))
	{
		*inner = active->Width - active->BorderLeft - active->BorderRight;
		for (const struct Gadget *gadget = active->FirstGadget; gadget; gadget = gadget->NextGadget)
		{
			UWORD type = gadget->GadgetType & GTYP_GTYPEMASK;
			if ((gadget->GadgetType & GTYP_SYSGADGET) || (gadget->GadgetType & GTYP_REQGADGET) ||
			    (type != GTYP_BOOLGADGET && type != GTYP_CUSTOMGADGET) || count == REMOVAL_CHOICES + 1)
				continue;
			struct RemovalButton button = {
				gadget->LeftEdge + (gadget->Flags & GFLG_RELRIGHT ? active->Width - 1 : 0),
				gadget->TopEdge + (gadget->Flags & GFLG_RELBOTTOM ? active->Height - 1 : 0),
				gadget->Width + (gadget->Flags & GFLG_RELWIDTH ? active->Width : 0),
				gadget->Height + (gadget->Flags & GFLG_RELHEIGHT ? active->Height : 0), NULL };
			UWORD label = gadget->Flags & GFLG_LABELMASK;
			if (gadget->GadgetText && label == GFLG_LABELITEXT)
				button.label = (const char *)gadget->GadgetText->IText;
			else if (gadget->GadgetText && label == GFLG_LABELSTRING)
				button.label = (const char *)gadget->GadgetText;
			int at = count++;
			while (at && buttons[at - 1].left > button.left)
			{
				buttons[at] = buttons[at - 1];
				at--;
			}
			buttons[at] = button;
		}
	}
	UnlockIBase(lock);
	return count;
}

/*
 * The explanation, all three buttons and their labels must lie inside the requester,
 * and the requester inside the screen. Labels are compared when Intuition exposes them.
 */
static BOOL checkRemovalRequester(struct Screen *screen, const struct WindowState *window,
	const struct RemovalButton *buttons, int count, WORD inner)
{
	WORD longest = 0;
	for (size_t i = 0; i < sizeof(removalLines) / sizeof(*removalLines); i++)
	{
		WORD width = TextLength(&screen->RastPort, (STRPTR)removalLines[i], strlen(removalLines[i]));
		if (width > longest)
			longest = width;
	}
	if (count != REMOVAL_CHOICES || window->left < 0 || window->top < 0 ||
	    window->left + window->width > screen->Width || window->top + window->height > screen->Height ||
	    inner < longest)
	{
		printf("FAIL: the removal requester (%d buttons, %dx%d at %d,%d, client %d, text %d) "
			"does not fit the %dx%d screen\n", count, window->width, window->height, window->left,
			window->top, inner, longest, screen->Width, screen->Height);
		return FALSE;
	}
	for (int i = 0; i < count; i++)
	{
		const struct RemovalButton *button = &buttons[i];
		BOOL outside = button->width <= 0 || button->height <= 0 || button->left < 0 || button->top < 0 ||
			button->left + button->width > window->width || button->top + button->height > window->height ||
			(i && buttons[i - 1].left + buttons[i - 1].width > button->left);
		BOOL wrong = button->label && (strcmp(button->label, removalButtons[i]) ||
			TextLength(&screen->RastPort, (STRPTR)button->label, strlen(button->label)) > button->width);
		if (outside || wrong)
		{
			printf("FAIL: removal button %d ('%s', %dx%d at %d,%d) does not fit or is not '%s'\n", i,
				button->label ? button->label : "?", button->width, button->height, button->left,
				button->top, removalButtons[i]);
			return FALSE;
		}
	}
	printf("PASS: the removal requester %dx%d fits the %dx%d screen with text %d of %d pixels; labels %s\n",
		window->width, window->height, screen->Width, screen->Height, longest, inner,
		buttons[0].label ? "match" : "are not exposed, see location-removal.ppm");
	return TRUE;
}

/* Choose Remove, check the requester and answer it. */
static BOOL answerLocationRemoval(struct IOStdReq *io, struct Screen *screen,
	const struct RepositoryState *state, enum LocationRemovalChoice choice)
{
	static BOOL captured;
	struct WindowState window;
	struct RemovalButton buttons[REMOVAL_CHOICES + 1];
	WORD inner = 0;
	int count = 0;
	if (!clickRepositoryControl(io, screen, state, RP_REMOVE))
		return FALSE;
	for (int retry = 0; retry < GAME_EDIT_POLL_ATTEMPTS && count < REMOVAL_CHOICES; retry++)
	{
		if (snapshotWindow(screen, &window, removalTitle) && window.active)
			count = snapshotRemovalButtons(screen, buttons, &inner);
		if (count < REMOVAL_CHOICES)
			Delay(GAME_EDIT_POLL_TICKS);
	}
	if (!count)
	{
		printf("FAIL: Remove did not open '%s'\n", removalTitle);
		return FALSE;
	}
	if (!captured)
	{
		Delay(6);
		captured = captureRepositoryFrame(removalFrame, removalTitle);
		BPTR frame = removalFrameRequired ? Lock(removalFrame, SHARED_LOCK) : 0;
		UnLock(frame);
		if (removalFrameRequired && !frame)
		{
			printf("FAIL: %s was not captured\n", removalFrame);
			return FALSE;
		}
		if (!captured || !checkRemovalRequester(screen, &window, buttons, count, inner))
			return FALSE;
	}
	else if (count != REMOVAL_CHOICES)
	{
		printf("FAIL: '%s' showed %d buttons\n", removalTitle, count);
		return FALSE;
	}
	const struct RemovalButton *button = &buttons[choice];
	return click(io, screen, window.left + button->left + button->width / 2,
		window.top + button->top + button->height / 2) &&
		waitForGameEditClose(screen, removalTitle);
}

static BOOL snapshotDrawerField(struct Screen *screen, char *drawer, size_t size, WORD *x, WORD *y)
{
	BOOL found = FALSE;
	ULONG lock = LockIBase(0);
	for (const struct Window *window = screen->FirstWindow; window; window = window->NextWindow)
	{
		if (!window->Title || strcmp(window->Title, drawerPickerTitle))
			continue;
		/* A drawers-only ASL requester has a single string gadget. */
		for (const struct Gadget *gadget = window->FirstGadget; gadget; gadget = gadget->NextGadget)
		{
			if ((gadget->GadgetType & (GTYP_SYSGADGET | GTYP_GTYPEMASK)) != GTYP_STRGADGET)
				continue;
			const struct StringInfo *info = gadget->SpecialInfo;
			if (!info || !info->Buffer)
				continue;
			snprintf(drawer, size, "%s", info->Buffer);
			WORD left = gadget->LeftEdge, top = gadget->TopEdge, width = gadget->Width, height = gadget->Height;
			if (gadget->Flags & GFLG_RELRIGHT)
				left += window->Width - 1;
			if (gadget->Flags & GFLG_RELBOTTOM)
				top += window->Height - 1;
			if (gadget->Flags & GFLG_RELWIDTH)
				width += window->Width;
			if (gadget->Flags & GFLG_RELHEIGHT)
				height += window->Height;
			*x = window->LeftEdge + left + width / 2;
			*y = window->TopEdge + top + height / 2;
			found = TRUE;
			break;
		}
		break;
	}
	UnlockIBase(lock);
	return found;
}

/* An expected string selects an exact Drawer value. NULL waits for a volume root. */
static BOOL waitForPickerDrawer(struct Screen *screen, struct WindowState *picker, const char *expected,
	char *drawer, size_t size, WORD *x, WORD *y)
{
	for (int retry = 0; retry < GAME_EDIT_POLL_ATTEMPTS; retry++)
	{
		if (snapshotWindow(screen, picker, drawerPickerTitle) && windowAcceptsInput(picker) &&
		    snapshotDrawerField(screen, drawer, size, x, y))
		{
			size_t length = strlen(drawer);
			BOOL volumeRoot = length > 1 && drawer[length - 1] == ':' &&
				strchr(drawer, ':') == drawer + length - 1 && !strchr(drawer, '/');
			if (expected ? !strcmp(drawer, expected) : volumeRoot)
				return TRUE;
		}
		Delay(GAME_EDIT_POLL_TICKS);
	}
	return FALSE;
}

static BOOL enterPickerDrawer(struct IOStdReq *io, struct Screen *screen, WORD x, WORD y,
	const char *current, const char *target)
{
	if (!click(io, screen, x, y))
		return FALSE;
	size_t length = strlen(current);
	for (size_t i = 0; i < length; i++)
		if (!gameEditKey(io, 0x4e, 0)) /* Cursor Right */
			return FALSE;
	for (size_t i = 0; i < length; i++)
		if (!gameEditKey(io, 0x41, 0)) /* Backspace */
			return FALSE;
	return typeGameEditText(io, target) && gameEditKey(io, KEY_RETURN, 0);
}

static BOOL chooseFixtureVolume(struct IOStdReq *io, struct Screen *screen, struct WindowState *picker)
{
	char drawer[256] = "";
	WORD x, y;
	if (!waitForPickerDrawer(screen, picker, "", drawer, sizeof(drawer), &x, &y))
	{
		printf("FAIL: the ASL volume list did not become input-ready (Drawer '%s')\n", drawer);
		return FALSE;
	}
	/* The volume list opens a volume on one click. Drawer rows need two. */
	if (!click(io, screen, picker->left + picker->width / 3, picker->top + picker->borderTop + 9))
		return FALSE;
	if (!waitForPickerDrawer(screen, picker, NULL, drawer, sizeof(drawer), &x, &y))
	{
		printf("FAIL: opening the first volume-list row did not settle at a volume root (Drawer '%s')\n", drawer);
		return FALSE;
	}
	printf("PASS: the first ASL volume-list row opened '%s'\n", drawer);
	if (!strcmp(drawer, "LauncherTest:"))
		return TRUE;

	/* The volume order can vary with the guest. Navigate to the fixture volume by name. */
	return enterPickerDrawer(io, screen, x, y, drawer, "LauncherTest:");
}

enum RepositoryPickerAction { PICK_CANCEL, PICK_FIXTURE_DRAWER, PICK_CURRENT_DRAWER };

static BOOL useRepositoryPicker(struct IOStdReq *io, struct Screen *screen,
	const struct RepositoryState *state, enum RepositoryPickerAction action)
{
	static BOOL captured;
	struct WindowState picker;
	if (!clickRepositoryControl(io, screen, state, RP_DRAWER) ||
	    !waitForRepositoryWindow(screen, drawerPickerTitle, &picker))
		return FALSE;
	/* ASL owns this layout. Use its measured window and inner edges. */
	if (picker.top + picker.height - picker.borderBottom > screen->Height)
	{
		if (!dragVertically(io, screen, picker.left + picker.width / 2,
		    picker.top + picker.borderTop / 2, 16 - picker.top))
			return FALSE;
		Delay(8);
		if (!snapshotWindow(screen, &picker, drawerPickerTitle))
			return FALSE;
	}
	if (!captured)
		captured = captureRepositoryFrame("LauncherTest:drawer-picker.ppm", drawerPickerTitle);
	char drawer[256];
	WORD x, y;
	const char *expected = action == PICK_CURRENT_DRAWER ? "LauncherTest:Added" : "";
	if (!snapshotDrawerField(screen, drawer, sizeof(drawer), &x, &y) || strcmp(drawer, expected))
	{
		printf("FAIL: initial Drawer should contain '%s'\n", expected);
		return FALSE;
	}
	if (action == PICK_FIXTURE_DRAWER)
	{
		if (!chooseFixtureVolume(io, screen, &picker))
			return FALSE;
		if (!waitForPickerDrawer(screen, &picker, "LauncherTest:", drawer, sizeof(drawer), &x, &y))
		{
			printf("FAIL: the fixture volume did not settle at LauncherTest: (Drawer '%s')\n", drawer);
			return FALSE;
		}
		if (!enterPickerDrawer(io, screen, x, y, drawer, "LauncherTest:Added"))
			return FALSE;
		if (!waitForPickerDrawer(screen, &picker, "LauncherTest:Added", drawer, sizeof(drawer), &x, &y))
		{
			printf("FAIL: ASL Drawer did not settle at LauncherTest:Added (Drawer '%s')\n", drawer);
			return FALSE;
		}
		puts("PASS: ASL Drawer reached LauncherTest:Added after keyboard input");
	}
	int buttonX = action == PICK_CANCEL ? picker.width * 8 / 9 : picker.width / 9;
	return click(io, screen, picker.left + buttonX, picker.top + picker.height - picker.borderBottom - 8) &&
		waitForGameEditClose(screen, drawerPickerTitle);
}

static BOOL cancelPickerWithUnavailableDrawer(struct IOStdReq *io, struct Screen *screen,
	const struct RepositoryState *state)
{
	if (!Rename("LauncherTest:Added", "LauncherTest:RemovedAdded"))
	{
		puts("FAIL: could not move the remembered fixture drawer out of the way");
		return FALSE;
	}
	BOOL cancelled = useRepositoryPicker(io, screen, state, PICK_CANCEL);
	if (!Rename("LauncherTest:RemovedAdded", "LauncherTest:Added"))
	{
		puts("FAIL: could not restore the remembered fixture drawer");
		return FALSE;
	}
	return cancelled;
}

static BOOL openRepositoryPath(struct IOStdReq *io, struct Screen *screen,
	const struct RepositoryState *state, struct WindowState *path)
{
	static BOOL captured;
	if (!clickRepositoryControl(io, screen, state, RP_DRAWER) ||
	    !waitForRepositoryWindow(screen, drawerPickerTitle, path))
		return FALSE;
	if (!captured)
		captured = captureRepositoryFrame("LauncherTest:drawer-path-entry.ppm", drawerPickerTitle);
	return TRUE;
}

static BOOL typeRepositoryPath(struct IOStdReq *io, struct Screen *screen,
	const struct RepositoryState *state, const char *text)
{
	struct WindowState picker;
	char current[256];
	WORD x, y;
	if (!openRepositoryPath(io, screen, state, &picker))
		return FALSE;
	BOOL matched = FALSE;
	for (int attempt = 0; attempt < 3 && !matched; attempt++)
	{
		if (!snapshotDrawerField(screen, current, sizeof(current), &x, &y) || !click(io, screen, x, y))
			return FALSE;
		Delay(attempt ? 10 : 4); /* ASL can paint before the string gadget accepts input. */
		for (size_t i = 0; i < strlen(current); i++)
			if (!gameEditKey(io, 0x4e, 0))
				return FALSE;
		for (size_t i = 0; i < strlen(current); i++)
			if (!gameEditKey(io, 0x41, 0))
				return FALSE;
		if (!typeGameEditText(io, text))
			return FALSE;
		matched = waitForPickerDrawer(screen, &picker, text, current, sizeof(current), &x, &y);
	}
	if (!matched)
	{
		printf("FAIL: ASL Drawer was '%s' after typing '%s' in three focused attempts\n", current, text);
		return FALSE;
	}
	if (!click(io, screen, picker.left + picker.width / 9,
		picker.top + picker.height - picker.borderBottom - 8) ||
	    !waitForGameEditClose(screen, drawerPickerTitle))
		return FALSE;
	puts("PASS: Add Location accepted a typed Drawer path through ASL");
	return TRUE;
}

static BOOL cancelRepositoryPaths(struct IOStdReq *io, struct Screen *screen,
	const struct RepositoryState *state)
{
	return useRepositoryPicker(io, screen, state, PICK_CANCEL);
}

static BOOL repositoryGamesAreUnscanned(void)
{
	FILE *file = fopen("LauncherTest:gameslist.csv", "r");
	if (!file)
		return FALSE;
	char line[700];
	BOOL clean = TRUE;
	while (fgets(line, sizeof(line), file))
		if (strstr(line, addedGameTitle) || strstr(line, existingGameTitle))
		{
			clean = FALSE;
			break;
		}
	clean = clean && !ferror(file);
	fclose(file);
	if (!clean)
		puts("FAIL: games were scanned before using Scan Repositories");
	return clean;
}

static BOOL expectRepositoryScanStatus(const char *expected)
{
	FILE *file = fopen("LauncherTest:scan-status.txt", "r");
	if (!file)
		return FALSE;
	char actual[256];
	size_t length = fread(actual, 1, sizeof(actual), file);
	BOOL matches = !ferror(file) && length == strlen(expected) && !memcmp(actual, expected, length);
	fclose(file);
	if (!matches)
		printf("FAIL: final scan status did not match '%s'\n", expected);
	return matches;
}

static BOOL exerciseRepositoryCancel(struct IOStdReq *io, struct Screen *screen, struct RepositoryState *state)
{
	const char afterPicker[] = "BENCH:Games\nBENCH:Empty\nBENCH:Games\nLauncherTest:Added\n";
	const char afterRemembered[] = "BENCH:Games\nBENCH:Empty\nBENCH:Games\nLauncherTest:Added\nLauncherTest:Added\n";
	char longPath[256], afterLongPath[sizeof(afterRemembered) + sizeof(longPath)];
	memset(longPath, 'x', sizeof(longPath) - 1);
	memcpy(longPath, "OFFLINE:", sizeof("OFFLINE:") - 1);
	longPath[sizeof(longPath) - 1] = '\0';
	snprintf(afterLongPath, sizeof(afterLongPath), "%s%s\n", afterRemembered, longPath);
	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, state, initialRepositories, -1, FALSE, "open") ||
	    !checkRepositoryLayout(screen, state) ||
	    !clickRepositoryControl(io, screen, state, RP_REMOVE) ||
	    !useRepositoryPicker(io, screen, state, PICK_CANCEL) ||
	    !expectRepositoryState(screen, state, initialRepositories, -1, FALSE, "picker Cancel") ||
	    !useRepositoryPicker(io, screen, state, PICK_FIXTURE_DRAWER) ||
	    !expectRepositoryState(screen, state, afterPicker, -1, TRUE, "picker OK") ||
	    !useRepositoryPicker(io, screen, state, PICK_CURRENT_DRAWER) ||
	    !expectRepositoryState(screen, state, afterRemembered, -1, TRUE, "reusing the last drawer") ||
	    !cancelPickerWithUnavailableDrawer(io, screen, state) ||
	    !expectRepositoryState(screen, state, afterRemembered, -1, FALSE, "unavailable remembered drawer") ||
	    !cancelRepositoryPaths(io, screen, state) ||
	    !expectRepositoryState(screen, state, afterRemembered, -1, FALSE, "path dialog dismissal") ||
	    !typeRepositoryPath(io, screen, state, longPath) ||
	    !expectRepositoryState(screen, state, afterLongPath, -1, TRUE, "255-byte path via Return") ||
	    !clickRepositoryControl(io, screen, state, RP_CANCEL) || !waitForGameEditClose(screen, repositoriesTitle))
		return FALSE;
	return expectRepositoriesFile(initialRepositories, "Cancel");
}

static BOOL exerciseRepositorySave(struct IOStdReq *io, struct Screen *screen, struct RepositoryState *state)
{
	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, state, initialRepositories, -1, FALSE, "reopen after Cancel"))
		return FALSE;
	const struct RepositoryControl *list = &state->control[RP_LIST];
	if (!click(io, screen, list->x + list->width / 3, list->y + 2 + state->window.fontHeight / 2) ||
	    !expectRepositoryState(screen, state, initialRepositories, 0, FALSE, "select first duplicate") ||
	    !clickRepositoryControl(io, screen, state, RP_REMOVE) ||
	    !expectRepositoryState(screen, state, "BENCH:Empty\nBENCH:Games\n", -1, FALSE, "Remove") ||
	    !useRepositoryPicker(io, screen, state, PICK_FIXTURE_DRAWER) ||
	    !expectRepositoryState(screen, state, "BENCH:Empty\nBENCH:Games\nLauncherTest:Added\n", -1, TRUE, "new editor picker") ||
	    !typeRepositoryPath(io, screen, state, "RTEST:") ||
	    !expectRepositoryState(screen, state, "BENCH:Empty\nBENCH:Games\nLauncherTest:Added\nRTEST:\n", -1, TRUE, "assign via Return") ||
	    !typeRepositoryPath(io, screen, state, "OFFLINE:Archive") ||
	    !expectRepositoryState(screen, state, savedRepositories, -1, TRUE, "offline path via Return") ||
	    !expectRepositoriesFile(initialRepositories, "editing before Save") ||
	    !clickRepositoryControl(io, screen, state, RP_SAVE) || !waitForGameEditClose(screen, repositoriesTitle))
		return FALSE;
	return expectRepositoriesFile(savedRepositories, "Save");
}

static BOOL exerciseConsolidatedRepositories(struct IOStdReq *io, struct Screen *screen,
	struct RepositoryState *state)
{
	const char afterPicker[] = "BENCH:Games\nBENCH:Empty\nBENCH:Games\nLauncherTest:Added\n";
	const char afterRemove[] = "BENCH:Empty\nBENCH:Games\n";
	const struct RepositoryControl *list;
	if (!expectRepositoriesFile(initialRepositories, "startup") ||
	    !openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, state, initialRepositories, -1, FALSE, "startup" ) ||
	    !checkRepositoryLayout(screen, state) ||
	    !useRepositoryPicker(io, screen, state, PICK_CANCEL) ||
	    !expectRepositoryState(screen, state, initialRepositories, -1, FALSE, "drawer picker Cancel") ||
	    !useRepositoryPicker(io, screen, state, PICK_FIXTURE_DRAWER) ||
	    !expectRepositoryState(screen, state, afterPicker, -1, TRUE, "Add Location") ||
	    !expectRepositoriesFile(initialRepositories, "unsaved Add Location") ||
	    !clickRepositoryControl(io, screen, state, RP_CANCEL) ||
	    !waitForGameEditClose(screen, repositoriesTitle) ||
	    !expectRepositoriesFile(initialRepositories, "Cancel"))
		return FALSE;

	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, state, initialRepositories, -1, FALSE, "reopen after Cancel") ||
	    !typeRepositoryPath(io, screen, state, "OFFLINE:Escape") ||
	    !expectRepositoryState(screen, state,
		"BENCH:Games\nBENCH:Empty\nBENCH:Games\nOFFLINE:Escape\n", -1, TRUE, "offline path draft") ||
	    !typeRepositoryPath(io, screen, state, "RTEST:") ||
	    !expectRepositoryState(screen, state,
		"BENCH:Games\nBENCH:Empty\nBENCH:Games\nOFFLINE:Escape\nRTEST:\n", -1, TRUE, "typed assign path") ||
	    !expectRepositoriesFile(initialRepositories, "offline path draft" ) ||
	    !gameEditKey(io, 0x45, 0) || !waitForGameEditClose(screen, repositoriesTitle) ||
	    !expectRepositoriesFile(initialRepositories, "Escape"))
		return FALSE;
	puts("PASS: ASL kept the typed RTEST: assign in the canceled draft");

	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, state, initialRepositories, -1, FALSE, "reopen after Escape"))
		return FALSE;
	list = &state->control[RP_LIST];
	if (!click(io, screen, list->x + list->width / 3,
	    list->y + 2 + state->window.fontHeight / 2) ||
	    !expectRepositoryState(screen, state, initialRepositories, 0, FALSE, "select row for Remove") ||
	    !answerLocationRemoval(io, screen, state, REMOVAL_WITHOUT_BACKUP) ||
	    !expectRepositoryState(screen, state, afterRemove, -1, FALSE, "Remove without backup") ||
	    !useRepositoryPicker(io, screen, state, PICK_FIXTURE_DRAWER) ||
	    !expectRepositoryState(screen, state,
		"BENCH:Empty\nBENCH:Games\nLauncherTest:Added\n", -1, TRUE, "rebuild saved draft") ||
	    !typeRepositoryPath(io, screen, state, "OFFLINE:Archive") ||
	    !expectRepositoryState(screen, state, consolidatedSavedRepositories, -1, TRUE, "typed offline path") ||
	    !expectRepositoriesFile(initialRepositories, "before Save") ||
	    !expectRepositoryPrimaryState(state, FALSE, "saved locations are present") ||
	    !repositoryGamesAreUnscanned())
		return FALSE;
	puts("PASS: the enabled primary action reflects the typed saved locations");
	if (!clickRepositoryControl(io, screen, state, RP_SCAN) ||
	    !waitForGameEditClose(screen, repositoriesTitle) ||
	    !expectRepositoriesFile(consolidatedSavedRepositories, "Save & Scan") ||
	    !dismissOfflineRepositoryWarning(io, screen) ||
	    !waitForSavedList(addedGameTitle) || !waitForSavedList(existingGameTitle) ||
	    !expectRepositoryScanStatus("The scan did not finish.\n"))
		return FALSE;
	puts("PASS: Save & Scan persisted typed paths, reported an offline location, and saved accessible games");
	return exitWorkflow(io, screen);
}

static BOOL exerciseRepositories(struct IOStdReq *io, struct Screen *screen)
{
	struct RepositoryState state;
	if (!waitForRepositoriesMenu(screen))
		return FALSE;
	if (hasScanDialog(screen))
		return exerciseConsolidatedRepositories(io, screen, &state);
	if (!expectRepositoriesFile(initialRepositories, "startup") ||
	    !exerciseRepositoryCancel(io, screen, &state) ||
	    !exerciseRepositorySave(io, screen, &state) || !repositoryGamesAreUnscanned())
		return FALSE;
	/* Keep the typed volume offline until Save. Scan a missing drawer
	 * under the assign so only launcher's scan error needs dismissal. */
	if (SystemTags("C:Assign OFFLINE: LauncherTest:", TAG_DONE) != 0)
	{
		puts("FAIL: could not assign the offline fixture volume before Scan");
		return FALSE;
	}
	if (!dismissOfflineRepository(io, screen) || !waitForSavedList(addedGameTitle) ||
	    !waitForSavedList(existingGameTitle))
		return FALSE;
	puts("PASS: picker, typed paths, selection and Remove, Cancel, Save, and Save followed by scan");
	return exitWorkflow(io, screen);
}

static BOOL exerciseRepositoriesRestart(struct IOStdReq *io, struct Screen *screen)
{
	struct RepositoryState state;
	if (!waitForRepositoriesMenu(screen))
		return FALSE;
	if (hasScanDialog(screen))
	{
		if (!openRepositoriesEditor(io, screen) ||
		    !expectRepositoryState(screen, &state, consolidatedSavedRepositories, -1, FALSE, "application restart") ||
		    !typeRepositoryPath(io, screen, &state, "OFFLINE:AfterRestart") ||
		    !expectRepositoryState(screen, &state,
			"BENCH:Empty\nBENCH:Games\nLauncherTest:Added\nOFFLINE:Archive\nOFFLINE:AfterRestart\n",
			-1, TRUE, "post-restart draft edit") ||
		    !click(io, screen, state.window.left + 5, state.window.top + state.window.borderTop / 2) ||
		    !waitForGameEditClose(screen, repositoriesTitle) ||
		    !expectRepositoriesFile(consolidatedSavedRepositories, "editor Close"))
			return FALSE;
		puts("PASS: restart restored saved rows and closing the editor discarded the new draft");
		return exitWorkflow(io, screen);
	}
	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, &state, savedRepositories, -1, FALSE, "application restart") ||
	    !typeRepositoryPath(io, screen, &state, "OFFLINE:AfterRestart") ||
	    !expectRepositoryState(screen, &state, "BENCH:Empty\nBENCH:Games\nLauncherTest:Added\nRTEST:\n"
		"OFFLINE:Archive\nOFFLINE:AfterRestart\n", -1, TRUE, "post-restart draft edit") ||
	    !click(io, screen, state.window.left + 5, state.window.top + state.window.borderTop / 2) ||
	    !waitForGameEditClose(screen, repositoriesTitle) || !expectRepositoriesFile(savedRepositories, "editor Close"))
		return FALSE;
	puts("PASS: restart loaded the saved rows and the close gadget discarded new edits");
	return exitWorkflow(io, screen);
}

#endif
#endif
