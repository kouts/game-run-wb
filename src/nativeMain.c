#include "formatText.h"

/* ReAction frontend for AmigaOS 3.2. */

#include <limits.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include <clib/alib_protos.h>
#include <devices/inputevent.h>
#include <dos/dosextens.h>
#include <images/bevel.h>
#include <images/label.h>
#include <intuition/intuitionbase.h>
#include <libraries/gadtools.h>
#include <libraries/lowlevel.h>
#include <proto/amigaguide.h>
#include <proto/button.h>
#include <proto/chooser.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>
#include <proto/intuition.h>
#include <proto/label.h>
#include <proto/layout.h>
#include <proto/listbrowser.h>
#include <proto/lowlevel.h>
#include <proto/string.h>
#include <proto/window.h>
#include <proto/wb.h>
#include <reaction/reaction_macros.h>
#include "nativeControls.h"

#include "nativeLocale.h"

#include "launch.h"
#include "metadataImport.h"
#include "shortcuts.h"
#include "nativeGameEdit.h"
#include "nativeListView.h"
#include "nativePreview.h"
#include "nativeRepositories.h"
#include "nativeSettings.h"
#include "nativeStartup.h"
#include "repository.h"
#include "savedListFile.h"
#include "libraryGames.h"
#include "strfuncs.h"
#include "version.h"
#undef SetGadgetAttrs

const char versionTag[] = "\0" VERSION;

struct IntuitionBase *IntuitionBase;
struct Library *WindowBase;
struct Library *LayoutBase;
struct Library *ListBrowserBase;
struct Library *StringBase;
struct Library *ButtonBase;
struct Library *ChooserBase;
struct Library *LabelBase;
struct Library *AslBase;
struct Library *IconBase;
struct Library *WorkbenchBase;
struct Library *LowLevelBase;
struct Library *AmigaGuideBase;

/* The stack size the launcher has always requested, formerly through libnix __stack. */
enum { LAUNCHER_STACK_SIZE = 32768 };

/* Gadget IDs and menu user data share the window's action switch. */
enum WindowAction {
	/* Test drivers rely on the first five gadget IDs. */
	GID_SEARCH = 1, GID_GAMES, GID_LIBRARY, GID_GENRE, GID_CHIPSET,
	/* IDs 6 and 7 belonged to the footer gadgets. Keep the existing menu IDs. */
	CMD_SHOW_ABOUT = 8,
	CMD_OPEN_GUIDE,
	CMD_QUIT,
	CMD_PLAY_SELECTED,
	CMD_EDIT_LAUNCH_OPTIONS,
	CMD_OPEN_GAME_DRAWER,
	CMD_SCAN_LIBRARY,
	CMD_IMPORT_METADATA,
	CMD_ADD_STANDALONE_GAME,
	CMD_EDIT_GAME_INFO,
	CMD_TOGGLE_HIDDEN_ONLY,
	CMD_OPEN_SETTINGS,
	CMD_TOGGLE_DETAILS,
	CMD_REMOVE_STANDALONE_GAME,
	CMD_BACK_UP_GAME_DATA,
	CMD_RESTORE_GAME_DATA
};
enum { KEY_UP = 0x4c, KEY_DOWN = 0x4d, KEY_RIGHT = 0x4e, KEY_LEFT = 0x4f,
	KEY_RETURN = 0x44, KEY_ENTER = 0x43 };
enum { GAME_MENU = 1, GAME_MENU_ITEMS = 4, REMOVE_STANDALONE_ITEM = FULLMENUNUM(2, 2, NOSUB) };

static const char appTitle[] = APP_DISPLAY_NAME;

enum { WINDOW_TITLE_SIZE = sizeof(appTitle) + 3 + GAME_TITLE_CAPACITY };

struct NativeWindow
{
	struct NativeListView list;
	Object *object, *layout;
	struct Window *window;
	struct NativePreview preview;
	Object *status;
	Object *details, *detailsPage;
	Object *detailTextArea;
	ULONG detailsPageShown;
	BOOL detailsShown, searchFocused, hintShown, hasGameSelection, canRemoveStandalone;
	ULONG chipsetWidth, groupChoiceWidth, genreChoiceWidth, searchWidth, textWidthMin;
	const struct NativeScreenshotPreferences *screenshotPreferences;
	char title[WINDOW_TITLE_SIZE];
	char statusText[GAME_TITLE_CAPACITY];
	char detailText[NATIVE_DETAIL_LINES][GAME_TITLE_CAPACITY];
};

struct NativeSession
{
	struct NativeSettings settings;
	struct SavedListSession savedList;
};

static void showError(struct Window *window, const char *message)
{
	showNativeMessage(window, catalogMessage(GLMSG_ALERT_TITLE), catalogMessage(GLMSG_ACKNOWLEDGE_OK), message);
}

static void showAbout(struct Window *window)
{
	char text[640];
	formatText(text, sizeof(text), "%s " APP_VERSION " (" APP_STRINGIFY(RELEASE_DATE) ")\n%s "
		APP_STRINGIFY(APP_TARGET_CPU) "\n%s: " APP_STRINGIFY(SOURCE_REVISION)
		"\n\nGiannis Koutsaftakis\n\n%s", appTitle,
		catalogMessage(GLMSG_ABOUT_CPU_LABEL), catalogMessage(GLMSG_ABOUT_SOURCE_REVISION_LABEL),
		catalogMessage(GLMSG_ABOUT_LICENSE_NOTICE));
	showNativeMessage(window, catalogMessage(GLMSG_ABOUT_TITLE), catalogMessage(GLMSG_ACKNOWLEDGE_OK), text);
}

static BOOL openWorkbenchPath(const char *path)
{
	WorkbenchBase = OpenLibrary("workbench.library", 44);
	if (!WorkbenchBase)
		return FALSE;
	BOOL opened = OpenWorkbenchObject(path, TAG_DONE);
	CloseLibrary(WorkbenchBase);
	WorkbenchBase = NULL;
	return opened;
}

struct WindowBusy
{
	struct Requester requester;
	ULONG idcmp;
};

static BOOL beginWindowBusy(struct Window *window, struct WindowBusy *busy)
{
	InitRequester(&busy->requester);
	if (!Request(&busy->requester, window))
		return FALSE;
	SetWindowPointer(window, WA_BusyPointer, TRUE, TAG_DONE);
	/* The requester blocks gadgets, while input shortcuts can still reach IDCMP. */
	busy->idcmp = window->IDCMPFlags;
	ModifyIDCMP(window, busy->idcmp & ~(IDCMP_RAWKEY | IDCMP_MENUPICK));
	return TRUE;
}

static void endWindowBusy(struct Window *window, struct WindowBusy *busy)
{
	ModifyIDCMP(window, busy->idcmp);
	SetWindowPointer(window, WA_BusyPointer, FALSE, TAG_DONE);
	EndRequest(&busy->requester, window);
}

static void showGuide(struct Window *window)
{
	struct WindowBusy busy;
	if (!beginWindowBusy(window, &busy))
	{
		showError(window, catalogMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		return;
	}
	AmigaGuideBase = OpenLibrary("amigaguide.library", 39);
	BOOL shown = FALSE;
	if (AmigaGuideBase)
	{
		struct NewAmigaGuide request = { 0 };
		request.nag_Name = "PROGDIR:" APP_FILE_STEM ".guide";
		request.nag_Screen = window->WScreen;
		AMIGAGUIDECONTEXT guide = OpenAmigaGuideA(&request, NULL);
		if (guide)
		{
			CloseAmigaGuide(guide);
			shown = TRUE;
		}
		CloseLibrary(AmigaGuideBase);
		AmigaGuideBase = NULL;
	}
	endWindowBusy(window, &busy);
	ActivateWindow(window);
	if (!shown)
		showError(window, catalogMessage(GLMSG_GUIDE_ERROR_OPEN));
}

static void openGameFolder(struct Window *window, const struct GameRecord *game)
{
	if (!game)
	{
		showError(window, catalogMessage(GLMSG_ALERT_SELECTION_REQUIRED));
		return;
	}
	char drawer[GAME_PATH_CAPACITY];
	nativeDrawer(game->path, drawer);
	if (!*drawer)
		strcpy(drawer, "PROGDIR:");
	if (!openWorkbenchPath(drawer))
		showError(window, catalogMessage(GLMSG_GAME_DRAWER_ERROR_OPEN));
}

static void showScanError(struct Window *window, LONG error)
{
	char message[128];
	if (!Fault(error, catalogMessage(GLMSG_SCAN_ERROR_PREFIX), message, sizeof(message)))
		formatText(message, sizeof(message), catalogMessage(GLMSG_SCAN_ERROR_CODE), (long)error);
	showError(window, message);
}

static BOOL reportListSaveResult(struct Window *window, enum SavedListSaveResult saveResult)
{
	if (saveResult == SAVED_LIST_WARN_PROTECTED)
		showError(window, catalogMessage(GLMSG_LIBRARY_ERROR_PROTECTED));
	else if (saveResult == SAVED_LIST_SAVE_FAILED)
		showError(window, catalogMessage(GLMSG_LIBRARY_ERROR_SAVE));
	else if (saveResult == SAVED_LIST_SAVED_CLEANUP_FAILED)
		showError(window, catalogMessage(GLMSG_LIBRARY_ERROR_SAVE_CLEANUP));
	return saveResult == SAVED_LIST_SAVED || saveResult == SAVED_LIST_SAVED_CLEANUP_FAILED;
}

static void saveGameList(struct Window *window, struct SavedListSession *savedList)
{
	reportListSaveResult(window, saveSavedList(savedList));
}

static void drawStatus(struct NativeWindow *ui, const char *text)
{
	setNativeAttribute(ui->status, ui->window, GA_Text, (ULONG)text);
}

static void showScanDrawer(struct NativeWindow *ui, const char *name)
{
	/* button.gadget clips GA_Text to the current gadget width. */
	formatText(ui->statusText, sizeof(ui->statusText), catalogMessage(GLMSG_SCAN_STATUS_DRAWER), name);
	drawStatus(ui, ui->statusText);
}

struct ScanFeedback
{
	struct NativeWindow *ui;
	ULONG lastUpdate;
};

static ULONG scanStatusTime(void)
{
	ULONG seconds, micros;
	CurrentTime(&seconds, &micros);
	/* Unsigned differences remain valid when this 32-bit timestamp wraps. */
	return seconds * 1000000UL + micros;
}

static void scanDrawerProgress(void *context, const char *name)
{
	struct ScanFeedback *feedback = context;
	ULONG now = scanStatusTime();
	if (now - feedback->lastUpdate < 1000000UL)
		return;
	feedback->lastUpdate = now;
	showScanDrawer(feedback->ui, name);
}

static BOOL refreshList(struct NativeWindow *ui, enum GameListEvent event, const struct GameRecord *edited);

static BOOL scanSelectedRepository(struct NativeWindow *ui, struct NativeSession *session)
{
	struct Window *window = ui->window;
	struct RepositoryDraft draft = {0};
	if (!chooseNativeScanDrawers(window, &draft, session->savedList.repositories))
		return TRUE;

	struct WindowBusy busy;
	if (!beginWindowBusy(window, &busy))
	{
		discardRepositoryDraft(&draft);
		showScanError(window, ERROR_NO_FREE_STORE);
		drawStatus(ui, catalogMessage(GLMSG_SCAN_STATUS_INCOMPLETE));
		return TRUE;
	}
	if (!draft.first)
		drawStatus(ui, catalogMessage(GLMSG_LIBRARY_STATUS_SAVING));
	/* Show the first visited drawer, then throttle redraws. */
	struct ScanFeedback feedback = { ui, scanStatusTime() - 1000000UL };
	const struct RepositoryScanProgress progress = { scanDrawerProgress, &feedback };
	/* Missing volumes are reported with the other scan errors after trying every location. */
	struct Process *process = (struct Process *)FindTask(NULL);
	APTR oldWindow = process->pr_WindowPtr;
	process->pr_WindowPtr = (APTR)~0UL;
	struct RepositoryScanResult result = scanAndSaveRepositories(&session->savedList, &draft, &progress);
	process->pr_WindowPtr = oldWindow;
	endWindowBusy(window, &busy);
	discardRepositoryDraft(&draft);
	if (result.error)
		showScanError(window, result.error);
	BOOL saved = reportListSaveResult(window, result.save);
	if (!refreshList(ui, GAME_LIST_RELOAD, NULL))
		return FALSE;
	forgetRemovedGames();
	if (!saved)
		drawStatus(ui, catalogMessage(GLMSG_SCAN_STATUS_SAVE_FAILED));
	else if (result.error)
		drawStatus(ui, catalogMessage(GLMSG_SCAN_STATUS_INCOMPLETE));
	else if (result.save == SAVED_LIST_SAVED_CLEANUP_FAILED)
		drawStatus(ui, catalogMessage(GLMSG_LIBRARY_ERROR_SAVE_CLEANUP));
	else if (session->savedList.repositories)
	{
		char text[sizeof(ui->statusText)];
		const char *message;
		if (result.added > 1)
		{
			formatText(text, sizeof(text), catalogMessage(GLMSG_SCAN_STATUS_ADDED_MANY), (long)result.added);
			message = text;
		}
		else
			message = catalogMessage(result.added ? GLMSG_SCAN_STATUS_ADDED_ONE : GLMSG_SCAN_STATUS_ADDED_NONE);
		showNativeMessage(window, catalogMessage(GLMSG_SCAN_DRAWERS_TITLE), catalogMessage(GLMSG_ACKNOWLEDGE_OK),
			message);
	}
	return TRUE;
}

/* Import catalogue metadata, or restore a game data backup. Both fill gaps through one library save. */
static BOOL importSelectedMetadata(struct NativeWindow *ui, struct SavedListSession *session, BOOL restore)
{
	struct Window *window = ui->window;
	const char *title = catalogMessage(restore ? GLMSG_RESTORE_TITLE : GLMSG_METADATA_IMPORT_TITLE);
	enum CatalogMessageId readError = restore ? GLMSG_RESTORE_ERROR_READ : GLMSG_METADATA_IMPORT_ERROR_READ;
	char path[GAME_PATH_CAPACITY];
	enum NativeFilePickResult picked = pickNativeFile(window, title, "", path);
	if (picked != NATIVE_FILE_CHOSEN)
	{
		if (picked != NATIVE_FILE_CANCELLED)
			showError(window, catalogMessage(picked == NATIVE_FILE_NO_MEMORY ?
				GLMSG_ALERT_RESOURCE_UNAVAILABLE : readError));
		return TRUE;
	}
	struct WindowBusy busy;
	if (!beginWindowBusy(window, &busy))
	{
		showError(window, catalogMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		return TRUE;
	}

	struct Process *process = (struct Process *)FindTask(NULL);
	APTR previousRequesterWindow = process->pr_WindowPtr;
	process->pr_WindowPtr = (APTR)~0UL;
	struct MetadataImportResult result = importGameData(session, path, restore);
	process->pr_WindowPtr = previousRequesterWindow;
	endWindowBusy(window, &busy);
	if (result.error)
	{
		showError(window, catalogMessage(result.error == ERROR_NO_FREE_STORE ?
			GLMSG_ALERT_RESOURCE_UNAVAILABLE : readError));
		return TRUE;
	}
	if (result.save != SAVED_LIST_SAVED && result.save != SAVED_LIST_SAVED_CLEANUP_FAILED)
	{
		reportListSaveResult(window, result.save == SAVED_LIST_PROTECTED ?
			SAVED_LIST_WARN_PROTECTED : result.save);
		return TRUE;
	}
	BOOL refreshed = refreshList(ui, GAME_LIST_RELOAD, NULL);
	if (!refreshed)
		return FALSE;

	char text[sizeof(ui->statusText)], warning[sizeof(ui->statusText) * 2];
	enum CatalogMessageId id = result.updated > 1 ? GLMSG_METADATA_IMPORT_MANY :
		(result.updated ? GLMSG_METADATA_IMPORT_ONE : GLMSG_METADATA_IMPORT_NONE);
	const char *message = catalogMessage(id);
	if (result.updated > 1)
	{
		formatText(text, sizeof(text), message, (long)result.updated);
		message = text;
	}
	if (result.save == SAVED_LIST_SAVED_CLEANUP_FAILED)
	{
		formatText(warning, sizeof(warning), "%s\n%s", message, catalogMessage(GLMSG_LIBRARY_ERROR_SAVE_CLEANUP));
		message = warning;
	}
	showNativeMessage(window, title, catalogMessage(GLMSG_ACKNOWLEDGE_OK), message);
	return TRUE;
}

/* Write every active game to a chosen file. Only a closed backup reports success. */
static BOOL backUpGameData(struct Window *window)
{
	const char *title = catalogMessage(GLMSG_BACKUP_TITLE);
	char path[GAME_PATH_CAPACITY], text[GAME_TITLE_CAPACITY];
	enum NativeFilePickResult picked = pickNativeFile(window, title, "", path);
	if (picked == NATIVE_FILE_CANCELLED)
		return FALSE;
	long games = picked == NATIVE_FILE_CHOSEN ? writeGameDataBackup(path) : -1;
	if (games < 0)
	{
		showError(window, catalogMessage(GLMSG_BACKUP_ERROR_WRITE));
		return FALSE;
	}
	formatText(text, sizeof(text), catalogMessage(games == 1 ? GLMSG_BACKUP_ONE : GLMSG_BACKUP_MANY), games);
	showNativeMessage(window, title, catalogMessage(GLMSG_ACKNOWLEDGE_OK), text);
	return TRUE;
}

static BOOL removeSelectedStandalone(struct NativeWindow *ui, struct NativeSession *session)
{
	struct GameRecord *game = nativeListSelection(&ui->list);
	if (!game || !gameIsStandalone(game))
		return TRUE;
	char title[GAME_TITLE_CAPACITY], message[GAME_TITLE_CAPACITY + 64], buttons[80];
	formatText(message, sizeof(message), catalogMessage(GLMSG_STANDALONE_REMOVE_CONFIRM),
		gameListTitle(game, title, sizeof(title)));
	formatText(buttons, sizeof(buttons), "%s|%s", catalogMessage(GLMSG_SCAN_DRAWERS_REMOVE),
		catalogMessage(GLMSG_SETTINGS_AND_DRAWERS_CANCEL));
	const char *separator = strchr(buttons, '|');
	const char *choices = separator && separator[1] ? buttons : "Remove|Cancel";
	if (!askNativeMessage(ui->window, appTitle, choices, message))
		return TRUE;

	enum SavedListSaveResult saved = saveRemovedStandaloneGame(&session->savedList, game);
	if (saved == SAVED_LIST_SAVED || saved == SAVED_LIST_SAVED_CLEANUP_FAILED)
	{
		/* The attached ListBrowser nodes still borrow this game's title. */
		game->deleted = GAME_SCAN_UNSEEN;
		if (!refreshList(ui, GAME_LIST_RELOAD, NULL))
			return FALSE;
		forgetRemovedGames();
	}
	reportListSaveResult(ui->window, saved);
	return TRUE;
}

struct LaunchFeedback
{
	struct Window *window;
	struct SavedListSession *savedList;
};

static void saveLaunchStats(void *context)
{
	const struct LaunchFeedback *feedback = context;
	saveGameList(feedback->window, feedback->savedList);
}

static void showLaunchBusy(void *context, BOOL busy)
{
	const struct LaunchFeedback *feedback = context;
	SetWindowPointer(feedback->window, WA_BusyPointer, busy, TAG_DONE);
}

static BOOL launchGame(struct Window *window, struct GameRecord *game, struct NativeSession *session)
{
	struct LaunchFeedback feedback = { .window = window, .savedList = &session->savedList };
	const struct LaunchHooks hooks = { saveLaunchStats, showLaunchBusy, &feedback };
	struct LaunchResult result = dispatchGame(game, session->settings.saveStatsOnExit, &hooks);
	if (result.status != LAUNCH_SUCCEEDED)
		showError(window, catalogMessage(result.status == LAUNCH_MISSING ?
			GLMSG_GAME_FILE_ERROR_ACCESS : GLMSG_LAUNCH_ERROR_START));
	return result.saveOnExit;
}

static void disposeObjects(Object **objects, size_t count)
{
	for (size_t i = 0; i < count; i++)
		if (objects[i])
			DisposeObject(objects[i]);
}

enum { DETAILS_PROMPT, DETAILS_GAME, DETAILS_NONE };
enum { DETAILS_TOP_SPACING = 6 };

static BOOL libraryEmpty(void)
{
	for (const struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
		if (gameIsActive(game))
			return FALSE;
	return TRUE;
}

static ULONG detailsPageForSelection(const struct NativeWindow *ui, const struct GameRecord *game)
{
	if (game)
		return DETAILS_GAME;
	if (!ui->window)
		return DETAILS_NONE; /* The saved library has not been loaded yet. */
	if (nativeListCount(&ui->list))
		return DETAILS_PROMPT;
	return DETAILS_NONE;
}

/* OM_UPDATE redraws the pane when the page changes. */
static void showDetailsPage(struct NativeWindow *ui, ULONG page)
{
	if (!ui->detailsPage || ui->detailsPageShown == page)
		return;
	ui->detailsPageShown = page;
	struct TagItem tags[] = { { PAGE_Current, page }, { TAG_DONE, 0 } };
	if (ui->window)
		DoGadgetMethod((struct Gadget *)ui->detailsPage, ui->window, NULL, OM_UPDATE, tags, NULL, 0);
	else
		SetAttrsA(ui->detailsPage, tags);
}

/* The details strip shows the cached row fields and reads no files. */
static void showDetailsText(struct NativeWindow *ui, const struct GameRecord *game)
{
	for (int line = 0; line < NATIVE_DETAIL_LINES; line++)
		ui->detailText[line][0] = '\0';
	if (game)
	{
		char buffer[GAME_TITLE_CAPACITY];
		copyText(ui->detailText[0], gameListTitle(game, buffer, sizeof(buffer)), sizeof(ui->detailText[0]));
		int line = NATIVE_DETAIL_GENRE_LINE;
		formatText(ui->detailText[line++], GAME_TITLE_CAPACITY, catalogMessage(GLMSG_DETAILS_GENRE),
			nativeGenreLabel(&ui->list, game->genre));
		if (game->chipset[0])
			formatText(ui->detailText[line++], GAME_TITLE_CAPACITY, catalogMessage(GLMSG_DETAILS_CHIPSET),
				game->chipset);
		if (game->year > 0)
			formatText(ui->detailText[line++], GAME_TITLE_CAPACITY, catalogMessage(GLMSG_DETAILS_YEAR),
				(long)game->year);
		if (game->players > 0)
			formatText(ui->detailText[line++], GAME_TITLE_CAPACITY, catalogMessage(GLMSG_DETAILS_PLAYERS),
				(long)game->players);
	}
	/* Draw only when the game page is already visible. */
	struct Window *window = game && ui->detailsPageShown == DETAILS_GAME ? ui->window : NULL;
	if (window && ui->detailTextArea)
		redrawNativePreviewGadget(ui->detailTextArea, window);
}

/* Show the game page before loading its preview, and release the preview before leaving. */
static void showSelectedDetails(struct NativeWindow *ui, const struct GameRecord *game)
{
	if (game)
	{
		showDetailsText(ui, game);
		showDetailsPage(ui, DETAILS_GAME);
		fitNativePreview(&ui->preview, ui->window, ui->layout, ui->list.games);
	}
	if (game || ui->detailsPageShown == DETAILS_GAME)
		updateNativePreview(&ui->preview, ui->window, game);
	if (!game)
		showDetailsPage(ui, detailsPageForSelection(ui, NULL));
}

/* WA_Title keeps the pointer, so the selected title is formatted into the window's buffer. */
static void showGame(struct NativeWindow *ui, const struct GameRecord *game)
{
	if (game)
	{
		char buffer[GAME_TITLE_CAPACITY];
		formatText(ui->title, sizeof(ui->title), "%s - %s", appTitle,
			gameListTitle(game, buffer, sizeof(buffer)));
		SetAttrs(ui->object, WA_Title, ui->title, TAG_DONE);
	}
	else
		SetAttrs(ui->object, WA_Title, appTitle, TAG_DONE);
	struct GameListCommands commands = gameListCommands(game);
	if (commands.gameCommands != ui->hasGameSelection)
	{
		ui->hasGameSelection = commands.gameCommands;
		for (UWORD item = FULLMENUNUM(GAME_MENU, 0, NOSUB);
		     item < FULLMENUNUM(GAME_MENU, GAME_MENU_ITEMS, NOSUB); item += SHIFTITEM(1))
		{
			if (commands.gameCommands)
				OnMenu(ui->window, item);
			else
				OffMenu(ui->window, item);
		}
	}
	if (commands.removeStandalone != ui->canRemoveStandalone)
	{
		ui->canRemoveStandalone = commands.removeStandalone;
		if (commands.removeStandalone)
			OnMenu(ui->window, REMOVE_STANDALONE_ITEM);
		else
			OffMenu(ui->window, REMOVE_STANDALONE_ITEM);
	}
	if (ui->detailsShown)
		showSelectedDetails(ui, game);
}

static void showGameCount(struct NativeWindow *ui)
{
	ULONG count = nativeListCount(&ui->list);
	if (count)
		formatText(ui->statusText, sizeof(ui->statusText), catalogMessage(GLMSG_LIBRARY_STATUS_VISIBLE_COUNT), (long)count);
	else
		copyText(ui->statusText, catalogMessage(libraryEmpty() ? GLMSG_LIBRARY_STATUS_EMPTY : GLMSG_LIBRARY_STATUS_NO_MATCHES),
			sizeof(ui->statusText));
	ui->hintShown = FALSE;
	drawStatus(ui, ui->statusText);
}

/* Explain why a query below the live search threshold has not applied. */
static void showSearchHint(struct NativeWindow *ui)
{
	BOOL hint = FALSE;
	if (!ui->list.state.searchOnEnter)
	{
		size_t length = strlen(nativeStringValue(ui->list.search));
		hint = length > 0 && length < MIN_TITLE_FILTER_CHARS;
	}
	if (hint == ui->hintShown)
		return;
	if (hint)
	{
		ui->hintShown = TRUE;
		drawStatus(ui, catalogMessage(GLMSG_LIBRARY_SEARCH_LIVE_HINT));
	}
	else
		showGameCount(ui);
}

static BOOL refreshList(struct NativeWindow *ui, enum GameListEvent event, const struct GameRecord *edited)
{
	enum NativeListUpdate updated = updateNativeList(&ui->list, ui->window, event, edited);
	if (updated == NATIVE_LIST_ERROR)
		return FALSE;
	if (updated == NATIVE_LIST_REFRESHED)
	{
		showGameCount(ui);
		showGame(ui, nativeListSelection(&ui->list));
	}
	return TRUE;
}

#define LayoutChild(child) LAYOUT_AddChild, (ULONG)(child), CHILD_NoDispose, TRUE
static Object *newOwnedLayout(ULONG reserved, ...);

static Object *newDetailsPage(struct NativeWindow *ui, struct Screen *screen, ULONG page)
{
	Object *metadata = newNativeDetailText(&ui->preview, screen, ui->detailText);
	Object *game = newOwnedLayout(0,
		LAYOUT_TopSpacing, DETAILS_TOP_SPACING,
		LAYOUT_InnerSpacing, 6,
		LayoutChild(metadata), CHILD_MinWidth, ui->textWidthMin,
		TAG_DONE
	);
	Object *promptText = newTextLine(catalogMessage(GLMSG_DETAILS_EMPTY), NATIVE_TEXT_CENTER);
	/* A long translated prompt can be clipped within the window. */
	Object *prompt = newOwnedLayout(0,
		LAYOUT_Orientation, LAYOUT_ORIENT_VERT,
		LAYOUT_TopSpacing, DETAILS_TOP_SPACING,
		LayoutChild(promptText), CHILD_MinWidth, ui->textWidthMin,
		TAG_DONE
	);
	Object *blank = newNativeClassObject(LayoutBase, End;
	Object *pages = game && prompt && blank ? PageObject,
		PAGE_NoDispose, TRUE,
		PAGE_Add, prompt,
		PAGE_Add, game,
		PAGE_Add, blank,
		PAGE_Current, page,
	End : NULL;
	if (!pages)
	{
		Object *children[] = { prompt, game, blank };
		disposeObjects(children, sizeof(children) / sizeof(children[0]));
		return NULL;
	}
	SetAttrs(pages, PAGE_NoDispose, FALSE, TAG_DONE);
	ui->detailsPageShown = page;
	ui->detailTextArea = metadata;
	configureNativePreview(&ui->preview, game, ui->screenshotPreferences);
	return pages;
}

/* The strip and its preview are created only while shown. Collapsing it skips preview loading. */
static BOOL showDetails(struct NativeWindow *ui, struct Screen *screen, BOOL shown)
{
	ui->detailsShown = FALSE;
	if (ui->detailsPage)
	{
		detachNativePreview(&ui->preview);
		setNativeAttribute(ui->details, ui->window, LAYOUT_RemoveChild, (ULONG)ui->detailsPage);
		ui->detailsPage = NULL;
		ui->detailTextArea = NULL;
	}
	if (shown)
	{
		const struct GameRecord *game = ui->window ? nativeListSelection(&ui->list) : NULL;
		/* No page exists yet, so the text is only formatted. */
		showDetailsText(ui, game);
		ui->detailsPage = newDetailsPage(ui, screen, detailsPageForSelection(ui, game));
		if (!ui->detailsPage)
			return FALSE;
		SetGadgetAttrs((struct Gadget *)ui->details, ui->window, NULL,
			LAYOUT_AddChild, ui->detailsPage, CHILD_WeightedHeight, 0, CHILD_CacheDomain, FALSE, TAG_DONE);
		ui->detailsShown = TRUE;
	}
	return TRUE;
}

static BOOL setDetailsVisible(struct NativeWindow *ui, BOOL shown)
{
	if (!shown && !ui->detailsShown)
		return TRUE;
	if (!showDetails(ui, ui->window->WScreen, shown))
		return FALSE;
	DoMethod(ui->object, WM_RETHINK);
	const struct GameRecord *game = nativeListSelection(&ui->list);
	if (shown && game)
	{
		fitNativePreview(&ui->preview, ui->window, ui->layout, ui->list.games);
		updateNativePreview(&ui->preview, ui->window, game);
	}
	return TRUE;
}

static void checkDetailsMenu(struct NativeWindow *ui)
{
	struct Menu *menus = ui->window->MenuStrip;
	for (struct Menu *menu = menus; menu; menu = menu->NextMenu)
		for (struct MenuItem *item = menu->FirstItem; item; item = item->NextItem)
			if ((ULONG)GTMENUITEM_USERDATA(item) == CMD_TOGGLE_DETAILS)
			{
				if (((item->Flags & CHECKED) != 0) == ui->detailsShown)
					return;
				ClearMenuStrip(ui->window);
				if (ui->detailsShown)
					item->Flags |= CHECKED;
				else
					item->Flags &= ~CHECKED;
				ResetMenuStrip(ui->window, menus);
				return;
			}
}

static ULONG textWidth(struct Screen *screen, const char *text)
{
	struct IntuiText measure = { 0 };
	measure.ITextFont = screen->Font;
	measure.IText = (UBYTE *)text;
	return IntuiTextLength(&measure);
}

/* A sortable numeric column fits its translated title, four digits, the sort arrow and margins. */
static WORD numericColumnWidth(struct Screen *screen, enum CatalogMessageId title)
{
	ULONG width = textWidth(screen, catalogMessage(title));
	if (textWidth(screen, "0000") > width)
		width = textWidth(screen, "0000");
	return width + screen->Font->ta_YSize + 12;
}

static void measureControls(struct NativeWindow *ui, struct Screen *screen)
{
	/* Labels arrive after the list loads, so reserve room for the default and the pop-up glyph. */
	ui->chipsetWidth = textWidth(screen, catalogMessage(GLMSG_LIBRARY_CHIPSET_ANY)) + 40;
	/* Both startup views, plus the pop-up glyph and frame. */
	ULONG allGames = textWidth(screen, ui->list.libraryLabels[LIBRARY_VIEW_ALL]);
	ULONG favourites = textWidth(screen, ui->list.libraryLabels[LIBRARY_VIEW_FAVOURITES]);
	ui->groupChoiceWidth = (allGames > favourites ? allGames : favourites) + 28;
	ui->genreChoiceWidth = textWidth(screen, catalogMessage(GLMSG_LIBRARY_GENRE_ANY)) + 28;
	ui->searchWidth = textWidth(screen, "nnnnnnnnnn");
	/* Status and details text is clipped rather than widening the window. */
	ui->textWidthMin = textWidth(screen, "nnnnnnnnnnnn");
}

/*
 * Keep the children caller-owned until the layout is built. Both unattached
 * children and children reached before a failed construction can then be freed
 * here. A successful layout takes ownership of all of them.
 */
static Object *newOwnedLayout(ULONG reserved, ...)
{
	va_list arguments;
	va_start(arguments, reserved);
	struct TagItem *tags = (struct TagItem *)arguments;
	BOOL complete = TRUE;
	for (const struct TagItem *tag = tags; tag->ti_Tag != TAG_DONE; tag++)
		if (tag->ti_Tag == LAYOUT_AddChild && !tag->ti_Data)
			complete = FALSE;
	Object *layout = complete ? NewObjectA(LAYOUT_GetClass(), NULL, tags) : NULL;
	for (const struct TagItem *tag = tags; tag->ti_Tag != TAG_DONE; tag++)
	{
		if (tag->ti_Tag != LAYOUT_AddChild || !tag->ti_Data)
			continue;
		Object *child = (Object *)tag->ti_Data;
		if (layout)
			SetGadgetAttrs((struct Gadget *)layout, NULL, NULL,
				LAYOUT_ModifyChild, child, CHILD_NoDispose, FALSE, TAG_DONE);
		else
			DisposeObject(child);
	}
	va_end(arguments);
	return layout;
}

static Object *newSearchRow(struct NativeWindow *ui)
{
	Object *caption = newTextLine(catalogMessage(GLMSG_LIBRARY_SEARCH_LABEL), NATIVE_TEXT_LEFT);
	ui->list.search = newNativeClassObject(StringBase,
		GA_ID, GID_SEARCH,
		GA_RelVerify, TRUE,
		GA_TabCycle, TRUE,
		STRINGA_MaxChars, GAME_TITLE_CAPACITY - 1,
	End;
	return newOwnedLayout(0,
		LayoutChild(caption), CHILD_WeightedWidth, 0,
		LayoutChild(ui->list.search), CHILD_MinWidth, ui->searchWidth,
		TAG_DONE
	);
}

static Object *newFilterChooser(ULONG id, struct List *labels, ULONG selected)
{
	return newNativeClassObject(ChooserBase,
		GA_ID, id,
		GA_RelVerify, TRUE,
		GA_TabCycle, TRUE,
		CHOOSER_PopUp, TRUE,
		CHOOSER_MaxLabels, SHRT_MAX,
		CHOOSER_Labels, labels,
		CHOOSER_Selected, selected,
	End;
}

static Object *newChoiceRow(struct NativeWindow *ui)
{
	struct NativeListView *list = &ui->list;
	list->group = newNativeClassObject(ChooserBase,
		GA_ID, GID_LIBRARY,
		GA_RelVerify, TRUE,
		GA_TabCycle, TRUE,
		CHOOSER_PopUp, TRUE,
		CHOOSER_LabelArray, list->libraryLabels,
		CHOOSER_Selected, list->groupIndex,
	End;
	list->genreChooser = newFilterChooser(GID_GENRE, &list->genreLabels, list->choices.genres.selected);
	list->chipsets = newFilterChooser(GID_CHIPSET, &list->chipsetLabels, list->choices.chipsets.selected);
	/*
	 * Reserve room for the localized defaults. Longer choices are clipped
	 * in the box and shown in full in the pop-up.
	 */
	return newOwnedLayout(0,
		LayoutChild(list->group), CHILD_MinWidth, ui->groupChoiceWidth,
		LayoutChild(list->genreChooser), CHILD_MinWidth, ui->genreChoiceWidth,
		LayoutChild(list->chipsets), CHILD_MinWidth, ui->chipsetWidth,
		TAG_DONE
	);
}

static Object *newRootLayout(struct NativeWindow *ui)
{
	if (!prepareNativeListChoices(&ui->list))
		return NULL;
	Object *searchRow = newSearchRow(ui);
	Object *choiceRow = newChoiceRow(ui);
	ui->list.games = newNativeClassObject(ListBrowserBase,
		GA_ID, GID_GAMES,
		GA_RelVerify, TRUE,
		LISTBROWSER_ColumnInfo, ui->list.columns,
		LISTBROWSER_ColumnTitles, TRUE,
		LISTBROWSER_TitleClickable, TRUE,
		LISTBROWSER_ShowSelected, TRUE,
		LISTBROWSER_MinVisible, 5,
		LISTBROWSER_Labels, &ui->list.rows,
	End;
	ui->details = newNativeClassObject(LayoutBase, LAYOUT_Orientation, LAYOUT_ORIENT_VERT, End;
	Object *root = newOwnedLayout(0,
		LAYOUT_Orientation, LAYOUT_ORIENT_VERT,
		LAYOUT_SpaceOuter, TRUE,
		LAYOUT_SpaceInner, TRUE,
		LayoutChild(searchRow), CHILD_WeightedHeight, 0,
		LayoutChild(choiceRow), CHILD_WeightedHeight, 0,
		LayoutChild(ui->list.games),
		LayoutChild(ui->details), CHILD_WeightedHeight, 0,
		LayoutChild(ui->status = newTextLine(catalogMessage(GLMSG_LIBRARY_STATUS_LOADING), NATIVE_TEXT_LEFT)),
		CHILD_WeightedHeight, 0, CHILD_MinWidth, ui->textWidthMin,
		TAG_DONE
	);
	/* The details strip changes the root's minimum when it is toggled. */
	if (root)
		SetGadgetAttrs((struct Gadget *)root, NULL, NULL,
			LAYOUT_ModifyChild, ui->details, CHILD_CacheDomain, FALSE, TAG_DONE);
	return root;
}

#undef LayoutChild

/* With WA_SizeBBottom, the bottom border is as tall as the screen's size gadget image. */
static LONG sizeGadgetHeight(struct Screen *screen)
{
	LONG height = 11;
	struct DrawInfo *drawInfo = GetScreenDrawInfo(screen);
	if (!drawInfo)
		return height;
	Object *image = NewObject(NULL, "sysiclass",
		SYSIA_DrawInfo, drawInfo,
		SYSIA_Which, SIZEIMAGE,
		SYSIA_Size, screen->Flags & SCREENHIRES ? SYSISIZE_MEDRES : SYSISIZE_LOWRES,
		TAG_DONE);
	if (image)
	{
		height = ((struct Image *)image)->Height;
		DisposeObject(image);
	}
	FreeScreenDrawInfo(screen, drawInfo);
	return height;
}

/* Measure the chooser layout with the screen font before opening the window. */
static BOOL chooseOpeningLayout(struct NativeWindow *ui, struct Screen *screen, BOOL detailsShown,
	ULONG *innerWidth, ULONG *innerHeight)
{
	struct TextFont *font = screen->RastPort.Font;
	if (!showDetails(ui, screen, detailsShown))
		return FALSE;
	struct LayoutLimits limits;
	LayoutLimits((struct Gadget *)ui->layout, &limits, font, screen);

	LONG fontHeight = screen->Font->ta_YSize;
	LONG availableWidth = screen->Width - screen->WBorLeft - screen->WBorRight;
	/* The title bar and a bottom border that holds the size gadget. */
	LONG availableHeight = screen->Height - screen->WBorTop - fontHeight - 1 - sizeGadgetHeight(screen);
	if (limits.MinHeight > availableHeight)
	{
		SetAttrs(ui->list.games, LISTBROWSER_MinVisible, 1, TAG_DONE);
		LayoutLimits((struct Gadget *)ui->layout, &limits, font, screen);
	}
	/* On a short screen, start with the details strip collapsed for this session. */
	if (ui->detailsShown && limits.MinHeight > availableHeight)
	{
		if (!showDetails(ui, screen, FALSE))
			return FALSE;
		LayoutLimits((struct Gadget *)ui->layout, &limits, font, screen);
	}
	LONG width = 559, height = 337;
	if (width < limits.MinWidth)
		width = limits.MinWidth;
	if (height < limits.MinHeight)
		height = limits.MinHeight;
	if (width > availableWidth && availableWidth >= limits.MinWidth)
		width = availableWidth;
	if (height > availableHeight && availableHeight >= limits.MinHeight)
		height = availableHeight;
	*innerWidth = width;
	*innerHeight = height;
	return TRUE;
}

static UWORD joystickKey(ULONG *previous)
{
	ULONG state = ReadJoyPort(1);
	ULONG pressed = state & ~*previous;
	*previous = state;
	ULONG type = state & JP_TYPE_MASK;
	if (type != JP_TYPE_JOYSTK && type != JP_TYPE_GAMECTLR)
		return 0;
	if (pressed & JPF_BUTTON_RED)
		return KEY_RETURN;
	if (pressed & JPF_JOY_UP)
		return KEY_UP;
	if (pressed & JPF_JOY_DOWN)
		return KEY_DOWN;
	if (pressed & JPF_JOY_LEFT)
		return KEY_LEFT;
	if (pressed & JPF_JOY_RIGHT)
		return KEY_RIGHT;
	return 0;
}

/* Keyboard and joystick share these keys. Return TRUE after a launch whose count awaits saving. */
static BOOL handleListKey(struct NativeWindow *ui, struct NativeSession *session, UWORD key)
{
	enum NativeListMove move;
	switch (key)
	{
		case KEY_UP:
			move = NATIVE_LIST_UP;
			break;
		case KEY_DOWN:
			move = NATIVE_LIST_DOWN;
			break;
		case KEY_RIGHT:
			move = NATIVE_LIST_NEXT_INITIAL;
			break;
		case KEY_LEFT:
			move = NATIVE_LIST_PREVIOUS_INITIAL;
			break;
		case KEY_RETURN:
		case KEY_ENTER:
		{
			struct GameRecord *game = nativeListSelection(&ui->list);
			return game && launchGame(ui->window, game, session);
		}
		default:
			return FALSE;
	}
	if (moveNativeList(&ui->list, ui->window, move))
		showGame(ui, nativeListSelection(&ui->list));
	return FALSE;
}

static BOOL searchFieldActive(const struct NativeWindow *ui)
{
	return (((const struct Gadget *)ui->list.search)->Flags & GFLG_SELECTED) != 0;
}

static BOOL runWindow(struct NativeWindow *ui, struct NativeSession *session)
{
	ULONG windowSignal = nativeAttribute(ui->object, WINDOW_SigMask, 0);
	BOOL statsChanged = FALSE;
	ULONG previousJoystick = 0;
	struct Window *window = ui->window;
	struct NativeListView *list = &ui->list;

	while (TRUE)
	{
		if (Wait(windowSignal | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
			break;

		ULONG event;
		UWORD code;
		while ((event = RA_HandleInput(ui->object, &code)) != WMHI_LASTMSG)
		{
			ULONG eventClass = event & WMHI_CLASSMASK;
			if (eventClass == WMHI_CLOSEWINDOW)
				goto done;
			ULONG action = event & WMHI_GADGETMASK;
			if (eventClass == WMHI_INTUITICK)
			{
				if (searchFieldActive(ui))
					ui->searchFocused = TRUE;
				/* Live search applies before the joystick is read in the same tick. */
				if (!refreshList(ui, GAME_LIST_TICK, NULL))
					return FALSE;
				showSearchHint(ui);
				if (LowLevelBase && handleListKey(ui, session, joystickKey(&previousJoystick)))
					statsChanged = TRUE;
				continue;
			}
			if (eventClass == WMHI_MOUSEBUTTONS)
			{
				/* A content click moves focus. Intuition handles the size gadget itself. */
				if (code == SELECTDOWN || (event & WMHI_KEYMASK) == SELECTDOWN)
					ui->searchFocused = searchFieldActive(ui);
				continue;
			}
			if (eventClass == WMHI_NEWSIZE)
			{
				if (ui->detailsShown && ui->detailsPageShown == DETAILS_GAME &&
				    fitNativePreview(&ui->preview, window, ui->layout, list->games))
					updateNativePreview(&ui->preview, window, nativeListSelection(list));
				/* The size gadget deactivates the string gadget during the drag. */
				if (ui->searchFocused)
					ActivateLayoutGadget((struct Gadget *)ui->layout, window, NULL, (ULONG)list->search);
				continue;
			}
			if (eventClass == WMHI_RAWKEY)
			{
				ui->searchFocused = FALSE;
				if (action == GL_KEY_HELP)
					showGuide(window);
				else if (handleListKey(ui, session, action))
					statsChanged = TRUE;
				continue;
			}
			if (eventClass == WMHI_MENUPICK)
			{
				struct MenuItem *item = ItemAddress(window->MenuStrip, action);
				if (!item)
					continue;
				action = (ULONG)GTMENUITEM_USERDATA(item);
			}
			else if (eventClass != WMHI_GADGETUP)
				continue;
			else
				ui->searchFocused = action == GID_SEARCH && code == 0;

			switch (action)
			{
				case CMD_QUIT:
					goto done;

				case CMD_SHOW_ABOUT:
					showAbout(window);
					break;

				case CMD_OPEN_GUIDE:
					showGuide(window);
					break;

				case CMD_OPEN_GAME_DRAWER:
					openGameFolder(window, nativeListSelection(list));
					break;

				case CMD_OPEN_SETTINGS:
				{
					struct NativeSettings settings = session->settings;
					settings.hideDetailsAtStartup = !ui->detailsShown;
					if (editNativeSettings(window, &settings))
					{
						session->settings = settings;
						list->state.searchOnEnter = session->settings.searchOnEnter != 0;
						showSearchHint(ui);
						/* A page's child geometry is established before it joins the live layout. */
						if (!setDetailsVisible(ui, !settings.hideDetailsAtStartup))
							return FALSE;
						checkDetailsMenu(ui);
					}
					break;
				}

				case CMD_ADD_STANDALONE_GAME:
				case CMD_EDIT_GAME_INFO:
				case CMD_EDIT_LAUNCH_OPTIONS:
				{
					struct GameRecord *game = nativeListSelection(list);
					if (action != CMD_ADD_STANDALONE_GAME && !game)
					{
						showError(window, catalogMessage(GLMSG_ALERT_SELECTION_REQUIRED));
						break;
					}
					BOOL changed;
					if (action == CMD_ADD_STANDALONE_GAME)
					{
						game = addNativeGame(window, &list->choices);
						changed = game != NULL;
					}
					else if (action == CMD_EDIT_GAME_INFO)
						changed = editNativeGameInfo(window, game, &list->choices, &session->savedList);
					else
						changed = editNativeGameProperties(window, game);
					if (changed)
					{
						if (action != CMD_EDIT_GAME_INFO)
							saveGameList(window, &session->savedList);
						if (!refreshList(ui, GAME_LIST_EDIT, game))
							return FALSE;
					}
					break;
				}

				case CMD_REMOVE_STANDALONE_GAME:
					if (!removeSelectedStandalone(ui, session))
						return FALSE;
					break;

				case CMD_TOGGLE_HIDDEN_ONLY:
					if (!refreshList(ui, GAME_LIST_TOGGLE_HIDDEN, NULL))
						return FALSE;
					break;

				case GID_SEARCH:
					if (!refreshList(ui, code == '\t' ? GAME_LIST_SEARCH_TAB : GAME_LIST_SEARCH, NULL))
						return FALSE;
					/* string.gadget reports code zero when Return submits the search. */
					if (code == 0)
						ActivateLayoutGadget((struct Gadget *)ui->layout, window, NULL, (ULONG)list->search);
					break;
				case GID_LIBRARY:
				case GID_GENRE:
				case GID_CHIPSET:
					if (chooseNativeListFilter(list, action == GID_LIBRARY ? NATIVE_CHOICE_GROUP :
					    action == GID_GENRE ? NATIVE_CHOICE_GENRE : NATIVE_CHOICE_CHIPSET))
					{
						if (!refreshList(ui, GAME_LIST_FILTER, NULL))
							return FALSE;
					}
					break;

				case CMD_TOGGLE_DETAILS:
					if (!setDetailsVisible(ui, !ui->detailsShown))
						return FALSE;
					break;

				case CMD_PLAY_SELECTED:
				{
					struct GameRecord *game = nativeListSelection(list);
					if (!game)
						showError(window, catalogMessage(GLMSG_ALERT_SELECTION_REQUIRED));
					else if (launchGame(window, game, session))
						statsChanged = TRUE;
					break;
				}

				case CMD_IMPORT_METADATA:
				case CMD_RESTORE_GAME_DATA:
					if (!importSelectedMetadata(ui, &session->savedList, action == CMD_RESTORE_GAME_DATA))
						return FALSE;
					break;

				case CMD_BACK_UP_GAME_DATA:
					backUpGameData(window);
					break;

				case CMD_SCAN_LIBRARY:
					if (!scanSelectedRepository(ui, session))
						return FALSE;
					break;

				case GID_GAMES:
				{
					enum NativeListClick click = clickNativeList(list, window);
					if (click == NATIVE_LIST_SORTED)
						break;
					struct GameRecord *game = nativeListSelection(list);
					showGame(ui, game);
					if (game && click == NATIVE_LIST_DOUBLE_CLICKED && launchGame(window, game, session))
						statsChanged = TRUE;
					break;
				}
			}
		}
	}

done:
	if (statsChanged)
		saveGameList(window, &session->savedList);
	return TRUE;
}

/* A zero action starts a menu. The first menu uses the application title. */
static const struct MenuEntry
{
	enum CatalogMessageId message;
	UBYTE action;
	char key[2];
	UBYTE flags;
} menuEntries[] = {
	{ 0, 0, "" },
	{ GLMSG_MENU_WORKBENCH_ABOUT, CMD_SHOW_ABOUT, GL_SHORTCUT_ABOUT },
	{ GLMSG_MENU_SETTINGS_OPEN, CMD_OPEN_SETTINGS, GL_SHORTCUT_SETTINGS },
	{ GLMSG_MENU_WORKBENCH_GUIDE, CMD_OPEN_GUIDE, "" },
	{ GLMSG_MENU_WORKBENCH_QUIT, CMD_QUIT, GL_SHORTCUT_QUIT },
	{ GLMSG_MENU_PLAY_TITLE, 0, "" },
	{ GLMSG_MENU_PLAY_START, CMD_PLAY_SELECTED, "", NM_ITEMDISABLED },
	{ GLMSG_MENU_MANAGE_LIBRARY_EDIT_INFO, CMD_EDIT_GAME_INFO, GL_SHORTCUT_EDIT_INFO, NM_ITEMDISABLED },
	{ GLMSG_MENU_PLAY_LAUNCH_OPTIONS, CMD_EDIT_LAUNCH_OPTIONS, GL_SHORTCUT_LAUNCH_OPTIONS, NM_ITEMDISABLED },
	{ GLMSG_MENU_PLAY_OPEN_DRAWER, CMD_OPEN_GAME_DRAWER, GL_SHORTCUT_OPEN_DRAWER, NM_ITEMDISABLED },
	{ GLMSG_MENU_MANAGE_LIBRARY_TITLE, 0, "" },
	{ GLMSG_MENU_MANAGE_LIBRARY_SCAN, CMD_SCAN_LIBRARY, GL_SHORTCUT_SCAN },
	{ GLMSG_MENU_MANAGE_LIBRARY_ADD_GAME, CMD_ADD_STANDALONE_GAME, GL_SHORTCUT_ADD_GAME },
	{ GLMSG_MENU_MANAGE_LIBRARY_REMOVE_GAME, CMD_REMOVE_STANDALONE_GAME, "", NM_ITEMDISABLED },
	{ GLMSG_MENU_MANAGE_LIBRARY_IMPORT_METADATA, CMD_IMPORT_METADATA, "" },
	{ GLMSG_MENU_MANAGE_LIBRARY_BACK_UP, CMD_BACK_UP_GAME_DATA, "" },
	{ GLMSG_MENU_MANAGE_LIBRARY_RESTORE, CMD_RESTORE_GAME_DATA, "" },
	{ GLMSG_MENU_VIEW_TITLE, 0, "" },
	{ GLMSG_DETAILS_SHOW, CMD_TOGGLE_DETAILS, "", CHECKIT | MENUTOGGLE },
	{ GLMSG_MENU_MANAGE_LIBRARY_HIDDEN_ONLY, CMD_TOGGLE_HIDDEN_ONLY, GL_SHORTCUT_HIDDEN_ONLY, CHECKIT | MENUTOGGLE },
};

static void buildMenus(struct NewMenu *menus, BOOL detailsShown)
{
	for (size_t i = 0; i < sizeof(menuEntries) / sizeof(menuEntries[0]); i++)
	{
		const struct MenuEntry *entry = &menuEntries[i];
		struct NewMenu *menu = &menus[i];
		menu->nm_Type = entry->action ? NM_ITEM : NM_TITLE;
		menu->nm_Label = (STRPTR)(entry->message ? catalogMessage(entry->message) : appTitle);
		menu->nm_CommKey = entry->key[0] ? (STRPTR)entry->key : NULL;
		menu->nm_UserData = (APTR)(ULONG)entry->action;
		menu->nm_Flags = entry->flags;
		if (entry->action == CMD_TOGGLE_DETAILS && detailsShown)
			menu->nm_Flags |= CHECKED;
	}
}

/* A shell receives the message on its error stream, which *> redirects.
 * A Workbench start has neither stream, so the message is dropped. */
static void reportStartupError(const char *format, const char *text)
{
	BPTR output = ErrorOutput();
	if (!output)
		output = Output();
	if (!output)
		return;
	char message[256];
	formatText(message, sizeof(message) - 1, format, text);
	size_t length = strlen(message);
	message[length++] = '\n';
	Write(output, message, length);
}

static int runLauncher(void)
{
	static struct Library *intuition;
	static const struct {
		const char *name;
		struct Library **base;
	} libraries[] = {
		{ "intuition.library", &intuition },
		{ "window.class", &WindowBase },
		{ "gadgets/layout.gadget", &LayoutBase },
		{ "gadgets/listbrowser.gadget", &ListBrowserBase },
		{ "gadgets/string.gadget", &StringBase },
		{ "gadgets/button.gadget", &ButtonBase },
		{ "gadgets/chooser.gadget", &ChooserBase },
		{ "images/label.image", &LabelBase },
		{ "asl.library", &AslBase },
		{ "icon.library", &IconBase },
	};
	struct NativeWindow ui = { 0 };
	struct NativeSession session = { 0 };
	initNativeList(&ui.list, LIBRARY_VIEW_ALL);

	int result = 10;
	int opened = 0;
	struct Screen *screen = NULL;
	for (; opened < sizeof(libraries) / sizeof(libraries[0]); opened++)
	{
		struct Library *base = OpenLibrary(libraries[opened].name, 47);
		if (!base)
		{
			prepareNativeMessages();
			reportStartupError(catalogMessage(GLMSG_STARTUP_ERROR_LIBRARY_REQUIRED), libraries[opened].name);
			goto cleanup;
		}
		*libraries[opened].base = base;
	}
	IntuitionBase = (struct IntuitionBase *)intuition;
	LowLevelBase = OpenLibrary("lowlevel.library", 40);

	openNativeLocale();
	loadNativeSettings(&session.settings);
	ui.screenshotPreferences = &session.settings.screenshots;
	ui.list.state.searchOnEnter = session.settings.searchOnEnter != 0;
	ui.list.groupIndex = session.settings.startWithFavourites ? LIBRARY_VIEW_FAVOURITES : LIBRARY_VIEW_ALL;

	/* The layout is measured with the font of the screen the window opens on. */
	screen = LockPubScreen(NULL);
	ULONG innerWidth = 0, innerHeight = 0;
	if (screen)
	{
		if (!allocateNativeListColumns(&ui.list, numericColumnWidth(screen, GLMSG_LIBRARY_COLUMN_YEAR),
		    numericColumnWidth(screen, GLMSG_LIBRARY_COLUMN_PLAYERS)))
		{
			reportStartupError(APP_DISPLAY_NAME ": %s", catalogMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
			goto cleanup;
		}
		measureControls(&ui, screen);
		ui.layout = newRootLayout(&ui);
	}
	/* Fit the details strip before setting the View menu's initial checkmark. */
	BOOL sized = ui.layout && chooseOpeningLayout(&ui, screen, !session.settings.hideDetailsAtStartup,
		&innerWidth, &innerHeight);
	struct NewMenu menus[sizeof(menuEntries) / sizeof(menuEntries[0]) + 1] = {0};
	buildMenus(menus, ui.detailsShown);

	if (sized)
		ui.object = newNativeClassObject(WindowBase,
			WA_Title, appTitle,
			WA_PubScreen, screen,
			WA_InnerWidth, innerWidth,
			WA_InnerHeight, innerHeight,
			WA_Activate, TRUE,
			WA_AutoAdjust, TRUE,
			WA_DragBar, TRUE,
			WA_DepthGadget, TRUE,
			WA_CloseGadget, TRUE,
			WA_SizeGadget, TRUE,
			WA_SizeBBottom, TRUE,
			WA_IDCMP, IDCMP_GADGETUP | IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_MENUPICK |
				IDCMP_RAWKEY | IDCMP_INTUITICKS | IDCMP_MOUSEBUTTONS,
			WINDOW_NewMenu, menus,
		End;
	if (ui.object)
	{
		SetAttrs(ui.object, WINDOW_Layout, ui.layout, TAG_DONE);
		ui.window = RA_OpenWindow(ui.object);
	}
	if (!ui.window)
	{
		reportStartupError(APP_DISPLAY_NAME ": %s", catalogMessage(GLMSG_STARTUP_ERROR_WINDOW));
		goto cleanup;
	}
	UnlockPubScreen(NULL, screen);
	screen = NULL;

	struct WindowBusy busy;
	if (!beginWindowBusy(ui.window, &busy))
	{
		showError(ui.window, catalogMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		goto cleanup;
	}
	/* The details strip stays text-only here. Pictures wait for a selected game. */
	enum SavedListLoadResult loadResult = loadSavedList(&session.savedList);
	enum CatalogMessageId loadMessage = 0;
	if (loadResult == SAVED_LIST_RECOVERY_FAILED)
		loadMessage = GLMSG_LIBRARY_ERROR_RECOVERY;
	else if (loadResult == SAVED_LIST_READ_FAILED)
		loadMessage = GLMSG_LIBRARY_ERROR_READ;
	else if (loadResult == SAVED_LIST_NO_MEMORY || !refreshList(&ui, GAME_LIST_RELOAD, NULL))
		loadMessage = GLMSG_ALERT_RESOURCE_UNAVAILABLE;
	endWindowBusy(ui.window, &busy);
	if (loadMessage)
	{
		showError(ui.window, catalogMessage(loadMessage));
		goto cleanup;
	}
	if (runWindow(&ui, &session))
		result = 0;
	else
		reportStartupError(APP_DISPLAY_NAME ": %s", catalogMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));

cleanup:
	disposeNativeObject(ui.object ? ui.object : ui.layout);
	if (screen)
		UnlockPubScreen(NULL, screen);
	closeNativePreview(&ui.preview);
	freeNativeList(&ui.list);
	gameLibraryClear(&liveGameLibrary);
	freeNativeRepositories(session.savedList.repositories);
	closeNativeLocale();
	closeNativeLibrary(LowLevelBase);
	while (opened > 0)
	{
		opened--;
		CloseLibrary(*libraries[opened].base);
	}
	return result;
}

int main(void)
{
	int result = runWithStack(LAUNCHER_STACK_SIZE, runLauncher);
	if (result >= 0)
		return result;
	prepareNativeMessages();
	reportStartupError(APP_DISPLAY_NAME ": %s", catalogMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
	return 20;
}
