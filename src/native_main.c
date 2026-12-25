#include "format_text.h"

/* ReAction frontend for AmigaOS 3.2. */

#include <limits.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include <clib/alib_protos.h>
#include <devices/inputevent.h>
#include <dos/dosextens.h>
#include <images/bevel.h>
#include <images/label.h>
#include <intuition/intuitionbase.h>
#include <intuition/sghooks.h>
#include <libraries/gadtools.h>
#include <libraries/lowlevel.h>
#include <proto/amigaguide.h>
#include <proto/button.h>
#include <proto/chooser.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/graphics.h>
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
#include "native_controls.h"

#include "native_locale.h"

#include "launch.h"
#include "metadata_import.h"
#include "shortcuts.h"
#include "native_game_edit.h"
#include "native_list_view.h"
#include "native_preview.h"
#include "native_repositories.h"
#include "native_settings.h"
#include "native_startup.h"
#include "repository.h"
#include "saved_list_file.h"
#include "library_games.h"
#include "text_utilities.h"
#include "version.h"

const char versionTag[] = "\0" VERSION;

struct IntuitionBase *IntuitionBase;
struct GfxBase *GfxBase;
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
	/* Right Amiga+H, between Hidden Games and All Games. */
	CMD_TOGGLE_HIDDEN_VIEW,
	/* ID 18 opened the retired Settings window. */
	CMD_TOGGLE_DETAILS = CMD_TOGGLE_HIDDEN_VIEW + 2,
	CMD_REMOVE_STANDALONE_GAME,
	CMD_BACK_UP_GAME_DATA,
	CMD_RESTORE_GAME_DATA,
	MENU_SEPARATOR,
	/* The Clear All button at the end of the chooser row. */
	CMD_CLEAR_FILTERS,
	/* Quick edits of the highlighted game. */
	CMD_TOGGLE_FAVOURITE,
	CMD_TOGGLE_HIDDEN_GAME,
	/* The Settings menu, in NativeSettings order. */
	CMD_LIVE_SEARCH,
	CMD_SAVE_BEFORE_LAUNCH,
	CMD_REMEMBER_VIEW
};
enum { KEY_UP = 0x4c, KEY_DOWN = 0x4d, KEY_RIGHT = 0x4e, KEY_LEFT = 0x4f,
	KEY_RETURN = 0x44, KEY_ENTER = 0x43, KEY_TAB = 0x42,
	KEY_MODIFIERS = IEQUALIFIER_LSHIFT | IEQUALIFIER_RSHIFT | IEQUALIFIER_CONTROL | IEQUALIFIER_LALT |
		IEQUALIFIER_RALT | IEQUALIFIER_LCOMMAND | IEQUALIFIER_RCOMMAND };
/* No menu state has this value. */
enum { MENUS_UNSET = -1 };
enum { GAME_MENU = 1, REMOVE_STANDALONE_ITEM = FULLMENUNUM(2, 2, NOSUB) };


enum { WINDOW_TITLE_SIZE = sizeof(APP_DISPLAY_NAME) + 3 + GAME_TITLE_CAPACITY };

/* Search keys taken by the field's edit hook, in typing order. */
enum { SEARCH_COMMAND_SLOTS = 8 };
struct SearchCommand
{
	UWORD edits;	/* edits and clicks in the field before this key */
	UBYTE key;	/* enum SearchKey */
	char text[GAME_TITLE_CAPACITY];	/* the field's working text at this key */
};
/* The hook only fills the slot at head and the window loop only empties the one at tail. */
struct SearchInput
{
	struct Hook hook;
	struct Task *owner;
	ULONG signal;
	volatile UWORD edits;	/* edits and clicks in the field */
	volatile UBYTE head, tail, overflow, focusChanges;
	struct SearchCommand commands[SEARCH_COMMAND_SLOTS];
};

struct NativeWindow
{
	struct NativeListView list;
	struct SearchInput searchInput;
	/* The row Up or Down chose from Search. Return may play it once while nothing else changes. */
	const struct GameRecord *searchPlay;
	/* The row the last arrow chose. Until Search is edited, live ticks keep the applied rows for it, even
	 * after Return spent its play or a quick edit or counted launch of that row. Other window input, focus
	 * loss and refreshes end it. */
	const struct GameRecord *searchHeld;
	/* Return accepts only the same edit count. No later arrow runs until dispatch or cancellation. */
	UWORD searchChoiceEdits;
	/* A nonempty live draft waits for a tick with no new edits. */
	UWORD searchTickEdits;
	/* Return accepted it. It plays after one more window drain if nothing has changed since. */
	const struct GameRecord *searchLaunch;
	/* Raw input messages already waiting when a launch returned, used up as window.class admits them,
	 * and whether the last message admitted during the current nextWindowEvent call was one. */
	ULONG staleInput;
	UBYTE staleEvent;
	/* The qualifier of the last raw message window.class admitted. */
	UWORD eventQualifier;
	struct Hook inputHook;
	/* The joystick state last read. Only a change from it is a new press. */
	ULONG joystick;
	/* Queued Search keys were dropped during this drain, so its cutoff no longer applies. */
	UBYTE searchFlushed;
	/* A Search key changed the query or selection after the last drain emptied the window port. */
	UBYTE searchMoved;
	Object *object, *layout;
	struct Window *window;
	struct NativePreview preview;
	/* Artwork for this row waits for two ticks after the last move. */
	const struct GameRecord *pendingPreview;
	UBYTE previewWait;
	Object *status, *clear;
	/* The chooser row's class, the row, its chooser group and the group's surplus. See layoutChoiceRow. */
	Class *choiceRowClass;
	Object *choiceRow, *choosers, *choiceSurplus;
	/* The closed width each chooser's selected caption asks for, in View, Genre, Chipset order. */
	UWORD choiceWidths[3];
	Object *lower, *details, *detailsPage;
	ULONG footerHeight;
	Object *detailTextArea;
	ULONG detailsPageShown;
	UBYTE detailsShown, searchFocused, clearEnabled;
	/* What the menus were last set up for, from syncMenus. */
	ULONG menuState;
	const struct NativeSettings *settings;
	/* A counted launch awaits the save on exit. */
	UBYTE statsChanged;
	/* Tab from Search gave Clear All the keyboard, until the next window event. */
	UBYTE clearFocused;
	/* What the status line last said for the list, and the count it showed. */
	UBYTE statusShown;
	ULONG statusCount;
	/* A scan or save report holds the status line until Search is edited or a command refreshes. */
	UBYTE reportShown;
	UWORD reportEdits;
	ULONG chipsetWidth, groupChoiceWidth, genreChoiceWidth, searchWidth, textWidthMin;
	char title[WINDOW_TITLE_SIZE];
	char statusText[GAME_TITLE_CAPACITY];
	char detailText[NATIVE_DETAIL_LINES][GAME_TITLE_CAPACITY];
};

struct NativeSession
{
	struct NativeSettings settings;
	struct SavedListSession savedList;
};

static void showErrorText(struct Window *window, const char *message)
{
	showNativeMessage(window, catalogMessage(GLMSG_ALERT_TITLE), message);
}

static void showError(struct Window *window, enum CatalogMessageId message)
{
	showErrorText(window, catalogMessage(message));
}

/* A failed save says so and keeps the old setting. */
static BOOL saveSetting(struct Window *window, const void *value, size_t offset, size_t size)
{
	if (saveNativeSettings(value, offset, size))
		return TRUE;
	showError(window, GLMSG_SETTINGS_ERROR_SAVE);
	return FALSE;
}

static void showAbout(struct Window *window)
{
	char text[640];
	formatText(text, sizeof(text), "%s " APP_VERSION " (" APP_STRINGIFY(RELEASE_DATE) ")\n%s "
		APP_STRINGIFY(APP_TARGET_CPU) "\n%s: " APP_STRINGIFY(SOURCE_REVISION)
		"\n\nGiannis Koutsaftakis\n\n%s", APP_DISPLAY_NAME,
		catalogMessage(GLMSG_ABOUT_CPU_LABEL), catalogMessage(GLMSG_ABOUT_SOURCE_REVISION_LABEL),
		catalogMessage(GLMSG_ABOUT_LICENSE_NOTICE));
	showNativeMessage(window, catalogMessage(GLMSG_ABOUT_TITLE), text);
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

static __attribute__((noinline)) void endWindowBusy(struct NativeWindow *ui)
{
	setObjectAttribute(ui->object, WA_BusyPointer, FALSE);
}

/* window.class opens a blocking requester without reporting whether it succeeded. */
static BOOL beginWindowBusy(struct NativeWindow *ui)
{
	WORD requests = ui->window->ReqCount;
	setObjectAttribute(ui->object, WA_BusyPointer, TRUE);
	if (ui->window->ReqCount <= requests)
	{
		endWindowBusy(ui);
		return FALSE;
	}
	return TRUE;
}

static void showGuide(struct NativeWindow *ui)
{
	struct Window *window = ui->window;
	if (!beginWindowBusy(ui))
	{
		showError(window, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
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
	endWindowBusy(ui);
	ActivateWindow(window);
	if (!shown)
		showError(window, GLMSG_GUIDE_ERROR_OPEN);
}

static void openGameFolder(struct Window *window, const struct GameRecord *game)
{
	char drawer[GAME_PATH_CAPACITY];
	nativeDrawer(game->path, drawer);
	if (!*drawer)
		strcpy(drawer, "PROGDIR:");
	if (!openWorkbenchPath(drawer))
		showError(window, GLMSG_GAME_DRAWER_ERROR_OPEN);
}

static void showScanError(struct Window *window, LONG error)
{
	char message[128];
	if (!Fault(error, catalogMessage(GLMSG_SCAN_ERROR_PREFIX), message, sizeof(message)))
		formatText(message, sizeof(message), catalogMessage(GLMSG_SCAN_ERROR_CODE), (long)error);
	showErrorText(window, message);
}

static BOOL reportListSaveResult(struct Window *window, enum SavedListSaveResult saveResult)
{
	if (saveResult == SAVED_LIST_WARN_PROTECTED)
		showError(window, GLMSG_LIBRARY_ERROR_PROTECTED);
	else if (saveResult == SAVED_LIST_SAVE_FAILED)
		showError(window, GLMSG_LIBRARY_ERROR_SAVE);
	else if (saveResult == SAVED_LIST_SAVED_CLEANUP_FAILED)
		showError(window, GLMSG_LIBRARY_ERROR_SAVE_CLEANUP);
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

static void showReport(struct NativeWindow *ui, enum CatalogMessageId message)
{
	drawStatus(ui, catalogMessage(message));
	ui->reportShown = TRUE;
	ui->reportEdits = ui->searchInput.edits;
}

static void showScanDrawer(struct NativeWindow *ui, const char *name)
{
	/* button.gadget clips GA_Text to the current gadget width. */
	formatText(ui->statusText, sizeof(ui->statusText), catalogMessage(GLMSG_SCAN_STATUS_DRAWER), name);
	drawStatus(ui, ui->statusText);
}

/* A count's none, one and many messages are consecutive. Only many is a format. */
_Static_assert(GLMSG_SCAN_STATUS_ADDED_MANY == GLMSG_SCAN_STATUS_ADDED_NONE + 2 &&
	GLMSG_SCAN_STATUS_ADDED_ONE == GLMSG_SCAN_STATUS_ADDED_NONE + 1 &&
	GLMSG_METADATA_IMPORT_MANY == GLMSG_METADATA_IMPORT_NONE + 2 &&
	GLMSG_METADATA_IMPORT_ONE == GLMSG_METADATA_IMPORT_NONE + 1, "Count message order");
static const char *countMessage(char text[GAME_TITLE_CAPACITY], enum CatalogMessageId none, unsigned long count)
{
	const char *message = catalogMessage(none + (count > 1 ? 2 : count));
	if (count < 2)
		return message;
	formatText(text, GAME_TITLE_CAPACITY, message, (long)count);
	return text;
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
static void showStatus(struct NativeWindow *ui, BOOL refreshed);

/* Keep the scan dialog and its stack frame out of the main event loop. */
static __attribute__((noinline)) BOOL scanSelectedRepository(struct NativeWindow *, struct NativeSession *);

static BOOL scanSelectedRepository(struct NativeWindow *ui, struct NativeSession *session)
{
	struct Window *window = ui->window;
	struct RepositoryDraft draft = {0};
	if (!chooseNativeScanDrawers(window, &draft, session->savedList.repositories))
		return TRUE;

	if (!beginWindowBusy(ui))
	{
		discardRepositoryDraft(&draft);
		showScanError(window, ERROR_NO_FREE_STORE);
		showReport(ui, GLMSG_SCAN_STATUS_INCOMPLETE);
		return TRUE;
	}
	if (!draft.first)
		drawStatus(ui, catalogMessage(GLMSG_LIBRARY_STATUS_SAVING));
	/* Show the first visited drawer, then throttle redraws. */
	struct ScanFeedback feedback = { ui, scanStatusTime() - 1000000UL };
	const struct RepositoryScanProgress progress = { scanDrawerProgress, &feedback };
	/* Missing volumes are reported with the other scan errors after trying every location. */
	APTR oldWindow = setRequesterWindow(NO_REQUESTERS);
	struct RepositoryScanResult result = scanAndSaveRepositories(&session->savedList, &draft, &progress);
	setRequesterWindow(oldWindow);
	endWindowBusy(ui);
	discardRepositoryDraft(&draft);
	if (result.error)
		showScanError(window, result.error);
	BOOL saved = reportListSaveResult(window, result.save);
	if (!refreshList(ui, GAME_LIST_RELOAD, NULL))
		return FALSE;
	forgetRemovedGames();
	if (!saved)
		showReport(ui, GLMSG_SCAN_STATUS_SAVE_FAILED);
	else if (result.error)
		showReport(ui, GLMSG_SCAN_STATUS_INCOMPLETE);
	else if (result.save == SAVED_LIST_SAVED_CLEANUP_FAILED)
		showReport(ui, GLMSG_LIBRARY_ERROR_SAVE_CLEANUP);
	else if (session->savedList.repositories)
	{
		char text[GAME_TITLE_CAPACITY];
		showNativeMessage(window, catalogMessage(GLMSG_SCAN_DRAWERS_TITLE),
			countMessage(text, GLMSG_SCAN_STATUS_ADDED_NONE, result.added));
	}
	return TRUE;
}

/* Import catalogue metadata, or restore a game data backup. Both fill gaps through one library save. */
static BOOL importSelectedMetadata(struct NativeWindow *ui, struct SavedListSession *session, BOOL restore)
{
	struct Window *window = ui->window;
	const char *title = catalogMessage(restore ? GLMSG_RESTORE_TITLE : GLMSG_METADATA_IMPORT_TITLE);
	const char *pickerTitle = catalogMessage(restore ? GLMSG_RESTORE_PICKER_TITLE : GLMSG_METADATA_IMPORT_PICKER_TITLE);
	enum CatalogMessageId readError = restore ? GLMSG_RESTORE_ERROR_READ : GLMSG_METADATA_IMPORT_ERROR_READ;
	char path[GAME_PATH_CAPACITY];
	enum NativeFilePickResult picked = pickNativeFile(window, pickerTitle, "", path);
	if (picked != NATIVE_FILE_CHOSEN)
	{
		if (picked != NATIVE_FILE_CANCELLED)
			showError(window, picked == NATIVE_FILE_NO_MEMORY ? GLMSG_ALERT_RESOURCE_UNAVAILABLE : readError);
		return TRUE;
	}
	if (!beginWindowBusy(ui))
	{
		showError(window, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
		return TRUE;
	}

	if (!restore)
		drawStatus(ui, catalogMessage(GLMSG_METADATA_IMPORT_STATUS));
	APTR oldWindow = setRequesterWindow(NO_REQUESTERS);
	struct MetadataImportResult result = importGameData(session, path, restore);
	setRequesterWindow(oldWindow);
	endWindowBusy(ui);
	/* The usual footer returns whatever the import or restore did. */
	showStatus(ui, TRUE);
	if (result.error)
	{
		showError(window, result.error == ERROR_NO_FREE_STORE ? GLMSG_ALERT_RESOURCE_UNAVAILABLE : readError);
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

	char text[GAME_TITLE_CAPACITY], warning[GAME_TITLE_CAPACITY * 2];
	const char *message = countMessage(text, GLMSG_METADATA_IMPORT_NONE, result.updated);
	if (result.save == SAVED_LIST_SAVED_CLEANUP_FAILED)
	{
		formatText(warning, sizeof(warning), "%s\n%s", message, catalogMessage(GLMSG_LIBRARY_ERROR_SAVE_CLEANUP));
		message = warning;
	}
	showNativeMessage(window, title, message);
	return TRUE;
}

/* Write every active game to a chosen file. Only a closed backup reports success. */
BOOL backUpGameData(struct Window *window)
{
	const char *title = catalogMessage(GLMSG_BACKUP_TITLE);
	char path[GAME_PATH_CAPACITY], text[GAME_TITLE_CAPACITY];
	enum NativeFilePickResult picked = pickNativeFile(window, catalogMessage(GLMSG_BACKUP_PICKER_TITLE),
		APP_FILE_STEM "_Backup.csv", path);
	if (picked == NATIVE_FILE_CANCELLED)
		return FALSE;
	long games = picked == NATIVE_FILE_CHOSEN ? writeGameDataBackup(path) : -1;
	if (games < 0)
	{
		showError(window, GLMSG_BACKUP_ERROR_WRITE);
		return FALSE;
	}
	formatText(text, sizeof(text), catalogMessage(games == 1 ? GLMSG_BACKUP_ONE : GLMSG_BACKUP_MANY), games);
	showNativeMessage(window, title, text);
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
	formatText(buttons, sizeof(buttons), NATIVE_TWO_BUTTONS, catalogMessage(GLMSG_SCAN_DRAWERS_REMOVE),
		catalogMessage(GLMSG_SETTINGS_AND_DRAWERS_CANCEL));
	const char *separator = strchr(buttons, '|');
	const char *choices = separator && separator[1] ? buttons : "Remove|Cancel";
	if (!askNativeMessage(ui->window, APP_DISPLAY_NAME, choices, message))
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
	setNativeBusy(feedback->window, busy);
}

static struct LaunchResult launchGame(struct Window *window, struct GameRecord *game,
	struct NativeSession *session)
{
	struct LaunchFeedback feedback = { .window = window, .savedList = &session->savedList };
	const struct LaunchHooks hooks = { saveLaunchStats, showLaunchBusy, &feedback };
	struct LaunchResult result = dispatchGame(game, session->settings.saveStatsOnExit, &hooks);
	if (result.status != LAUNCH_SUCCEEDED)
		showError(window, result.status == LAUNCH_MISSING ? GLMSG_GAME_FILE_ERROR_ACCESS : GLMSG_LAUNCH_ERROR_START);
	return result;
}

/* Drop the Search keys waiting to run and any choice they made. The hook keeps adding after head. */
__attribute__((noinline))
static void flushSearchKeys(struct NativeWindow *ui)
{
	ui->searchPlay = NULL;
	ui->searchLaunch = NULL;
	ui->searchHeld = NULL;
	ui->searchInput.tail = ui->searchInput.head;
	ui->searchFlushed = TRUE;
}

/* Clicks, picks and Return keys already queued while the rows or selection changed are ambiguous.
 * Drain the window again at once, so that only input queued meanwhile counts. */
static void fenceQueuedInput(struct NativeWindow *ui)
{
	ui->searchMoved = TRUE;
	SetSignal(ui->searchInput.signal, ui->searchInput.signal);
}

/* The row Search chose is still selected and Search has not been edited since. */
static BOOL searchHoldStands(struct NativeWindow *ui, const struct GameRecord *held)
{
	return held && held == nativeListSelection(&ui->list) && ui->searchChoiceEdits == ui->searchInput.edits;
}

/* Count the raw messages already queued for the window that this accepts. Only each message's Class and
 * Code are read, briefly with task switching off; nothing they point to is followed. */
static ULONG queuedMessages(const struct Window *window, BOOL (*counts)(unsigned long class, unsigned code))
{
	ULONG count = 0;
	Forbid();
	const struct List *messages = &window->UserPort->mp_MsgList;
	for (const struct Node *node = messages->lh_Head; node->ln_Succ; node = node->ln_Succ)
	{
		const struct IntuiMessage *message = (const struct IntuiMessage *)node;
		count += counts(message->Class, message->Code);
	}
	Permit();
	return count;
}

static ULONG queuedInput(const struct NativeWindow *ui)
{
	return queuedMessages(ui->window, windowGameInput);
}

/* After a launch or quick edit, count queued input before sampling the joystick.
 * A held button or direction needs a release before it can act again. */
static void settleInput(struct NativeWindow *ui)
{
	ui->staleInput = queuedInput(ui);
	if (LowLevelBase)
		ui->joystick = ReadJoyPort(1);
}

/* A timer tick or key release can wait through a redraw without taking the keyboard. */
static BOOL takesFocus(unsigned long class, unsigned code)
{
	return class != IDCMP_INTUITICKS && (class != IDCMP_RAWKEY || !(code & IECODE_UP_PREFIX));
}

/* window.class calls this in the application's task for each raw message it takes, before or after
 * translating it, including messages it consumes itself. The last one taken decides whether the
 * event nextWindowEvent then returns came from input queued before a launch returned. */
static ULONG __saveds staleInputHook(struct Hook *hook __asm("a0"), Object *window __asm("a2"),
	const struct IntuiMessage *message __asm("a1"))
{
	(void)window;
	struct NativeWindow *ui = hook->h_Data;
	ui->staleEvent = takeStaleInput(&ui->staleInput, message->Class, message->Code);
	ui->eventQualifier = message->Qualifier;
	return 0;
}

static BOOL settleGame(struct NativeWindow *ui, struct GameRecord *game, BOOL played);

/* Keys typed after the one that played, or while the game ran, belong to no current choice.
 * Return FALSE only when the list could not be shown again. */
static BOOL playGame(struct NativeWindow *ui, struct GameRecord *game, struct NativeSession *session)
{
	const struct GameRecord *held = ui->searchHeld;
	BOOL previewOwed = ui->pendingPreview == game;
	ui->pendingPreview = NULL;
	flushSearchKeys(ui);
	struct LaunchResult result = launchGame(ui->window, game, session);
	if (result.saveOnExit)
		ui->statsChanged = TRUE;
	/* A counted launch moves the game in play history, whether or not it started, and under
	 * either save setting. */
	BOOL shown = result.status < LAUNCH_SUCCEEDED || settleGame(ui, game, TRUE);
	flushSearchKeys(ui);
	/* Search keeps holding the rows for the game it chose while that game stays selected. */
	if (shown && held == game && searchHoldStands(ui, held))
		ui->searchHeld = held;
	/* A still-selected row whose picture had not loaded gets a fresh delay after the launch. */
	if (shown && previewOwed && ui->detailsShown && game == nativeListSelection(&ui->list))
	{
		ui->pendingPreview = game;
		ui->previewWait = 2;
	}
	/* Input queued by now was admitted before the list settled. Anything after it is fresh. */
	settleInput(ui);
	return shown;
}

enum { DETAILS_PROMPT, DETAILS_GAME, DETAILS_NONE };

static BOOL libraryEmpty(void)
{
	for (const struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
		if (gameIsActive(game))
			return FALSE;
	return TRUE;
}

__attribute__((noinline))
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

/* OM_UPDATE redraws the pane when the page changes. Only a shown strip in the open window gets here. */
static void showDetailsPage(struct NativeWindow *ui, ULONG page)
{
	if (ui->detailsPageShown == page)
		return;
	ui->detailsPageShown = page;
	struct TagItem tags[] = { { PAGE_Current, page }, { TAG_DONE, 0 } };
	gadgetMethod(ui->detailsPage, ui->window, OM_UPDATE, tags, NULL, 0);
}

/* Format one field line from its editor caption, which ends in its colon, and the value after it.
 * A missing value shows a dash, so every field keeps its line. */
static void setDetailField(struct NativeWindow *ui, int line, enum CatalogMessageId caption, const char *value)
{
	formatText(ui->detailText[line], GAME_TITLE_CAPACITY, "%s %s", catalogMessage(caption), *value ? value : "-");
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
		/* Year and Players stay in the list. */
		int line = NATIVE_DETAIL_GENRE_LINE;
		setDetailField(ui, line++, GLMSG_GAME_INFO_GENRE, genreLabel(game->genre, ""));
		setDetailField(ui, line++, GLMSG_GAME_INFO_PUBLISHER, gamePublisher(game));
		setDetailField(ui, line++, GLMSG_GAME_INFO_DEVELOPER, metadataDeveloper(game->metadata));
		setDetailField(ui, line, GLMSG_GAME_CHIPSET, game->chipset);
	}
	/* Draw only when the game page is already visible. */
	struct Window *window = game && ui->detailsPageShown == DETAILS_GAME ? ui->window : NULL;
	if (window && ui->detailTextArea)
		redrawNativePreviewGadget(ui->detailTextArea, window);
}

/* Show the game page before loading its preview, and release the preview before leaving. */
static void showSelectedDetails(struct NativeWindow *ui, const struct GameRecord *game, BOOL deferPreview)
{
	/* With no game this only empties the text behind the prompt. */
	showDetailsText(ui, game);
	if (!game)
	{
		ui->pendingPreview = NULL;
		if (ui->detailsPageShown == DETAILS_GAME)
			updateNativePreview(&ui->preview, ui->window, NULL);
	}
	showDetailsPage(ui, detailsPageForSelection(ui, game));
	if (game)
	{
		fitNativePreview(&ui->preview, ui->window, ui->layout, ui->list.games);
	}
	/* A move clears the old artwork at once. The new one waits for the selection to settle. */
	if (game && deferPreview)
	{
		if (!ui->pendingPreview)
			updateNativePreview(&ui->preview, ui->window, NULL);
		ui->pendingPreview = game;
		ui->previewWait = 2;
	}
	else if (game)
	{
		ui->pendingPreview = NULL;
		updateNativePreview(&ui->preview, ui->window, game);
	}
}

/* Keep the menus in step with the highlighted game and the window: which commands are available, which
 * way each quick edit goes and which View items are checked. The labels change in place. The menus were
 * laid out with the wider label of each pair, so either fits. */
static void syncMenus(struct NativeWindow *ui, const struct GameRecord *game)
{
	enum { MENU_GAME = 1, MENU_STANDALONE = 2, MENU_FAVOURITE = 4, MENU_HIDDEN = 8 };
	struct GameListCommands commands = gameListCommands(game);
	const struct NativeSettings *settings = ui->settings;
	/* Each checkable item has the bit of its action. */
	ULONG state = 0;
	if (ui->detailsShown)
		state |= 1UL << CMD_TOGGLE_DETAILS;
	if (ui->list.groupIndex == LIBRARY_VIEW_HIDDEN)
		state |= 1UL << CMD_TOGGLE_HIDDEN_VIEW;
	if (!settings->searchOnEnter)
		state |= 1UL << CMD_LIVE_SEARCH;
	if (settings->rememberView)
		state |= 1UL << CMD_REMEMBER_VIEW;
	if (!settings->saveStatsOnExit)
		state |= 1UL << CMD_SAVE_BEFORE_LAUNCH;
	if (commands.gameCommands)
	{
		state |= MENU_GAME;
		if (commands.removeStandalone)
			state |= MENU_STANDALONE;
		if (game->favourite)
			state |= MENU_FAVOURITE;
		if (game->hidden)
			state |= MENU_HIDDEN;
	}
	if (state == ui->menuState)
		return;
	ui->menuState = state;
	struct Window *window = ui->window;
	struct Menu *menus = window->MenuStrip;
	ClearMenuStrip(window);
	ULONG index = 0;
	for (struct Menu *menu = menus; menu; menu = menu->NextMenu, index++)
		for (struct MenuItem *item = menu->FirstItem; item; item = item->NextItem)
		{
			ULONG action = (ULONG)GTMENUITEM_USERDATA(item);
			UWORD flag = ITEMENABLED;
			ULONG wanted = MENU_GAME;
			enum CatalogMessageId label = 0;
			if (action == CMD_REMOVE_STANDALONE_GAME)
				wanted = MENU_STANDALONE;
			else if (item->Flags & CHECKIT)
			{
				flag = CHECKED;
				wanted = 1UL << action;
			}
			else if (index != GAME_MENU || action == MENU_SEPARATOR)
				continue;
			else if (action == CMD_TOGGLE_FAVOURITE)
				label = state & MENU_FAVOURITE ? GLMSG_MENU_PLAY_REMOVE_FAVOURITE : GLMSG_MENU_PLAY_ADD_FAVOURITE;
			else if (action == CMD_TOGGLE_HIDDEN_GAME)
				label = state & MENU_HIDDEN ? GLMSG_MENU_PLAY_UNHIDE : GLMSG_MENU_PLAY_HIDE;
			item->Flags &= ~flag;
			if (state & wanted)
				item->Flags |= flag;
			if (label)
				((struct IntuiText *)item->ItemFill)->IText = (UBYTE *)catalogMessage(label);
		}
	/* ResetMenuStrip only covers CHECKED and ITEMENABLED. A new label needs the full attachment. */
	SetMenuStrip(window, menus);
}

/* WA_Title keeps the pointer, so the selected title is formatted into the window's buffer. */
static void showGame(struct NativeWindow *ui, const struct GameRecord *game, BOOL deferPreview)
{
	const char *title = APP_DISPLAY_NAME;
	if (game)
	{
		char buffer[GAME_TITLE_CAPACITY];
		formatText(ui->title, sizeof(ui->title), "%s - %s", APP_DISPLAY_NAME,
			gameListTitle(game, buffer, sizeof(buffer)));
		title = ui->title;
	}
	setObjectAttribute(ui->object, WA_Title, title);
	syncMenus(ui, game);
	if (ui->detailsShown)
		showSelectedDetails(ui, game, deferPreview);
}

static BOOL searchFieldActive(const struct NativeWindow *ui)
{
	return (((const struct Gadget *)ui->list.search)->Flags & GFLG_SELECTED) != 0;
}

/* Share the layout library call across all the Search and Clear All focus changes. */
static __attribute__((noinline)) BOOL focusControl(struct NativeWindow *ui, Object *control)
{
	return ActivateLayoutGadget((struct Gadget *)ui->layout, ui->window, NULL, (ULONG)control) != 0;
}

/* The count and what Search would do next. A command's refresh always draws it. Otherwise it is
 * drawn only when it changes. A scan or save report stays through ticks, including a tick that applies
 * Search text typed before the report, until Search is edited again. */
static void showStatus(struct NativeWindow *ui, BOOL refreshed)
{
	if (ui->reportShown)
	{
		if (!refreshed && ui->reportEdits == ui->searchInput.edits)
			return;
		ui->reportShown = FALSE;
		refreshed = TRUE;
	}
	struct NativeListView *list = &ui->list;
	ULONG count = nativeListCount(list);
	BOOL empty = !count && libraryEmpty();
	/* Return plays only the row Up or Down chose, with no edit or lost key since and Search still active. */
	BOOL play = searchHoldStands(ui, ui->searchPlay) &&
		!ui->searchInput.overflow && searchFieldActive(ui);
	enum GameListStatus status = gameListStatus(&list->state, nativeStringValue(list->search), empty, count, play);
	if (!refreshed && status == ui->statusShown && count == ui->statusCount)
		return;
	ui->statusShown = status;
	ui->statusCount = count;
	static const CatalogSlot messages[] = {
		[GAME_LIST_STATUS_COUNT] = GLMSG_LIBRARY_STATUS_VISIBLE_COUNT,
		[GAME_LIST_STATUS_PENDING] = GLMSG_LIBRARY_STATUS_PENDING_SEARCH,
		[GAME_LIST_STATUS_LIVE_HINT] = GLMSG_LIBRARY_SEARCH_LIVE_HINT,
		[GAME_LIST_STATUS_SELECT] = GLMSG_LIBRARY_STATUS_SELECT_COUNT,
		[GAME_LIST_STATUS_PLAY] = GLMSG_LIBRARY_STATUS_PLAY_COUNT,
	};
	enum CatalogMessageId message = !count && status == GAME_LIST_STATUS_COUNT ?
		(empty ? GLMSG_LIBRARY_STATUS_EMPTY : GLMSG_LIBRARY_STATUS_NO_MATCHES) : messages[status];
	const char *text = catalogMessage(message);
	/* Only the count messages are formats. A plain label may hold a literal percent. */
	if (count && status != GAME_LIST_STATUS_PENDING && status != GAME_LIST_STATUS_LIVE_HINT)
		formatText(ui->statusText, sizeof(ui->statusText), text, (long)count);
	else
		copyText(ui->statusText, text, sizeof(ui->statusText));
	drawStatus(ui, ui->statusText);
}

/* Clear All is available while there is something to reset. When it goes, the keyboard returns
 * to Search. */
static void syncClearFilters(struct NativeWindow *ui)
{
	struct NativeListView *list = &ui->list;
	BOOL enabled = gameListFiltered(&list->state, nativeStringValue(list->search), list->groupIndex,
		list->choices.genres.selected, list->choices.chipsets.selected);
	if (!ui->window || enabled == ui->clearEnabled)
		return;
	ui->clearEnabled = enabled;
	setNativeAttribute(ui->clear, ui->window, GA_Disabled, !enabled);
	if (!enabled && !searchFieldActive(ui))
		ui->searchFocused = focusControl(ui, list->search);
}

static BOOL applyListSearch(struct NativeWindow *ui, enum GameListEvent event, const char *search,
	const struct GameRecord *edited);

/* Return from Search plays nothing until Up or Down chooses a row again. */
static void cancelSearchPlay(struct NativeWindow *ui)
{
	ui->searchPlay = NULL;
	ui->searchLaunch = NULL;
	ui->searchHeld = NULL;
}

/* The rows stayed but none is selected. */
static void showNoSelection(struct NativeWindow *ui)
{
	showStatus(ui, TRUE);
	showGame(ui, NULL, FALSE);
	syncClearFilters(ui);
}


/* A live tick applies the Search text unless a choice or a Return launch stands, or Search keys are
 * queued. The hook edits at any time, so the text and the hold decision use one edit count, and an edit
 * since then leaves the tick to the next one. The refresh applies that text, never text typed after it. */
static BOOL searchTick(struct NativeWindow *ui)
{
	const struct SearchInput *input = &ui->searchInput;
	char draft[GAME_TITLE_CAPACITY];
	UWORD edits = input->edits;
	BOOL changed = ui->searchTickEdits != edits;
	ui->searchTickEdits = edits;
	copyText(draft, nativeStringValue(ui->list.search), sizeof(draft));
	if ((changed && draft[0]) || searchHoldsRows(ui->searchHeld, ui->searchLaunch, ui->searchChoiceEdits, edits,
	    input->tail != input->head) || edits != input->edits)
	{
		syncClearFilters(ui);
		return TRUE;
	}
	return applyListSearch(ui, GAME_LIST_TICK, draft, NULL);
}

static BOOL refreshList(struct NativeWindow *ui, enum GameListEvent event, const struct GameRecord *edited)
{
	return applyListSearch(ui, event, nativeStringValue(ui->list.search), edited);
}

static void syncChoiceWidths(struct NativeWindow *ui);

static BOOL applyListSearch(struct NativeWindow *ui, enum GameListEvent event, const char *search,
	const struct GameRecord *edited)
{
	UBYTE focusChanges = ui->searchInput.focusChanges;
	BOOL keepSearch = (event == GAME_LIST_TICK || event == GAME_LIST_SEARCH) &&
		searchFieldActive(ui) && nativeListSelection(&ui->list);
	enum NativeListUpdate updated = updateNativeList(&ui->list, ui->window, event, search, edited);
	if (updated == NATIVE_LIST_ERROR)
		return FALSE;
	BOOL restoreSearch = FALSE;
	if (updated == NATIVE_LIST_REFRESHED)
	{
		/* A rebuilt list has no row that Up or Down chose. */
		cancelSearchPlay(ui);
		showStatus(ui, event != GAME_LIST_TICK);
		const struct GameRecord *selected = nativeListSelection(&ui->list);
		/* Recent can reorder the played row and reselect it. Its Details already describe that row. */
		if (event != GAME_LIST_KEEP_QUERY || !edited || edited != selected)
			showGame(ui, selected, FALSE);
		restoreSearch = keepSearch && !selected;
	}
	/* Only these events change a chooser's selection or labels. Search and row updates leave them. */
	if (event == GAME_LIST_FILTER || event == GAME_LIST_RESET ||
	    event == GAME_LIST_EDIT || event == GAME_LIST_TOOLTYPES ||
	    event == GAME_LIST_RELOAD)
		syncChoiceWidths(ui);
	syncClearFilters(ui);
	/* Relayout can deactivate Search when the highlighted row leaves. A native Tab or waiting
	 * window input takes precedence over restoring the field. */
	struct Window *window = ui->window;
	if (restoreSearch && !searchFieldActive(ui) && (window->Flags & WFLG_WINDOWACTIVE) && !window->ReqCount &&
	    !queuedMessages(window, takesFocus) && focusChanges == ui->searchInput.focusChanges)
		ui->searchFocused = focusControl(ui, ui->list.search);
	return TRUE;
}

static Object *newDetailsPage(struct NativeWindow *ui, struct Screen *screen, ULONG page)
{
	Object *metadata = newNativeDetailText(&ui->preview, screen, ui->detailText);
	Object *game = OwnedLayout(FixedTag(InnerGap), FixedTag(DetailsInset),
		LayoutOwnedChild(metadata), LayoutMinWidth(ui->textWidthMin));
	Object *promptText = newTextLine(catalogMessage(GLMSG_DETAILS_EMPTY), NATIVE_TEXT_CENTER);
	/* A long translated prompt can be clipped within the window. */
	Object *prompt = OwnedLayout(FixedTag(Vertical),
		LayoutOwnedChild(promptText), LayoutMinWidth(ui->textWidthMin));
	Object *blank = nativeWidget(LayoutBase, (const UBYTE[]){ NativeTagEnd });
	Object *pages = game && prompt && blank ? PageObject,
		PAGE_NoDispose, TRUE,
		PAGE_Add, prompt,
		PAGE_Add, game,
		PAGE_Add, blank,
		PAGE_Current, page,
	End : NULL;
	if (!pages)
	{
		disposeNativeObject(prompt);
		disposeNativeObject(game);
		disposeNativeObject(blank);
		return NULL;
	}
	setObjectAttribute(pages, PAGE_NoDispose, FALSE);
	ui->detailsPageShown = page;
	ui->detailTextArea = metadata;
	configureNativePreview(&ui->preview, game);
	return pages;
}

/* The strip and its preview are created only while shown. Collapsing it skips preview loading. */
static BOOL showDetails(struct NativeWindow *ui, struct Screen *screen, BOOL shown)
{
	ui->detailsShown = FALSE;
	ui->pendingPreview = NULL;
	if (ui->detailsPage)
	{
		detachNativePreview(&ui->preview);
		SetNativeAttrs(ui->details, ui->window, ValueTag(LAYOUT_RemoveChild, ui->detailsPage), FixedTag(NoDetailsGap));
		ui->detailsPage = NULL;
		ui->detailTextArea = NULL;
	}
	ULONG lowerHeight = ui->footerHeight;
	if (shown)
	{
		const struct GameRecord *game = ui->window ? nativeListSelection(&ui->list) : NULL;
		/* No page exists yet, so the text is only formatted. */
		showDetailsText(ui, game);
		ui->detailsPage = newDetailsPage(ui, screen, detailsPageForSelection(ui, game));
		if (!ui->detailsPage)
			return FALSE;
		/* Size the strip within the root layout regardless of which page is displayed. */
		ULONG height = nativeDetailsMaxHeight(&ui->preview);
		SetNativeAttrs(ui->details, ui->window, FixedTag(DetailsGap),
			ValueTag(Child, ui->detailsPage), ValueTag(CHILD_MaxHeight, height),
			FixedTag(NoCache));
		ui->detailsShown = TRUE;
		lowerHeight += height + NATIVE_DETAILS_GAP;
	}
	SetNativeAttrs(ui->layout, ui->window, ValueTag(LAYOUT_ModifyChild, ui->lower),
		ValueTag(CHILD_MaxHeight, lowerHeight));
	return TRUE;
}

static BOOL setDetailsVisible(struct NativeWindow *ui, BOOL shown)
{
	if (shown == ui->detailsShown)
		return TRUE;
	if (!showDetails(ui, ui->window->WScreen, shown))
		return FALSE;
	sendMessage(ui->object, (Msg)&(ULONG){ WM_RETHINK });
	const struct GameRecord *game = nativeListSelection(&ui->list);
	syncMenus(ui, game);
	if (shown && game)
	{
		fitNativePreview(&ui->preview, ui->window, ui->layout, ui->list.games);
		updateNativePreview(&ui->preview, ui->window, game);
	}
	return TRUE;
}

/* Empty Search and choose the first entry of each chooser, in one refresh. Sort order,
 * Details and the saved startup view stay. The window event that asked already dropped queued Search
 * keys and any row Search chose. */
static BOOL clearFilters(struct NativeWindow *ui)
{
	struct NativeListView *list = &ui->list;
	struct Window *window = ui->window;
	if (!ui->clearEnabled)
		return TRUE;
	setNativeAttribute(list->search, window, STRINGA_TextVal, (ULONG)"");
	/* Search text that was never applied enabled Clear All alone. The same rows stay and, as after a
	 * rebuild, none is selected and the first is at the top. */
	if (!gameListFiltered(&list->state, "", list->groupIndex, list->choices.genres.selected,
	    list->choices.chipsets.selected))
	{
		SetNativeAttrs(list->games, window, ValueTag(LISTBROWSER_Selected, ~0UL), FixedTag(Top));
		showNoSelection(ui);
		return TRUE;
	}
	setNativeListGroup(list, LIBRARY_VIEW_ALL);
	list->choices.genres.selected = list->choices.chipsets.selected = 0;
	setNativeAttribute(list->group, window, CHOOSER_Selected, 0);
	setNativeAttribute(list->genreChooser, window, CHOOSER_Selected, 0);
	setNativeAttribute(list->chipsets, window, CHOOSER_Selected, 0);
	return applyListSearch(ui, GAME_LIST_RESET, "", NULL);
}

/* After a game's flags or play history changed: take its row out if it left the view, or list Recently
 * Played again with the game first and still selected when its own order changed. Otherwise the rows,
 * artwork and Details stay as they are and only the Game menu changes. Return FALSE only when the list
 * could not be shown again. */
static BOOL settleGame(struct NativeWindow *ui, struct GameRecord *game, BOOL played)
{
	struct NativeListView *list = &ui->list;
	if (!gameInView(game, list->groupIndex))
	{
		/* Return, clicks, picks and Search keys queued while the row went meant it. */
		flushSearchKeys(ui);
		fenceQueuedInput(ui);
		BOOL shown = TRUE;
		/* If the row could not be taken out in place, list the same query again with nothing selected. */
		if (removeNativeRow(list, ui->window, game))
			showNoSelection(ui);
		else
			shown = refreshList(ui, GAME_LIST_KEEP_QUERY, NULL);
		/* Search keys typed while the row went meant it too. */
		flushSearchKeys(ui);
		return shown;
	}
	else if (played && list->groupIndex == LIBRARY_VIEW_RECENTLY_PLAYED && nativeListMovesFirst(list, game))
		return refreshList(ui, GAME_LIST_KEEP_QUERY, game);
	else
		syncMenus(ui, game);
	return TRUE;
}

/* Add or remove a favourite, or hide or unhide the highlighted game, saved at once through the same
 * protected replacement as Edit Game Details. A failed save reports why and changes nothing. */
static BOOL toggleGameFlag(struct NativeWindow *ui, struct NativeSession *session, struct GameRecord *game, BOOL hide)
{
	/* The draft shares the game's metadata, which the save only reads. */
	struct GameRecord draft;
	copyGameRecord(&draft, game);
	int *flag = hide ? &draft.hidden : &draft.favourite;
	*flag = !*flag;
	enum SavedListSaveResult saved = saveEditedGameList(&session->savedList, game, &draft);
	/* Every refused quick edit says so, not only the first on a protected list. */
	BOOL shown = TRUE;
	if (reportListSaveResult(ui->window, saved == SAVED_LIST_PROTECTED ? SAVED_LIST_WARN_PROTECTED : saved))
	{
		copyGameRecord(game, &draft);
		shown = settleGame(ui, game, FALSE);
	}
	/* Raw input queued and a joystick held until the save, any requester and the rows settled meant the
	 * old state. Anything after it is fresh. */
	settleInput(ui);
	return shown;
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

/* The widest of the texts, with room for the pop-up glyph and frame of a compact chooser. */
static ULONG choiceWidth(struct Screen *screen, const char *const *texts, unsigned count, ULONG widest)
{
	for (unsigned i = 0; i < count; i++)
	{
		ULONG width = textWidth(screen, texts[i]);
		if (width > widest)
			widest = width;
	}
	return widest + screen->Font->ta_YSize + 28;
}

/* Twelve average letters. Its last ten are the shorter sample. */
#define MEASURE_LETTERS "nnnnnnnnnnnn"

static void measureControls(struct NativeWindow *ui, struct Screen *screen)
{
	ui->searchWidth = textWidth(screen, &MEASURE_LETTERS[2]);
	/* Each library view must fit when selected. */
	ui->groupChoiceWidth = choiceWidth(screen, ui->list.libraryLabels, LIBRARY_VIEW_COUNT, 0);
	/* Labels arrive after the list loads. Genre and Chipset fit their caption and the unset value up to
	 * twelve glyphs, and Genre also fits a short genre. Longer values are clipped in the box and shown in
	 * full in the menu. */
	ULONG unset = textWidth(screen, catalogMessage(GLMSG_GAME_GENRE_UNSPECIFIED));
	/* Status and details text is clipped rather than widening the window. */
	ui->textWidthMin = textWidth(screen, MEASURE_LETTERS);
	if (unset > ui->textWidthMin)
		unset = ui->textWidthMin;
	const char *genre[] = { catalogMessage(GLMSG_LIBRARY_GENRE_ANY), &MEASURE_LETTERS[2] };
	const char *chipset = catalogMessage(GLMSG_LIBRARY_CHIPSET_ANY);
	ui->genreChoiceWidth = choiceWidth(screen, genre, 2, unset);
	ui->chipsetWidth = choiceWidth(screen, &chipset, 1, unset);
}

/* Record each chooser's closed width for its selected caption. TRUE when any width changed. */
static BOOL measureChoiceCaptions(struct NativeWindow *ui, struct Screen *screen)
{
	BOOL changed = FALSE;
	for (int choice = NATIVE_CHOICE_GROUP; choice <= NATIVE_CHOICE_CHIPSET; choice++)
	{
		const char *caption = nativeChoiceCaption(&ui->list, choice);
		UWORD width = choiceWidth(screen, &caption, 1, 0);
		changed |= width != ui->choiceWidths[choice];
		ui->choiceWidths[choice] = width;
	}
	return changed;
}

/* After a list refresh, a chooser whose caption width changed resizes within the chooser row alone. The
 * row's place, the window and the other sections stay. Clearing the group first removes what a narrower
 * chooser no longer covers. */
static void syncChoiceWidths(struct NativeWindow *ui)
{
	struct Window *window = ui->window;
	if (!window || !measureChoiceCaptions(ui, window->WScreen))
		return;
	redrawNativeLayout(ui->choiceRow, ui->choosers, window);
}

static BOOL searchEdited(const struct SGWork *work)
{
	/* These operations end a choice even if the resulting text is identical. */
	const ULONG editMask = (1UL << EO_DELBACKWARD) | (1UL << EO_DELFORWARD) | (1UL << EO_RESET) |
		(1UL << EO_REPLACECHAR) | (1UL << EO_INSERTCHAR) | (1UL << EO_BIGCHANGE) |
		(1UL << EO_UNDO) | (1UL << EO_CLEAR);
	/* A cursor move only changes the caret, even if the proposed buffer differs. */
	if (work->EditOp == EO_MOVECURSOR)
		return FALSE;
	if (work->EditOp < sizeof(editMask) * CHAR_BIT && (editMask & (1UL << work->EditOp)))
		return TRUE;
	/* For other operations, check the text only if the gadget will use it. */
	if (!(work->Actions & SGA_USE))
		return FALSE;
	if (work->NumChars != work->StringInfo->NumChars)
		return TRUE;
	for (WORD i = 0; i < work->NumChars; i++)
		if (work->WorkBuffer[i] != work->PrevBuffer[i])
			return TRUE;
	return FALSE;
}

/* string.gadget calls this in input.device's task after its own edit. It only records and wakes. */
static ULONG __saveds searchEditHook(struct Hook *hook __asm("a0"), struct SGWork *work __asm("a2"),
	ULONG *command __asm("a1"))
{
	struct SearchInput *input = hook->h_Data;
	if (*command != SGH_KEY)
	{
		if (*command != SGH_CLICK)
			return 0;
		/* A click places the cursor natively. It also ends any choice Up or Down made. */
		input->edits++;
		goto wake;
	}
	const struct InputEvent *event = work->IEvent;
	enum SearchKey key = event && event->ie_Class == IECLASS_RAWKEY ?
		searchKey(event->ie_Code, event->ie_Qualifier) : SEARCH_KEY_NATIVE;
	if (key == SEARCH_KEY_NATIVE)
	{
		/* Intuition can consume Tab itself while the list is being rebuilt. */
		if (work->Actions & (SGA_NEXTACTIVE | SGA_PREVACTIVE))
			input->focusChanges++;
		/* A release cannot edit the field or end an arrow's choice. */
		if ((event && event->ie_Class == IECLASS_RAWKEY && (event->ie_Code & IECODE_UP_PREFIX)) ||
		    !searchEdited(work))
			return ~0UL;
		input->edits++;
	}
	else
	{
		/* Keep the field active with its text and cursor as they were. */
		work->Actions &= ~(SGA_USE | SGA_END | SGA_REUSE | SGA_BEEP | SGA_REDISPLAY |
			SGA_NEXTACTIVE | SGA_PREVACTIVE);
		UBYTE head = input->head;
		UBYTE next = (head + 1) % SEARCH_COMMAND_SLOTS;
		if (key == SEARCH_KEY_IGNORE)
			goto wake;
		if (input->overflow || next == input->tail)
			input->overflow = TRUE;
		else
		{
			struct SearchCommand *slot = &input->commands[head];
			WORD length = work->NumChars < 0 ? 0 : work->NumChars;
			if (length > GAME_TITLE_CAPACITY - 1)
				length = GAME_TITLE_CAPACITY - 1;
			memcpy(slot->text, work->WorkBuffer, (size_t)length);
			slot->text[length] = '\0';
			slot->key = key;
			slot->edits = input->edits;
			/* Publish the slot only once it is complete. */
			__asm volatile("" ::: "memory");
			input->head = next;
		}
	}
wake:
	if (input->signal)
		Signal(input->owner, input->signal);
	return ~0UL;
}

/* The Search caption and field across the whole toolbar. */
static Object *newSearchRow(struct NativeWindow *ui)
{
	Object *caption = newTextLine(catalogMessage(GLMSG_LIBRARY_SEARCH_LABEL), NATIVE_TEXT_LEFT);
	ui->searchInput.hook.h_Entry = (HOOKFUNC)searchEditHook;
	ui->searchInput.hook.h_Data = &ui->searchInput;
	ui->list.search = NativeWidget(StringBase, ValueTag(GA_ID, GID_SEARCH), FixedTag(GA_RelVerify), FixedTag(GA_TabCycle),
		ValueTag(STRINGA_MaxChars, GAME_TITLE_CAPACITY - 1), RuntimeTag(STRINGA_EditHook, &ui->searchInput.hook));
	return OwnedLayout(
		LayoutOwnedChild(caption), FixedTag(NaturalWidth),
		LayoutOwnedChild(ui->list.search), LayoutMinWidth(ui->searchWidth));
}

static Object *newFilterChooser(ULONG id, const char **labels, const struct SessionChoiceList *choices)
{
	Object *chooser = NativeWidget(ChooserBase, ValueTag(GA_ID, id), FixedTag(GA_RelVerify), FixedTag(GA_TabCycle),
		FixedTag(CHOOSER_PopUp), FixedTag(CHOOSER_AutoFit), ValueTag(CHOOSER_MaxLabels, SHRT_MAX),
		ValueTag(CHOOSER_LabelArray, labels), ValueTag(CHOOSER_Selected, choices->selected));
	if (chooser && nativeChooserLabelCount(chooser) != choices->count + 1)
	{
		disposeNativeObject(chooser);
		return NULL;
	}
	return chooser;
}

/* The choosers take the closed width of their selected captions, from the start of their group and with
 * the layout's gap between them. A group too narrow for all three keeps the captions narrower than an
 * equal share whole and gives the others equal room, where the chooser clips its caption. The surplus
 * takes the rest of the group. The group's minimum, and so the window's, stays the measured reserve. */
static void packChoosers(const struct NativeWindow *ui, Msg message)
{
	struct Gadget *box[] = { (struct Gadget *)ui->list.group, (struct Gadget *)ui->list.genreChooser,
		(struct Gadget *)ui->list.chipsets };
	const struct Gadget *group = (const struct Gadget *)ui->choosers;
	WORD gap = box[1]->LeftEdge - box[0]->LeftEdge - box[0]->Width;
	LONG wanted[3], room = group->Width - 2 * gap;
	LONG share = room / 3;
	for (int i = 0; i < 3; i++)
		wanted[i] = ui->choiceWidths[i] ? ui->choiceWidths[i] : box[i]->Width;
	/* Give unused pixels to the captions that still need them. Each pass
	 * either fits another caption or finds the final width. */
	for (;;)
	{
		LONG remaining = room;
		int wide = 0;
		for (int i = 0; i < 3; i++)
			if (wanted[i] <= share)
				remaining -= wanted[i];
			else
				wide++;
		if (!wide || remaining / wide <= share)
			break;
		share = remaining / wide;
	}
	WORD left = group->LeftEdge;
	for (int i = 0; i < 3; i++)
	{
		LONG width = wanted[i] < share ? wanted[i] : share;
		box[i]->LeftEdge = left;
		box[i]->Width = width > 1 ? width : 1;
		sendMessage((Object *)box[i], message);
		left += box[i]->Width + gap;
	}
	struct Gadget *surplus = (struct Gadget *)ui->choiceSurplus;
	LONG rest = group->LeftEdge + group->Width - left;
	surplus->LeftEdge = left;
	surplus->Width = rest > 0 ? rest : 0;
	sendMessage((Object *)surplus, message);
}

/* The chooser row lists Clear All before the choosers, so the layout's Tab cycle stays Search, Clear All,
 * View, Genre, Chipset, as when Clear All sat beside Search. Once the layout has placed them in that order,
 * the choosers move to the row's start and Clear All to its end, keeping their sizes and the gap. */
static ULONG __saveds layoutChoiceRow(Class *layoutClass __asm("a0"), Object *row __asm("a2"),
	Msg message __asm("a1"))
{
	ULONG result = sendClassMessage(layoutClass->cl_Super, row, message);
	const struct NativeWindow *ui = (const struct NativeWindow *)layoutClass->cl_UserData;
	struct Gadget *clear = (struct Gadget *)ui->clear, *choosers = (struct Gadget *)ui->choosers;
	if (message->MethodID == GM_LAYOUT && clear->LeftEdge < choosers->LeftEdge)
	{
		WORD left = clear->LeftEdge;
		WORD gap = choosers->LeftEdge - left - clear->Width;
		choosers->LeftEdge = left;
		clear->LeftEdge = left + choosers->Width + gap;
		sendMessage((Object *)choosers, message);
		sendMessage((Object *)clear, message);
	}
	if (message->MethodID == GM_LAYOUT)
		packChoosers(ui, message);
	return result;
}

static Object *newChoiceRow(struct NativeWindow *ui)
{
	struct NativeListView *list = &ui->list;
	list->group = NativeWidget(ChooserBase, ValueTag(GA_ID, GID_LIBRARY), FixedTag(GA_RelVerify),
		FixedTag(GA_TabCycle), FixedTag(CHOOSER_PopUp), FixedTag(CHOOSER_AutoFit),
		ValueTag(CHOOSER_LabelArray, list->libraryLabels), ValueTag(CHOOSER_Selected, list->groupIndex));
	list->genreChooser = newFilterChooser(GID_GENRE, list->genreLabels, &list->choices.genres);
	list->chipsets = newFilterChooser(GID_CHIPSET, list->chipsetLabels, &list->choices.chipsets);
	ui->clear = NativeWidget(ButtonBase, ValueTag(GA_ID, CMD_CLEAR_FILTERS), FixedTag(GA_RelVerify), FixedTag(GA_TabCycle),
		ValueTag(GA_Disabled, TRUE), ValueTag(GA_Text, catalogMessage(GLMSG_LIBRARY_CLEAR_FILTERS)));
	Object *surplus = ui->choiceSurplus = nativeWidget(LayoutBase, (const UBYTE[]){ NativeTagEnd });
	/* The compact choosers stay together and any surplus width follows them. */
	Object *choosers = ui->choosers = OwnedLayout(FixedTag(ToolbarGap),
		LayoutOwnedChild(list->group), LayoutMinWidth(ui->groupChoiceWidth), FixedTag(NaturalWidth),
		LayoutOwnedChild(list->genreChooser), LayoutMinWidth(ui->genreChoiceWidth), FixedTag(NaturalWidth),
		LayoutOwnedChild(list->chipsets), LayoutMinWidth(ui->chipsetWidth), FixedTag(NaturalWidth),
		LayoutOwnedChild(surplus));
	Class *rowClass = ui->choiceRowClass = MakeClass(NULL, NULL, LAYOUT_GetClass(), 0, 0);
	if (!rowClass)
	{
		disposeNativeObject(choosers);
		disposeNativeObject(ui->clear);
		return NULL;
	}
	rowClass->cl_Dispatcher.h_Entry = (HOOKFUNC)layoutChoiceRow;
	rowClass->cl_UserData = (ULONG)ui;
	return ui->choiceRow = ownedLayout(rowClass, NativeFields(FixedTag(ToolbarGap),
		LayoutOwnedChild(ui->clear), FixedTag(NaturalWidth),
		LayoutOwnedChild(choosers)));
}

static Object *newRootLayout(struct NativeWindow *ui, struct Screen *screen)
{
	if (!prepareNativeListChoices(&ui->list))
		return NULL;
	Object *searchRow = newSearchRow(ui);
	Object *choiceRow = newChoiceRow(ui);
	ui->list.games = NativeWidget(ListBrowserBase, ValueTag(GA_ID, GID_GAMES), FixedTag(GA_RelVerify),
		ValueTag(LISTBROWSER_ColumnInfo, ui->list.columns), FixedTag(LISTBROWSER_ColumnTitles),
		FixedTag(LISTBROWSER_TitleClickable), FixedTag(LISTBROWSER_ShowSelected),
		FixedTag(LISTBROWSER_MinVisible), ValueTag(LISTBROWSER_Labels, &ui->list.rows));
	ui->details = NativeLayout(FixedTag(Vertical));
	Object *toolbar = OwnedLayout(FixedTag(Vertical), FixedTag(ToolbarGap),
		LayoutOwnedChild(searchRow), FixedTag(NaturalHeight),
		LayoutOwnedChild(choiceRow), FixedTag(NaturalHeight));
	/* The status line sits in a shallow recessed footer, inset a little from its left edge. */
	ui->status = newTextLine(catalogMessage(GLMSG_LIBRARY_STATUS_LOADING), NATIVE_TEXT_LEFT);
	Object *footer = OwnedLayout(FixedTag(Recessed), FixedTag(StatusInset), LayoutOwnedChild(ui->status));
	if (footer)
	{
		struct LayoutLimits limits;
		LayoutLimits((struct Gadget *)footer, &limits, screen->RastPort.Font, screen);
		ui->footerHeight = limits.MinHeight;
	}
	/* The details strip changes its group's and the root's minimum when it is toggled. */
	ui->lower = OwnedLayout(FixedTag(Vertical), FixedTag(Tight),
		LayoutOwnedChild(ui->details), FixedTag(NoCache),
		LayoutOwnedChild(footer), FixedTag(NaturalHeight), LayoutMinWidth(ui->textWidthMin));
	/* Equal gaps separate the toolbar, the list, the details strip and the footer. Visible margins keep
	 * Search off the title bar and the footer off the bottom border. The list keeps its minimum height,
	 * then the Details strip can reach its cap before the list takes the rest of the space. */
	Object *root = OwnedLayout(OuterLayoutFields, FixedTag(TopMargin), FixedTag(BottomMargin), FixedTag(SectionGap),
		LayoutOwnedChild(toolbar), FixedTag(NaturalHeight),
		LayoutOwnedChild(ui->list.games), FixedTag(ListHeightWeight),
		LayoutOwnedChild(ui->lower), FixedTag(NoCache), ValueTag(CHILD_MaxHeight, ui->footerHeight));
	return root;
}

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
		disposeNativeObject(image);
	}
	FreeScreenDrawInfo(screen, drawInfo);
	return height;
}

/* Measure the chooser layout with the screen font before opening the window. */
static BOOL chooseOpeningLayout(struct NativeWindow *ui, struct Screen *screen, BOOL detailsShown,
	ULONG *innerWidth, ULONG *innerHeight)
{
	LONG fontHeight = screen->Font->ta_YSize;
	LONG availableWidth = screen->Width - screen->WBorLeft - screen->WBorRight;
	/* The title bar and a bottom border that holds the size gadget. */
	LONG availableHeight = screen->Height - screen->WBorTop - fontHeight - 1 - sizeGadgetHeight(screen);
	struct LayoutLimits limits;
	for (BOOL shortList = FALSE;; shortList = TRUE)
	{
		if (ui->detailsShown != detailsShown && !showDetails(ui, screen, detailsShown))
			return FALSE;
		LayoutLimits((struct Gadget *)ui->layout, &limits, screen->RastPort.Font, screen);
		if (limits.MinHeight <= availableHeight || (shortList && !detailsShown))
			break;
		/* On a short screen, first list fewer rows, then start with the details strip collapsed
		 * for this session. */
		if (shortList)
			detailsShown = FALSE;
		else
			setObjectAttribute(ui->list.games, LISTBROWSER_MinVisible, 1);
	}
	/* A remembered size is kept within the layout and the screen. */
	LONG width = *innerWidth ? (LONG)*innerWidth : 559, height = *innerHeight ? (LONG)*innerHeight : 337;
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

static UWORD joystickKey(struct NativeWindow *ui)
{
	ULONG state = ReadJoyPort(1);
	ULONG pressed = state & ~ui->joystick;
	ui->joystick = state;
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

/* Keyboard and joystick share these keys. Return FALSE only when the list could not be shown again. */
static BOOL handleListKey(struct NativeWindow *ui, struct NativeSession *session, UWORD key)
{
	if (key == KEY_RETURN || key == KEY_ENTER)
	{
		struct GameRecord *game = nativeListSelection(&ui->list);
		return !game || playGame(ui, game, session);
	}
	/* The four raw cursor keys are consecutive in list movement order. */
	_Static_assert(NATIVE_LIST_UP == 0 && NATIVE_LIST_DOWN == KEY_DOWN - KEY_UP &&
		NATIVE_LIST_NEXT_INITIAL == KEY_RIGHT - KEY_UP &&
		NATIVE_LIST_PREVIOUS_INITIAL == KEY_LEFT - KEY_UP && KEY_LEFT - KEY_UP == 3,
		"Cursor key order");
	if (key < KEY_UP || key > KEY_LEFT)
		return TRUE;
	enum NativeListMove move = key - KEY_UP;
	if (moveNativeList(&ui->list, ui->window, move))
		showGame(ui, nativeListSelection(&ui->list), TRUE);
	return TRUE;
}

/* A click or menu pick queued while a Search key changed the rows may have meant another game.
 * It is ignored rather than applied to whatever is selected now. */
static BOOL searchMovedSince(const struct NativeWindow *ui, UWORD clickedRow)
{
	return ui->searchMoved || clickedRow != (UWORD)nativeAttribute(ui->list.games, LISTBROWSER_Selected, ~0UL);
}

static BOOL selectionMenuItem(UWORD item)
{
	return MENUNUM(item) == GAME_MENU || item == REMOVE_STANDALONE_ITEM;
}

enum SearchCommandResult { SEARCH_COMMAND_FAILED, SEARCH_COMMAND_DONE, SEARCH_COMMAND_LAUNCHED };

/* Up and Down only move through the visible rows, and never submit the draft. Return plays only the row
 * they chose, with no edit or window event since, even when the draft is not applied. */
static enum SearchCommandResult runSearchCommand(struct NativeWindow *ui, const struct SearchCommand *command)
{
	struct NativeListView *list = &ui->list;
	if (command->key == SEARCH_KEY_SUBMIT)
	{
		const struct GameRecord *play = ui->searchPlay;
		/* Permission is spent before dispatch, whatever the launch does. */
		ui->searchPlay = NULL;
		struct GameRecord *game = nativeListSelection(list);
		if (play && play == game && command->edits == ui->searchChoiceEdits &&
		    !ui->searchInput.overflow)
		{
			ui->searchLaunch = game;
			return SEARCH_COMMAND_LAUNCHED;
		}
		return applyListSearch(ui, GAME_LIST_SEARCH, command->text, NULL) ? SEARCH_COMMAND_DONE :
			SEARCH_COMMAND_FAILED;
	}
	/* An edit or click typed after this arrow already replaced what it would show. */
	if (command->edits != ui->searchInput.edits)
	{
		cancelSearchPlay(ui);
		return SEARCH_COMMAND_DONE;
	}
	const struct GameRecord *shown = nativeListSelection(list);
	/* The first arrow after an edit starts at the first row, even if the text was restored. */
	if (!ui->searchHeld || command->edits != ui->searchChoiceEdits)
	{
		if (nativeListCount(list))
			selectNativeRow(list->games, ui->window, 0);
	}
	else
		moveNativeList(list, ui->window, command->key == SEARCH_KEY_UP ? NATIVE_LIST_UP : NATIVE_LIST_DOWN);
	const struct GameRecord *selected = nativeListSelection(list);
	if (selected != shown)
		showGame(ui, selected, TRUE);
	/* Preview work can take time. Read the actual selection again before arming Return. */
	ui->searchPlay = ui->searchHeld = nativeListSelection(list);
	ui->searchChoiceEdits = command->edits;
	return SEARCH_COMMAND_DONE;
}

/* Run the oldest Search key the hook published before the window drain that just ended.
 * The window's own events always run first: a key runs only once the port drained empty after it,
 * so a click, menu pick or window change queued before it sees the rows and selection it acted on. */
static BOOL runSearchCommands(struct NativeWindow *ui, UBYTE cutoff)
{
	struct SearchInput *input = &ui->searchInput;
	if (input->overflow)
	{
		/* Keys were lost. The hook adds nothing more until the whole batch is dropped. */
		flushSearchKeys(ui);
		__asm volatile("" ::: "memory");
		input->overflow = FALSE;
		return TRUE;
	}
	if (ui->searchFlushed)
		return TRUE;
	UBYTE tail = input->tail;
	if (tail == cutoff)
		return TRUE;
	/* Search lost the keyboard without a window event, such as by native Tab cycling. */
	if (!searchFieldActive(ui))
	{
		flushSearchKeys(ui);
		return TRUE;
	}
	__asm volatile("" ::: "memory");
	struct SearchCommand command;
	memcpy(&command, &input->commands[tail], sizeof(command));
	__asm volatile("" ::: "memory");
	input->tail = (tail + 1) % SEARCH_COMMAND_SLOTS;
	struct NativeListView *list = &ui->list;
	char query[sizeof(list->state.query)];
	strcpy(query, list->state.query);
	const struct GameRecord *selected = nativeListSelection(list);
	if (runSearchCommand(ui, &command) == SEARCH_COMMAND_FAILED)
		return FALSE;
	if (ui->searchPlay && ui->searchChoiceEdits != input->edits)
		ui->searchPlay = NULL;
	/* Clicks, picks and Return keys already queued while this key changed the list are ambiguous. */
	if (strcmp(query, list->state.query) || nativeListSelection(list) != selected)
		ui->searchMoved = TRUE;
	/* Drain the window again at once: before the next key, before a Return plays, and so that only
	 * input queued while this key ran counts as ambiguous. */
	SetSignal(input->signal, input->signal);
	return TRUE;
}

/* A Return accepted before the last drain plays only if that drain changed nothing it relies on.
 * Return FALSE only when the list could not be shown again. */
static BOOL runSearchLaunch(struct NativeWindow *ui, struct NativeSession *session)
{
	struct SearchInput *input = &ui->searchInput;
	const struct GameRecord *chosen = ui->searchLaunch;
	ui->searchLaunch = NULL;
	struct GameRecord *game = nativeListSelection(&ui->list);
	const struct Window *window = ui->window;
	if (game && game == chosen && input->edits == ui->searchChoiceEdits && !input->overflow &&
	    (window->Flags & WFLG_WINDOWACTIVE) && !window->ReqCount && searchFieldActive(ui))
		return playGame(ui, game, session);
	/* Keys typed after this Return still run, after another drain. */
	if (input->tail != input->head && input->signal)
		SetSignal(input->signal, input->signal);
	return TRUE;
}

/* Once the window port is empty: a Return Search accepted, else the joystick, else the next Search key.
 * Input already admitted acted on the selection it saw, so the joystick never retargets it. */
static BOOL finishDrain(struct NativeWindow *ui, struct NativeSession *session, BOOL joystickDue, UBYTE searchCutoff)
{
	/* The window events queued with a launch have been drained, and none came after a Search key. */
	BOOL fenced = ui->searchMoved;
	ui->staleInput = 0;
	ui->searchMoved = FALSE;
	if (ui->searchLaunch)
		return runSearchLaunch(ui, session);
	UWORD key = joystickDue && LowLevelBase ? joystickKey(ui) : 0;
	/* Fire is refused like a queued Return after the rows or selection changed, and its press is used up.
	 * It takes nothing from Search. Press it again to play. */
	if (!key || (key == KEY_RETURN && fenced))
		return runSearchCommands(ui, searchCutoff);
	/* The joystick takes the list over from Search. */
	flushSearchKeys(ui);
	struct NativeListView *list = &ui->list;
	const struct GameRecord *selected = nativeListSelection(list);
	if (!handleListKey(ui, session, key))
		return FALSE;
	/* A move makes input queued meanwhile ambiguous, like a Search key. */
	if (nativeListSelection(list) != selected)
		fenceQueuedInput(ui);
	return TRUE;
}

/* After the quiet ticks and the window drain, load only for the current row. A Search key or window
 * input queued during the drain gets admitted before synchronous artwork I/O. */
static __attribute__((noinline)) void settlePreview(struct NativeWindow *ui)
{
	const struct GameRecord *game = ui->pendingPreview;
	if (!game || ui->previewWait || ui->searchLaunch || ui->searchInput.tail != ui->searchInput.head ||
	    queuedInput(ui))
		return;
	ui->pendingPreview = NULL;
	if (ui->detailsShown && game == nativeListSelection(&ui->list))
		updateNativePreview(&ui->preview, ui->window, game);
}

static BOOL runWindow(struct NativeWindow *ui, struct NativeSession *session)
{
	/* Search's edit hook wakes the loop along with the window. */
	ULONG windowSignal = nativeAttribute(ui->object, WINDOW_SigMask, 0) | ui->searchInput.signal;
	struct Window *window = ui->window;
	struct NativeListView *list = &ui->list;

	while (TRUE)
	{
		if (Wait(windowSignal | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
			break;
		/* Search keys published before these window events run after them. */
		UBYTE searchCutoff = ui->searchInput.head;
		ui->searchFlushed = FALSE;
		/* A tick in this drain: the joystick is due, and artwork a move deferred may load. */
		BOOL ticked = FALSE;

		ULONG event;
		UWORD code;
		while ((ui->staleEvent = FALSE, code = 0, event = nextWindowEvent(ui->object, &code)) != WMHI_LASTMSG)
		{
			ULONG eventClass = event & WMHI_CLASSMASK;
			if (eventClass == WMHI_CLOSEWINDOW)
				goto done;
			ULONG action = event & WMHI_GADGETMASK;
			BOOL released = eventClass == WMHI_RAWKEY && (action & IECODE_UP_PREFIX);
			/* The raw message behind this event was queued before a launch returned. */
			BOOL stale = ui->staleEvent;
			BOOL repeated = (ui->eventQualifier & IEQUALIFIER_REPEAT) != 0;
			struct MenuItem *item = eventClass == WMHI_MENUPICK ? ItemAddress(window->MenuStrip, action) : NULL;
			/* Refused input changes nothing, so Search keeps its hold and queued keys: a raw key queued before
			 * a launch or quick edit settled; a held Return or Enter, one queued while the list changed or one
			 * Clear All passed on after Tab gave it the keyboard; a held shortcut, no item, or a game
			 * command queued while the list changed. An unspent Return play is not kept. */
			if ((eventClass == WMHI_RAWKEY && !released && (stale || ((action == KEY_RETURN ||
			     action == KEY_ENTER) && (repeated || ui->searchMoved || ui->clearFocused)))) ||
			    (eventClass == WMHI_MENUPICK && (!item || repeated ||
			     ((ui->searchMoved || stale) && selectionMenuItem(action)))))
			{
				ui->searchPlay = NULL;
				ui->clearFocused = FALSE;
				/* Intuition toggles a View item before delivering the rejected pick. */
				if (item && (item->Flags & MENUTOGGLE))
				{
				resyncMenus:
					ui->menuState = MENUS_UNSET;
					syncMenus(ui, nativeListSelection(list));
				}
				if (eventClass == WMHI_RAWKEY && !stale)
					ui->searchFocused = FALSE;
				continue;
			}
			/* Ticks, key releases and messages the window handled itself keep Play. Any other window
			 * event changes what Return would mean, and Search keys queued behind it lose their context.
			 * It also takes the keyboard from Clear All. */
			const struct GameRecord *held = ui->searchHeld;
			if (event != WMHI_IGNORE && eventClass != WMHI_INTUITICK && !released)
			{
				flushSearchKeys(ui);
				ui->clearFocused = FALSE;
				/* Window activation changes, such as around a launch or requester, and the right button
				 * opening the menus are not choices. Search keeps holding the row it chose. */
				UWORD button = event & WMHI_KEYMASK;
				if ((eventClass == WMHI_ACTIVE || eventClass == WMHI_INACTIVE ||
				     (eventClass == WMHI_MOUSEBUTTONS && (code == MENUDOWN || code == MENUUP ||
				      button == MENUDOWN || button == MENUUP))) && searchHoldStands(ui, held))
					ui->searchHeld = held;
			}
			if (eventClass == WMHI_INTUITICK)
			{
				ticked = TRUE;
				if (ui->previewWait)
					ui->previewWait--;
				if (searchFieldActive(ui))
					ui->searchFocused = TRUE;
				/* Search lost the keyboard with no window event, so Return there needs a new arrow. */
				else if (ui->searchPlay || ui->searchLaunch)
					flushSearchKeys(ui);
				if (!searchTick(ui))
					return FALSE;
				showStatus(ui, FALSE);
				/* The joystick is read once the port is empty, after the input already admitted. */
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
				if (ui->detailsShown && ui->detailsPageShown == DETAILS_GAME)
				{
					UWORD width = ui->preview.width, slotHeight = ui->preview.slotHeight;
					if (fitNativePreview(&ui->preview, window, ui->layout, list->games))
						updateNativePreview(&ui->preview, window, nativeListSelection(list));
					/* Before this refit, the window laid out the larger slot in the smaller window, and
					 * whatever no longer fitted was drawn over the border Intuition had just refreshed. */
					if (ui->preview.width < width || ui->preview.slotHeight < slotHeight)
						RefreshWindowFrame(window);
				}
				/* The size gadget deactivates the string gadget during the drag. */
				if (ui->searchFocused)
					focusControl(ui, list->search);
				continue;
			}
			if (eventClass == WMHI_RAWKEY)
			{
				/* A release, such as Tab's after it activated Search, leaves focus as it is. */
				if (released)
					continue;
				ui->searchFocused = FALSE;
				if (action == GL_KEY_HELP)
					showGuide(ui);
				/* Plain Tab moves from browsing into Search. The active field handles its own Tab. */
				else if (action == KEY_TAB && !(ui->eventQualifier & KEY_MODIFIERS))
					ui->searchFocused = focusControl(ui, list->search);
				else if (!handleListKey(ui, session, action))
					return FALSE;
				continue;
			}
			struct GameRecord *game = nativeListSelection(list);
			if (eventClass == WMHI_MENUPICK)
			{
				/* The Game menu is disabled without a game, but a pick can predate that. */
				if (!game && MENUNUM(action) == GAME_MENU)
				{
					showError(window, GLMSG_ALERT_SELECTION_REQUIRED);
					continue;
				}
				action = (ULONG)GTMENUITEM_USERDATA(item);
				/* Playing or changing the row Search chose keeps its hold on the rows. */
				if ((action == CMD_PLAY_SELECTED || action == CMD_TOGGLE_FAVOURITE ||
				     action == CMD_TOGGLE_HIDDEN_GAME) && searchHoldStands(ui, held))
					ui->searchHeld = held;
			}
			else if (eventClass != WMHI_GADGETUP)
				continue;
			else
				ui->searchFocused = action == GID_SEARCH && code == 0;

			/* FALSE only when the list could not be shown again. */
			BOOL listed = TRUE;
			switch (action)
			{
				case CMD_QUIT:
					goto done;

				case CMD_SHOW_ABOUT:
					showAbout(window);
					break;

				case CMD_OPEN_GUIDE:
					showGuide(ui);
					break;

				case CMD_OPEN_GAME_DRAWER:
					openGameFolder(window, game);
					break;

				case CMD_LIVE_SEARCH:
				case CMD_REMEMBER_VIEW:
				case CMD_SAVE_BEFORE_LAUNCH:
				{
					/* Each choice is saved at once. A failed save keeps the old choice and its checkmark. */
					_Static_assert(offsetof(struct NativeSettings, saveStatsOnExit) == sizeof(int) &&
						offsetof(struct NativeSettings, rememberView) == 2 * sizeof(int), "Settings menu order");
					size_t offset = (action - CMD_LIVE_SEARCH) * sizeof(int);
					int *choice = (int *)((char *)&session->settings + offset);
					int value = !*choice;
					if (saveSetting(window, &value, offset, sizeof(value)))
					{
						*choice = value;
						list->state.searchOnEnter = session->settings.searchOnEnter != 0;
						showStatus(ui, FALSE);
					}
					/* As for a refused pick, the checkmarks follow the settings again. */
					goto resyncMenus;
				}

				case CMD_ADD_STANDALONE_GAME:
				case CMD_EDIT_GAME_INFO:
				case CMD_EDIT_LAUNCH_OPTIONS:
				{
					BOOL changed, tooltypesOnly = FALSE;
					if (action == CMD_ADD_STANDALONE_GAME)
					{
						game = addNativeGame(window, &list->choices);
						changed = game != NULL;
					}
					else if (action == CMD_EDIT_GAME_INFO)
						changed = editNativeGameInfo(window, game, &list->choices, &session->savedList);
					else
						changed = editNativeGameProperties(window, game, &tooltypesOnly);
					if (changed)
					{
						if (action != CMD_EDIT_GAME_INFO)
							saveGameList(window, &session->savedList);
						listed = refreshList(ui, tooltypesOnly ? GAME_LIST_TOOLTYPES : GAME_LIST_EDIT, game);
					}
					break;
				}

				case CMD_REMOVE_STANDALONE_GAME:
					listed = removeSelectedStandalone(ui, session);
					break;

				case CMD_TOGGLE_HIDDEN_VIEW:
					/* Search, Genre and Chipset stay. A second press returns to All Games. */
					setNativeListGroup(list, list->groupIndex == LIBRARY_VIEW_HIDDEN ?
						LIBRARY_VIEW_ALL : LIBRARY_VIEW_HIDDEN);
					setNativeAttribute(list->group, window, CHOOSER_Selected, list->groupIndex);
					/* The applied query stays applied and a pending draft stays pending. */
					listed = refreshList(ui, GAME_LIST_KEEP_QUERY, NULL);
					syncChoiceWidths(ui);
					break;

				case CMD_TOGGLE_FAVOURITE:
				case CMD_TOGGLE_HIDDEN_GAME:
					listed = toggleGameFlag(ui, session, game, action == CMD_TOGGLE_HIDDEN_GAME);
					break;

				case CMD_CLEAR_FILTERS:
					listed = clearFilters(ui);
					break;

				case GID_SEARCH:
					listed = refreshList(ui, code == '\t' ? GAME_LIST_SEARCH_TAB : GAME_LIST_SEARCH, NULL);
					/* string.gadget reports code zero when Return submits the search. */
					if (code == 0)
						focusControl(ui, list->search);
					/* Tab moves on to Clear All while it has something to reset. */
					else if (code == '\t' && ui->clearEnabled)
						ui->clearFocused = focusControl(ui, ui->clear);
					break;
				case GID_LIBRARY:
				case GID_GENRE:
				case GID_CHIPSET:
					if (chooseNativeListFilter(list, action == GID_LIBRARY ? NATIVE_CHOICE_GROUP :
					    action == GID_GENRE ? NATIVE_CHOICE_GENRE : NATIVE_CHOICE_CHIPSET))
						listed = refreshList(ui, GAME_LIST_FILTER, NULL);
					break;

				case CMD_TOGGLE_DETAILS:
					listed = setDetailsVisible(ui, !ui->detailsShown);
					break;

				case CMD_PLAY_SELECTED:
					listed = playGame(ui, game, session);
					break;

				case CMD_IMPORT_METADATA:
				case CMD_RESTORE_GAME_DATA:
					listed = importSelectedMetadata(ui, &session->savedList, action == CMD_RESTORE_GAME_DATA);
					break;

				case CMD_BACK_UP_GAME_DATA:
					backUpGameData(window);
					break;

				case CMD_SCAN_LIBRARY:
					listed = scanSelectedRepository(ui, session);
					break;

				case GID_GAMES:
				{
					enum NativeListClick click = clickNativeList(list, window);
					if (click == NATIVE_LIST_SORTED)
						break;
					game = nativeListSelection(list);
					/* A single click shows its artwork at once. A double click launches first. */
					showGame(ui, game, click == NATIVE_LIST_DOUBLE_CLICKED);
					if (game && click == NATIVE_LIST_DOUBLE_CLICKED && !stale && !searchMovedSince(ui, code))
						listed = playGame(ui, game, session);
					break;
				}
			}
			if (!listed)
				return FALSE;
		}
		if (!finishDrain(ui, session, ticked, searchCutoff))
			return FALSE;
		/* Queued Search keys, a Return launch and the joystick go before any artwork read. */
		if (ticked)
			settlePreview(ui);
	}

done:
	return TRUE;
}

/* A zero action starts a menu. The first menu uses the application title. */
static const struct MenuEntry
{
	CatalogSlot message;
	UBYTE action;
	char key[2];
	UBYTE flags;
} menuEntries[] = {
	{ 0, 0, "" },
	{ GLMSG_MENU_WORKBENCH_ABOUT, CMD_SHOW_ABOUT, GL_SHORTCUT_ABOUT },
	{ GLMSG_MENU_WORKBENCH_GUIDE, CMD_OPEN_GUIDE, "" },
	{ GLMSG_MENU_WORKBENCH_QUIT, CMD_QUIT, GL_SHORTCUT_QUIT },
	{ GLMSG_MENU_PLAY_TITLE, 0, "" },
	{ GLMSG_MENU_PLAY_START, CMD_PLAY_SELECTED, "", NM_ITEMDISABLED },
	{ 0, MENU_SEPARATOR, "" },
	{ GLMSG_MENU_PLAY_ADD_FAVOURITE, CMD_TOGGLE_FAVOURITE, GL_SHORTCUT_FAVOURITE, NM_ITEMDISABLED },
	{ GLMSG_MENU_PLAY_HIDE, CMD_TOGGLE_HIDDEN_GAME, GL_SHORTCUT_HIDE_GAME, NM_ITEMDISABLED },
	{ 0, MENU_SEPARATOR, "" },
	{ GLMSG_MENU_MANAGE_LIBRARY_EDIT_INFO, CMD_EDIT_GAME_INFO, GL_SHORTCUT_EDIT_INFO, NM_ITEMDISABLED },
	{ GLMSG_MENU_PLAY_LAUNCH_OPTIONS, CMD_EDIT_LAUNCH_OPTIONS, GL_SHORTCUT_LAUNCH_OPTIONS, NM_ITEMDISABLED },
	{ GLMSG_MENU_PLAY_OPEN_DRAWER, CMD_OPEN_GAME_DRAWER, GL_SHORTCUT_OPEN_DRAWER, NM_ITEMDISABLED },
	{ GLMSG_MENU_MANAGE_LIBRARY_TITLE, 0, "" },
	{ GLMSG_MENU_MANAGE_LIBRARY_SCAN, CMD_SCAN_LIBRARY, GL_SHORTCUT_SCAN },
	{ GLMSG_MENU_MANAGE_LIBRARY_ADD_GAME, CMD_ADD_STANDALONE_GAME, GL_SHORTCUT_ADD_GAME },
	{ GLMSG_MENU_MANAGE_LIBRARY_REMOVE_GAME, CMD_REMOVE_STANDALONE_GAME, "", NM_ITEMDISABLED },
	{ 0, MENU_SEPARATOR, "" },
	{ GLMSG_MENU_MANAGE_LIBRARY_IMPORT_METADATA, CMD_IMPORT_METADATA, "" },
	{ 0, MENU_SEPARATOR, "" },
	{ GLMSG_MENU_MANAGE_LIBRARY_BACK_UP, CMD_BACK_UP_GAME_DATA, "" },
	{ GLMSG_MENU_MANAGE_LIBRARY_RESTORE, CMD_RESTORE_GAME_DATA, "" },
	{ GLMSG_MENU_VIEW_TITLE, 0, "" },
	{ GLMSG_DETAILS_SHOW, CMD_TOGGLE_DETAILS, "", CHECKIT | MENUTOGGLE },
	{ GLMSG_LIBRARY_VIEW_HIDDEN, CMD_TOGGLE_HIDDEN_VIEW, GL_SHORTCUT_HIDDEN_VIEW, CHECKIT | MENUTOGGLE },
	{ GLMSG_MENU_SETTINGS_TITLE, 0, "" },
	{ GLMSG_SETTINGS_SEARCH_PRESS_RETURN, CMD_LIVE_SEARCH, "", CHECKIT | MENUTOGGLE },
	{ GLMSG_SETTINGS_VIEW_REMEMBER, CMD_REMEMBER_VIEW, "", CHECKIT | MENUTOGGLE },
	{ GLMSG_SETTINGS_HISTORY_SAVE_ON_LAUNCH, CMD_SAVE_BEFORE_LAUNCH, "", CHECKIT | MENUTOGGLE },
};

/* Lay out each quick edit with the wider of its two labels. syncMenus sets the actual one. */
static void buildMenus(struct NewMenu *menus, struct Screen *screen)
{
	for (size_t i = 0; i < sizeof(menuEntries) / sizeof(menuEntries[0]); i++)
	{
		const struct MenuEntry *entry = &menuEntries[i];
		struct NewMenu *menu = &menus[i];
		menu->nm_Type = entry->action ? NM_ITEM : NM_TITLE;
		const char *label = entry->message ? catalogMessage(entry->message) : APP_DISPLAY_NAME;
		enum CatalogMessageId reverse = entry->action == CMD_TOGGLE_FAVOURITE ? GLMSG_MENU_PLAY_REMOVE_FAVOURITE :
			entry->action == CMD_TOGGLE_HIDDEN_GAME ? GLMSG_MENU_PLAY_UNHIDE : 0;
		if (reverse && textWidth(screen, catalogMessage(reverse)) > textWidth(screen, label))
			label = catalogMessage(reverse);
		menu->nm_Label = entry->action == MENU_SEPARATOR ? NM_BARLABEL : (STRPTR)label;
		menu->nm_CommKey = entry->key[0] ? (STRPTR)entry->key : NULL;
		menu->nm_UserData = (APTR)(ULONG)entry->action;
		menu->nm_Flags = entry->flags;
	}
}

/* Remember my view keeps the window as it was left. The file is written only when that changed. */
static void saveView(const struct NativeWindow *ui, const struct NativeSettings *saved)
{
	const struct Window *window = ui->window;
	const struct NativeView view = { !ui->detailsShown, ui->list.groupIndex == LIBRARY_VIEW_FAVOURITES,
		window->LeftEdge, window->TopEdge, window->Width - window->BorderLeft - window->BorderRight,
		window->Height - window->BorderTop - window->BorderBottom };
	if (memcmp(&view, &saved->view, sizeof(view)))
		saveSetting(ui->window, &view, offsetof(struct NativeSettings, view), sizeof(view));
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

static void reportStartupFailure(enum CatalogMessageId message)
{
	reportStartupError(APP_DISPLAY_NAME ": %s", catalogMessage(message));
}

static int runLauncher(void)
{
	/* The globals have their own library types. */
	typedef struct Library *__attribute__((may_alias)) LibraryPointer;
	/* Keep startup names together, with one relocation per library. */
#define REQUIRED_LIBRARIES(X) \
	X("graphics.library", GfxBase) \
	X("intuition.library", IntuitionBase) \
	X("window.class", WindowBase) \
	X("gadgets/layout.gadget", LayoutBase) \
	X("gadgets/listbrowser.gadget", ListBrowserBase) \
	X("gadgets/string.gadget", StringBase) \
	X("gadgets/button.gadget", ButtonBase) \
	X("gadgets/chooser.gadget", ChooserBase) \
	X("images/label.image", LabelBase) \
	X("asl.library", AslBase) \
	X("icon.library", IconBase)
#define LIBRARY_NAME(name, base) name "\0"
#define LIBRARY_BASE(name, base) (LibraryPointer *)&base,
	static const char names[] = REQUIRED_LIBRARIES(LIBRARY_NAME);
	static LibraryPointer *const libraries[] = { REQUIRED_LIBRARIES(LIBRARY_BASE) };
#undef LIBRARY_NAME
#undef LIBRARY_BASE
#undef REQUIRED_LIBRARIES
	const char *name = names;
	struct NativeWindow ui = { 0 };
	struct NativeSession session;
	/* Cleanup can run before loadNativeSettings and loadSavedList. */
	session.savedList = (struct SavedListSession){0};
	initNativeList(&ui.list);
	/* Without a signal of its own, Search keys wait for the next window event. */
	BYTE searchSignal = AllocSignal(-1);
	ui.searchInput.owner = FindTask(NULL);
	if (searchSignal >= 0)
		ui.searchInput.signal = 1UL << searchSignal;

	int result = 10;
	int opened = 0;
	struct Screen *screen = NULL;
	for (; opened < sizeof(libraries) / sizeof(libraries[0]); opened++)
	{
		/* All but graphics.library, the first, need their AmigaOS 3.2 version. */
		struct Library *base = OpenLibrary(name, opened ? 47 : 39);
		if (!base)
		{
			prepareNativeMessages();
			reportStartupError(catalogMessage(GLMSG_STARTUP_ERROR_LIBRARY_REQUIRED), name);
			goto cleanup;
		}
		*libraries[opened] = base;
		name += strlen(name) + 1;
	}
	LowLevelBase = OpenLibrary("lowlevel.library", 40);

	openNativeLocale();
	loadNativeSettings(&session.settings);
	ui.list.state.searchOnEnter = session.settings.searchOnEnter != 0;
	ui.list.groupIndex = session.settings.view.favourites ? LIBRARY_VIEW_FAVOURITES : LIBRARY_VIEW_ALL;
	ui.settings = &session.settings;

	/* The layout is measured with the font of the screen the window opens on. */
	screen = LockPubScreen(NULL);
	ULONG innerWidth = session.settings.view.width, innerHeight = session.settings.view.height;
	if (screen)
	{
		if (!allocateNativeListColumns(&ui.list, numericColumnWidth(screen, GLMSG_LIBRARY_COLUMN_YEAR),
		    numericColumnWidth(screen, GLMSG_LIBRARY_COLUMN_PLAYERS)))
		{
			reportStartupFailure(GLMSG_ALERT_RESOURCE_UNAVAILABLE);
			goto cleanup;
		}
		measureControls(&ui, screen);
		ui.layout = newRootLayout(&ui, screen);
		/* The choosers open at the width of their starting captions, such as Favourites. */
		if (ui.layout)
			measureChoiceCaptions(&ui, screen);
	}
	BOOL sized = ui.layout && chooseOpeningLayout(&ui, screen, !session.settings.view.hideDetails,
		&innerWidth, &innerHeight);
	struct NewMenu menus[sizeof(menuEntries) / sizeof(menuEntries[0]) + 1] = {0};
	if (sized)
		buildMenus(menus, screen);
	/* No state matches, so the first selection sets the menus up. */
	ui.menuState = MENUS_UNSET;
	ui.inputHook.h_Entry = (HOOKFUNC)staleInputHook;
	ui.inputHook.h_Data = &ui;

	if (sized)
		ui.object = NativeWidget(WindowBase, ValueTag(WA_Title, APP_DISPLAY_NAME), ValueTag(WA_PubScreen, screen),
			ValueTag(WA_InnerWidth, innerWidth), ValueTag(WA_InnerHeight, innerHeight),
			ValueTag(WA_Left, session.settings.view.left), ValueTag(WA_Top, session.settings.view.top), FixedTag(WA_Activate),
			FixedTag(WA_AutoAdjust), FixedTag(WA_DragBar), ValueTag(WA_DepthGadget, TRUE),
			FixedTag(WA_CloseGadget), FixedTag(WA_SizeGadget), FixedTag(WA_SizeBBottom),
			ValueTag(WA_IDCMP, IDCMP_GADGETUP | IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_MENUPICK |
				IDCMP_RAWKEY | IDCMP_INTUITICKS | IDCMP_MOUSEBUTTONS | IDCMP_ACTIVEWINDOW | IDCMP_INACTIVEWINDOW |
				IDCMP_IDCMPUPDATE),
			ValueTag(WINDOW_NewMenu, menus), RuntimeTag(WINDOW_IDCMPHook, &ui.inputHook),
			RuntimeTag(WINDOW_IDCMPHookBits, IDCMP_GADGETUP | IDCMP_MENUPICK | IDCMP_RAWKEY | IDCMP_IDCMPUPDATE));
	if (ui.object)
	{
		setObjectAttribute(ui.object, WINDOW_Layout, ui.layout);
		ui.window = openNativeWindow(ui.object);
	}
	if (!ui.window)
	{
		reportStartupFailure(GLMSG_STARTUP_ERROR_WINDOW);
		goto cleanup;
	}
	UnlockPubScreen(NULL, screen);
	screen = NULL;

	if (!beginWindowBusy(&ui))
	{
		showError(ui.window, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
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
	endWindowBusy(&ui);
	if (loadMessage)
	{
		showError(ui.window, loadMessage);
		goto cleanup;
	}
	if (runWindow(&ui, &session))
		result = 0;
	else
		reportStartupFailure(GLMSG_ALERT_RESOURCE_UNAVAILABLE);
	if (session.settings.rememberView)
		saveView(&ui, &session.settings);
	/* Counted launches waiting for the exit save are saved even when the window failed. */
	if (ui.statsChanged)
	{
		drawStatus(&ui, catalogMessage(GLMSG_LIBRARY_STATUS_SAVING_HISTORY));
		saveGameList(ui.window, &session.savedList);
	}

cleanup:
	ui.searchInput.signal = 0;
	disposeNativeObject(ui.object ? ui.object : ui.layout);
	if (ui.choiceRowClass)
		FreeClass(ui.choiceRowClass);
	if (searchSignal >= 0)
		FreeSignal(searchSignal);
	if (screen)
		UnlockPubScreen(NULL, screen);
	closeNativePreview(&ui.preview);
	freeNativeList(&ui.list);
	/* The game records go with the memory pool. */
	freeNativeRepositories(session.savedList.repositories);
	closeNativeLocale();
	closeNativeLibrary(LowLevelBase);
	while (opened > 0)
	{
		opened--;
		CloseLibrary(*libraries[opened]);
	}
	return result;
}

int main(void)
{
	int result = runWithStack(LAUNCHER_STACK_SIZE, runLauncher);
	if (result >= 0)
		return result;
	prepareNativeMessages();
	reportStartupFailure(GLMSG_ALERT_RESOURCE_UNAVAILABLE);
	return 20;
}
