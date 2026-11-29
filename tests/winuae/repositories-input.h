#ifndef GAMELAUNCH_REPOSITORIES_INPUT_H
#define GAMELAUNCH_REPOSITORIES_INPUT_H

enum { RP_LIST, RP_DRAWER, RP_PATH, RP_REMOVE, RP_SAVE, RP_CANCEL, RP_SCAN, RP_CONTROLS };
static const char repositoryGeometryFile[] = "GameLaunchTest:repository-controls.txt";
static const char pathCancelFile[] = "GameLaunchTest:repository-path-cancel.txt";

#ifdef GAMELAUNCH_REPOSITORY_GEOMETRY

/* Record the disposable build's actual layout and ListBrowser state. */
static Object *repositoryButtons[REPO_PATH_CANCEL + 1];

static Object *rememberRepositoryButton(Object *button, ULONG id)
{
	repositoryButtons[id] = button;
	return button;
}

#undef Button
#define Button(text, id) rememberRepositoryButton( \
	ButtonObject, GA_Text, text, GA_ID, id, GA_RelVerify, TRUE, End, id)
#define newNativeButton(text, id) rememberRepositoryButton(newNativeButton(text, id), id)

static void recordRepositoryGeometry(struct Window *window, Object *browser, Object *remove,
	Object *scan, const struct List *rows)
{
	const Object *controls[RP_CONTROLS] = { browser, repositoryButtons[REPO_DRAWER],
		repositoryButtons[REPO_BY_PATH], remove, repositoryButtons[REPO_SAVE],
		repositoryButtons[REPO_CANCEL], scan };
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
		FILE *trace = fopen("GameLaunchTest:repository-geometry.log", "a");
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

static void recordPathCancel(struct Window *window)
{
	const struct Gadget *button = (const struct Gadget *)repositoryButtons[REPO_PATH_CANCEL];
	FILE *file = fopen(pathCancelFile, "w");
	if (file)
	{
		fprintf(file, "%d %d\n", window->LeftEdge + button->LeftEdge + button->Width / 2,
			window->TopEdge + button->TopEdge + button->Height / 2);
		fclose(file);
	}
}

#else

static const char repositoriesTitle[] = "Drawers to Scan";
static const char drawerPickerTitle[] = "Choose a Scan Drawer";
static const char repositoryPathTitle[] = "Enter a Scan Drawer Path";

static BOOL captureRepositoryFrame(const char *path, const char *title)
{
	BPTR helper = Lock("GameLaunchTest:snapshot-frame", ACCESS_READ);
	if (!helper)
		return TRUE;
	UnLock(helper);
	char command[192];
	snprintf(command, sizeof(command), "GameLaunchTest:snapshot-frame %s ACTIVE \"%s\"", path, title);
	return SystemTags(command, TAG_DONE) == 0;
}

static const char initialRepositories[] = "BENCH:Games\nBENCH:Empty\nBENCH:Games\n";
static const char savedRepositories[] = "BENCH:Empty\nBENCH:Games\nGameLaunchTest:Added\nRTEST:\nOFFLINE:Archive\n";
static const char consolidatedSavedRepositories[] = "BENCH:Empty\nBENCH:Games\nGameLaunchTest:Added\n";
static const char addedGameTitle[] = "Added Repository Game";
static const char existingGameTitle[] = "Existing Repository Game";

struct RepositoryControl { int x, y, width, height, disabled; };
struct RepositoryState
{
	struct WindowState window;
	struct RepositoryControl control[RP_CONTROLS];
};

static BOOL dismissOfflineRepository(struct IOStdReq *io, struct Screen *screen);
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
	    !strncmp(window->Title, "GameLaunch", sizeof("GameLaunch") - 1))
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
				captured = captureRepositoryFrame("GameLaunchTest:drawers-to-scan-initial.ppm", repositoriesTitle);
			puts(unified ? "PASS: Right Amiga+R opened Drawers to Scan" :
			     "PASS: Right Amiga+E opened Drawers to Scan");
			return TRUE;
		}
		if (snapshotWindow(screen, &dialog, "GameLaunch Error"))
		{
			puts("FAIL: the active Scan Drawers shortcut opened GameLaunch Error");
			return FALSE;
		}
		Delay(GAME_EDIT_POLL_TICKS);
	}
	puts("FAIL: the active Scan Drawers shortcut did not open Drawers to Scan");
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
		FILE *file = fopen("GameLaunchTest:repos.prefs", "rb");
		matches = file && readRepositoryContents(file, expected);
		if (file)
			fclose(file);
		if (!matches)
			Delay(1);
	}
	if (!matches)
		printf("FAIL: repos.prefs did not have the expected bytes after %s\n", stage);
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
		(!state->control[RP_SCAN].width ||
		 state->control[RP_SCAN].disabled == (expected[0] == '\0')) &&
		readRepositoryContents(file, expected);
	fclose(file);
	if (valid && appended)
	{
		unsigned long rows = 0;
		for (const char *at = expected; *at; at++)
			rows += *at == '\n';
		/* These fixture rows have uniform height. All prop values use pixels. */
		unsigned long rowHeight = rows ? total / rows : 0;
		valid = rowHeight && top <= total - rowHeight && total - top <= visible;
	}
	return valid;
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
				capturedPopulated = captureRepositoryFrame("GameLaunchTest:drawers-to-scan-populated.ppm",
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
	    controls[RP_DRAWER].y != controls[RP_PATH].y || controls[RP_PATH].y != controls[RP_REMOVE].y ||
	    controls[RP_DRAWER].x + controls[RP_DRAWER].width > controls[RP_PATH].x ||
	    controls[RP_PATH].x + controls[RP_PATH].width > controls[RP_REMOVE].x ||
	    controls[RP_REMOVE].y + controls[RP_REMOVE].height > controls[RP_SAVE].y ||
	    controls[RP_SAVE].y != controls[RP_CANCEL].y ||
	    controls[RP_SAVE].x + controls[RP_SAVE].width > controls[RP_CANCEL].x ||
	    (controls[RP_SCAN].width &&
	     (controls[RP_SCAN].y != controls[RP_SAVE].y ||
	      controls[RP_SAVE].x + controls[RP_SAVE].width > controls[RP_SCAN].x ||
	      controls[RP_SCAN].x + controls[RP_SCAN].width > controls[RP_CANCEL].x)))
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
	if (!strcmp(drawer, "GameLaunchTest:"))
		return TRUE;

	/* The volume order can vary with the guest. Navigate to the fixture volume by name. */
	return enterPickerDrawer(io, screen, x, y, drawer, "GameLaunchTest:");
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
		captured = captureRepositoryFrame("GameLaunchTest:drawer-picker.ppm", drawerPickerTitle);
	char drawer[256];
	WORD x, y;
	const char *expected = action == PICK_CURRENT_DRAWER ? "GameLaunchTest:Added" : "";
	if (!snapshotDrawerField(screen, drawer, sizeof(drawer), &x, &y) || strcmp(drawer, expected))
	{
		printf("FAIL: initial Drawer should contain '%s'\n", expected);
		return FALSE;
	}
	if (action == PICK_FIXTURE_DRAWER)
	{
		if (!chooseFixtureVolume(io, screen, &picker))
			return FALSE;
		if (!waitForPickerDrawer(screen, &picker, "GameLaunchTest:", drawer, sizeof(drawer), &x, &y))
		{
			printf("FAIL: the fixture volume did not settle at GameLaunchTest: (Drawer '%s')\n", drawer);
			return FALSE;
		}
		if (!enterPickerDrawer(io, screen, x, y, drawer, "GameLaunchTest:Added"))
			return FALSE;
		if (!waitForPickerDrawer(screen, &picker, "GameLaunchTest:Added", drawer, sizeof(drawer), &x, &y))
		{
			printf("FAIL: ASL Drawer did not settle at GameLaunchTest:Added (Drawer '%s')\n", drawer);
			return FALSE;
		}
		puts("PASS: ASL Drawer reached GameLaunchTest:Added after keyboard input");
	}
	int buttonX = action == PICK_CANCEL ? picker.width * 8 / 9 : picker.width / 9;
	return click(io, screen, picker.left + buttonX, picker.top + picker.height - picker.borderBottom - 8) &&
		waitForGameEditClose(screen, drawerPickerTitle);
}

static BOOL cancelPickerWithUnavailableDrawer(struct IOStdReq *io, struct Screen *screen,
	const struct RepositoryState *state)
{
	if (!Rename("GameLaunchTest:Added", "GameLaunchTest:RemovedAdded"))
	{
		puts("FAIL: could not move the remembered fixture drawer out of the way");
		return FALSE;
	}
	BOOL cancelled = useRepositoryPicker(io, screen, state, PICK_CANCEL);
	if (!Rename("GameLaunchTest:RemovedAdded", "GameLaunchTest:Added"))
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
	remove(pathCancelFile);
	if (!clickRepositoryControl(io, screen, state, RP_PATH) ||
	    !waitForRepositoryWindow(screen, repositoryPathTitle, path))
		return FALSE;
	if (!captured)
		captured = captureRepositoryFrame("GameLaunchTest:enter-path.ppm", repositoryPathTitle);
	return TRUE;
}

static BOOL typeRepositoryPath(struct IOStdReq *io, struct Screen *screen,
	const struct RepositoryState *state, const char *text)
{
	struct WindowState path;
	return openRepositoryPath(io, screen, state, &path) &&
		typeGameEditText(io, text) && gameEditKey(io, KEY_RETURN, 0) &&
		waitForGameEditClose(screen, repositoryPathTitle);
}

static BOOL cancelRepositoryPaths(struct IOStdReq *io, struct Screen *screen,
	const struct RepositoryState *state)
{
	struct WindowState path;
	if (!openRepositoryPath(io, screen, state, &path) ||
	    !typeGameEditText(io, "OFFLINE:Cancel") || !gameEditKey(io, 0x42, 0))
		return FALSE;
	Delay(8);
	if (!snapshotWindow(screen, &path, repositoryPathTitle))
	{
		puts("FAIL: Tab submitted the repository path");
		return FALSE;
	}
	/* The parent editor's close gadget is left of the narrower path window. */
	if (!click(io, screen, state->window.left + 5,
	    state->window.top + state->window.borderTop / 2))
		return FALSE;
	Delay(8);
	FILE *file = fopen(pathCancelFile, "r");
	int x, y;
	BOOL ready = file && fscanf(file, "%d %d", &x, &y) == 2;
	if (file)
		fclose(file);
	if (!ready || !snapshotWindow(screen, &path, repositoryPathTitle) ||
	    !click(io, screen, x, y) || !waitForGameEditClose(screen, repositoryPathTitle))
		return FALSE;
	if (!openRepositoryPath(io, screen, state, &path) ||
	    !typeGameEditText(io, "OFFLINE:Escape") || !gameEditKey(io, 0x45, 0) ||
	    !waitForGameEditClose(screen, repositoryPathTitle))
		return FALSE;
	return openRepositoryPath(io, screen, state, &path) && typeGameEditText(io, "OFFLINE:Close") &&
		click(io, screen, path.left + 5, path.top + path.borderTop / 2) &&
		waitForGameEditClose(screen, repositoryPathTitle);
}

static BOOL repositoryGamesAreUnscanned(void)
{
	FILE *file = fopen("GameLaunchTest:gameslist.csv", "r");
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

static BOOL exerciseRepositoryCancel(struct IOStdReq *io, struct Screen *screen, struct RepositoryState *state)
{
	const char afterPicker[] = "BENCH:Games\nBENCH:Empty\nBENCH:Games\nGameLaunchTest:Added\n";
	const char afterRemembered[] = "BENCH:Games\nBENCH:Empty\nBENCH:Games\nGameLaunchTest:Added\nGameLaunchTest:Added\n";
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
	    !expectRepositoryState(screen, state, "BENCH:Empty\nBENCH:Games\nGameLaunchTest:Added\n", -1, TRUE, "new editor picker") ||
	    !typeRepositoryPath(io, screen, state, "RTEST:") ||
	    !expectRepositoryState(screen, state, "BENCH:Empty\nBENCH:Games\nGameLaunchTest:Added\nRTEST:\n", -1, TRUE, "assign via Return") ||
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
	const char afterPicker[] = "BENCH:Games\nBENCH:Empty\nBENCH:Games\nGameLaunchTest:Added\n";
	const char afterRemove[] = "BENCH:Empty\nBENCH:Games\n";
	const struct RepositoryControl *list;
	if (!expectRepositoriesFile(initialRepositories, "startup") ||
	    !openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, state, initialRepositories, -1, FALSE, "startup" ) ||
	    !checkRepositoryLayout(screen, state) ||
	    !useRepositoryPicker(io, screen, state, PICK_CANCEL) ||
	    !expectRepositoryState(screen, state, initialRepositories, -1, FALSE, "drawer picker Cancel") ||
	    !useRepositoryPicker(io, screen, state, PICK_FIXTURE_DRAWER) ||
	    !expectRepositoryState(screen, state, afterPicker, -1, TRUE, "Add Drawer") ||
	    !expectRepositoriesFile(initialRepositories, "unsaved Add Drawer" ) ||
	    !clickRepositoryControl(io, screen, state, RP_CANCEL) ||
	    !waitForGameEditClose(screen, repositoriesTitle) ||
	    !expectRepositoriesFile(initialRepositories, "Cancel"))
		return FALSE;

	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, state, initialRepositories, -1, FALSE, "reopen after Cancel") ||
	    !typeRepositoryPath(io, screen, state, "OFFLINE:Escape") ||
	    !expectRepositoryState(screen, state,
		"BENCH:Games\nBENCH:Empty\nBENCH:Games\nOFFLINE:Escape\n", -1, TRUE, "offline path draft") ||
	    !expectRepositoriesFile(initialRepositories, "offline path draft" ) ||
	    !gameEditKey(io, 0x45, 0) || !waitForGameEditClose(screen, repositoriesTitle) ||
	    !expectRepositoriesFile(initialRepositories, "Escape"))
		return FALSE;

	if (!openRepositoriesEditor(io, screen) ||
	    !expectRepositoryState(screen, state, initialRepositories, -1, FALSE, "reopen after Escape"))
		return FALSE;
	list = &state->control[RP_LIST];
	if (!click(io, screen, list->x + list->width / 3,
	    list->y + 2 + state->window.fontHeight / 2) ||
	    !expectRepositoryState(screen, state, initialRepositories, 0, FALSE, "select row for Remove") ||
	    !clickRepositoryControl(io, screen, state, RP_REMOVE) ||
	    !expectRepositoryState(screen, state, afterRemove, -1, FALSE, "Remove") ||
	    !useRepositoryPicker(io, screen, state, PICK_FIXTURE_DRAWER) ||
	    !expectRepositoryState(screen, state, consolidatedSavedRepositories, -1, TRUE, "rebuild saved draft") ||
	    !expectRepositoriesFile(initialRepositories, "before Save") ||
	    !clickRepositoryControl(io, screen, state, RP_SAVE) ||
	    !expectRepositoriesFile(consolidatedSavedRepositories, "Save Drawers") ||
	    !expectRepositoryState(screen, state, consolidatedSavedRepositories, -1, TRUE, "Save stays open") ||
	    !repositoryGamesAreUnscanned())
		return FALSE;
	puts("PASS: Save Drawers persisted the exact rows while leaving Scan available in the open editor");
	if (!clickRepositoryControl(io, screen, state, RP_SCAN) ||
	    !waitForGameEditClose(screen, repositoriesTitle) ||
	    !waitForSavedList(addedGameTitle) || !waitForSavedList(existingGameTitle) ||
	    !expectRepositoriesFile(consolidatedSavedRepositories, "Scan"))
		return FALSE;
	puts("PASS: Scan used the displayed saved draft, returned to the game list, and preserved repos.prefs");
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
	 * under the assign so only GameLaunch's scan error needs dismissal. */
	if (SystemTags("C:Assign OFFLINE: GameLaunchTest:", TAG_DONE) != 0)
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
			"BENCH:Empty\nBENCH:Games\nGameLaunchTest:Added\nOFFLINE:AfterRestart\n",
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
	    !expectRepositoryState(screen, &state, "BENCH:Empty\nBENCH:Games\nGameLaunchTest:Added\nRTEST:\n"
		"OFFLINE:Archive\nOFFLINE:AfterRestart\n", -1, TRUE, "post-restart draft edit") ||
	    !click(io, screen, state.window.left + 5, state.window.top + state.window.borderTop / 2) ||
	    !waitForGameEditClose(screen, repositoriesTitle) || !expectRepositoriesFile(savedRepositories, "editor Close"))
		return FALSE;
	puts("PASS: restart loaded the saved rows and the close gadget discarded new edits");
	return exitWorkflow(io, screen);
}

#endif
#endif
