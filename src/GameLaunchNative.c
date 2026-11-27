/* GameLaunch ReAction frontend for AmigaOS 3.2. */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <clib/alib_protos.h>
#include <devices/inputevent.h>
#include <images/bevel.h>
#include <images/label.h>
#include <intuition/intuitionbase.h>
#include <libraries/asl.h>
#include <libraries/gadtools.h>
#include <libraries/lowlevel.h>
#include <proto/amigaguide.h>
#include <proto/asl.h>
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

#include "nativeLocale.h"

#include "gameLaunch.h"
#include "gameLaunchShortcuts.h"
#include "nativeGameEdit.h"
#include "nativeListView.h"
#include "nativePreview.h"
#include "nativeRepositories.h"
#include "nativeSettings.h"
#include "repository.h"
#include "savedListFile.h"
#include "libraryGames.h"
#include "strfuncs.h"
#include "version.h"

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

LONG __stack = 32768;

/* Gadget IDs and menu user data share the window's action switch. */
enum WindowAction {
	/* Test drivers rely on the first five gadget IDs. */
	GID_SEARCH = 1, GID_GAMES, GID_LIBRARY, GID_GENRE, GID_CHIPSET, GID_DETAILS, GID_LAUNCH,
	CMD_SHOW_ABOUT,
	CMD_OPEN_GUIDE,
	CMD_QUIT,
	CMD_PLAY_SELECTED,
	CMD_EDIT_LAUNCH_OPTIONS,
	CMD_OPEN_GAME_DRAWER,
	CMD_SCAN_LIBRARY,
	CMD_EDIT_SCAN_DRAWERS,
	CMD_ADD_STANDALONE_GAME,
	CMD_EDIT_GAME_INFO,
	CMD_TOGGLE_HIDDEN_ONLY,
	CMD_OPEN_SETTINGS
};
enum { KEY_UP = 0x4c, KEY_DOWN = 0x4d, KEY_RIGHT = 0x4e, KEY_LEFT = 0x4f,
	KEY_RETURN = 0x44, KEY_ENTER = 0x43 };
/* Matches MIN_TITLE_FILTER_CHARS in gameList.c. */
enum { SEARCH_MIN_CHARS = 3 };
enum { LAYOUT_WIDE, LAYOUT_COMPACT, LAYOUT_MODES };
enum { DETAIL_LINES = 4, DETAIL_LINE_SIZE = GAME_GENRE_CAPACITY + 48 };

static const char appTitle[] = "GameLaunch";

enum { WINDOW_TITLE_SIZE = sizeof(appTitle) + 3 + GAME_TITLE_CAPACITY };

/*
 * The window keeps the games ListBrowser, the search field and the chipset chooser for its
 * lifetime. The header and body groups receive the controls of the wide or compact layout.
 * Search and chipset move between them and carry CHILD_NoDispose, so they are disposed here.
 */
struct NativeWindow
{
	Object *object, *layout;
	struct Window *window;
	struct NativeListView list;
	struct NativePreview preview;
	Object *previewPlacement, *status, *launch;
	Object *header, *headerRows[2], *body, *sidebar;
	Object *details, *detailsToggle, *detailsStrip, *detailsPage;
	Object *detailTitle, *detailLines[DETAIL_LINES];
	/* The details page shows the prompt for an empty selection and the game otherwise. */
	ULONG detailsPageShown;
	BOOL compact, detailsShown, searchFocused, hintShown;
	/* Minimum inner sizes of each layout, combined from the parts measured below. */
	struct LayoutLimits limits[LAYOUT_MODES];
	struct LayoutLimits headerLimits[LAYOUT_MODES], bodyLimits[LAYOUT_MODES];
	LONG sharedWidth, sharedHeight, spareWidth, spareHeight;
	Object *footer;
	ULONG sidebarWidth, libraryHeight, chipsetWidth, toggleWidth, usefulWidth, switchGap;
	ULONG groupChoiceWidth, genreChoiceWidth, searchWidth, textWidthMin;
	const struct NativeScreenshotPreferences *screenshotPreferences;
	struct ColumnInfo libraryColumns[2], genreColumns[2];
	char title[WINDOW_TITLE_SIZE];
	char statusText[GAME_TITLE_CAPACITY];
	char detailTitleText[GAME_TITLE_CAPACITY];
	char detailText[DETAIL_LINES][DETAIL_LINE_SIZE];
};

struct NativeSession
{
	struct NativeSettings settings;
	struct RepositoryDirectory *repositories;
	struct SavedListSession savedList;
};

static void showError(struct Window *window, const char *message)
{
	struct EasyStruct requester = {
		sizeof(requester), 0, (STRPTR)gameLaunchMessage(GLMSG_ALERT_TITLE), "%s", (STRPTR)gameLaunchMessage(GLMSG_ACKNOWLEDGE_OK)
	};
	ULONG args[] = { (ULONG)message };
	EasyRequestArgs(window, &requester, NULL, args);
}

static void showAbout(struct Window *window)
{
	char text[640];
	snprintf(text, sizeof(text), "%s " GAMELAUNCH_VERSION " (" GAMELAUNCH_STRINGIFY(RELEASE_DATE) ")\n%s "
		GAMELAUNCH_STRINGIFY(GAMELAUNCH_TARGET_CPU) "\n%s: " GAMELAUNCH_STRINGIFY(SOURCE_REVISION)
		"\n\nGiannis Koutsaftakis\n\n%s", appTitle,
		gameLaunchMessage(GLMSG_ABOUT_CPU_LABEL), gameLaunchMessage(GLMSG_ABOUT_SOURCE_REVISION_LABEL),
		gameLaunchMessage(GLMSG_ABOUT_LICENSE_NOTICE));
	struct EasyStruct requester = {
		sizeof(requester), 0, (STRPTR)gameLaunchMessage(GLMSG_ABOUT_TITLE), "%s", (STRPTR)gameLaunchMessage(GLMSG_ACKNOWLEDGE_OK)
	};
	ULONG args[] = { (ULONG)text };
	EasyRequestArgs(window, &requester, NULL, args);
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
		showError(window, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		return;
	}
	AmigaGuideBase = OpenLibrary("amigaguide.library", 39);
	BOOL shown = FALSE;
	if (AmigaGuideBase)
	{
		struct NewAmigaGuide request = { 0 };
		request.nag_Name = "PROGDIR:GameLaunch.guide";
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
		showError(window, gameLaunchMessage(GLMSG_GUIDE_ERROR_OPEN));
}

static void openGameFolder(struct Window *window, const struct GameRecord *game)
{
	if (!game)
	{
		showError(window, gameLaunchMessage(GLMSG_ALERT_SELECTION_REQUIRED));
		return;
	}
	char drawer[GAME_PATH_CAPACITY];
	const char *file = FilePart(game->path);
	size_t length = file - game->path;
	if (length == 0)
		strcpy(drawer, "PROGDIR:");
	else
	{
		memcpy(drawer, game->path, length);
		drawer[length] = '\0';
	}
	if (!openWorkbenchPath(drawer))
		showError(window, gameLaunchMessage(GLMSG_GAME_DRAWER_ERROR_OPEN));
}

static void showScanError(struct Window *window, LONG error)
{
	char message[128];
	if (!Fault(error, gameLaunchMessage(GLMSG_SCAN_ERROR_PREFIX), message, sizeof(message)))
		snprintf(message, sizeof(message), gameLaunchMessage(GLMSG_SCAN_ERROR_CODE), (long)error);
	showError(window, message);
}

static void saveGameList(struct Window *window, struct SavedListSession *savedList)
{
	enum SavedListSaveResult saveResult = saveSavedList(savedList);
	if (saveResult == SAVED_LIST_WARN_PROTECTED)
		showError(window, gameLaunchMessage(GLMSG_LIBRARY_ERROR_PROTECTED));
	else if (saveResult == SAVED_LIST_SAVE_FAILED)
		showError(window, gameLaunchMessage(GLMSG_LIBRARY_ERROR_SAVE));
}

static void drawStatus(struct NativeWindow *ui, const char *text)
{
	SetGadgetAttrs((struct Gadget *)ui->status, ui->window, NULL, GA_Text, text, TAG_DONE);
}

static void showScanDrawer(struct NativeWindow *ui, const char *name)
{
	/* button.gadget clips GA_Text to the current gadget width. */
	snprintf(ui->statusText, sizeof(ui->statusText), gameLaunchMessage(GLMSG_SCAN_STATUS_DRAWER), name);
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

static BOOL scanSelectedRepository(struct NativeWindow *ui, struct NativeSession *session)
{
	struct Window *window = ui->window;
	struct FileRequester *requester = NULL;
	const char *drawer = NULL;
	if (!session->repositories)
	{
		requester = AllocAslRequest(ASL_FileRequest, NULL);
		if (!requester)
		{
			showScanError(window, ERROR_NO_FREE_STORE);
			return FALSE;
		}
		if (!AslRequestTags(requester,
			ASLFR_Window, window,
			ASLFR_TitleText, gameLaunchMessage(GLMSG_SCAN_PICKER_TITLE),
			ASLFR_InitialDrawer, "PROGDIR:",
			ASLFR_DrawersOnly, TRUE,
			ASLFR_SleepWindow, TRUE,
			TAG_DONE))
		{
			LONG error = IoErr();
			FreeAslRequest(requester);
			if (error)
				showScanError(window, error);
			return FALSE;
		}
		drawer = requester->fr_Drawer;
	}

	struct WindowBusy busy;
	if (!beginWindowBusy(window, &busy))
	{
		if (requester)
			FreeAslRequest(requester);
		showScanError(window, ERROR_NO_FREE_STORE);
		return FALSE;
	}
	const char *path = session->repositories ? session->repositories->path : drawer;
	const char *name = FilePart(path);
	showScanDrawer(ui, *name ? name : path);
	struct ScanFeedback feedback = { ui, scanStatusTime() };
	const struct RepositoryScanProgress progress = { scanDrawerProgress, &feedback };
	struct RepositoryScanResult result = scanRepositories(session->repositories, drawer,
		&session->settings, &progress);
	endWindowBusy(window, &busy);
	if (requester)
		FreeAslRequest(requester);
	if (result.error)
		showScanError(window, result.error);
	if (result.save == REPOSITORY_SAVE_REQUEST)
	{
		drawStatus(ui, gameLaunchMessage(GLMSG_LIBRARY_STATUS_SAVING));
		saveGameList(window, &session->savedList);
	}
	drawStatus(ui, gameLaunchMessage(result.error ? GLMSG_SCAN_STATUS_INCOMPLETE : GLMSG_SCAN_STATUS_REFRESHING));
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
	const struct GameLaunchHooks hooks = { saveLaunchStats, showLaunchBusy, &feedback };
	struct GameLaunchResult result = launchNativeGame(game, session->settings.saveStatsOnExit, &hooks);
	if (result.status != GAME_LAUNCH_SUCCEEDED)
		showError(window, gameLaunchMessage(result.status == GAME_LAUNCH_MISSING ?
			GLMSG_GAME_FILE_ERROR_ACCESS : GLMSG_LAUNCH_ERROR_START));
	return result.saveOnExit;
}

/* Text gadgets for status and details. button.gadget keeps the GA_Text pointer. */
static Object *newTextLine(const char *text, BOOL bold)
{
	return ButtonObject,
		GA_ReadOnly, TRUE,
		GA_Underscore, 0,
		GA_Text, text,
		BUTTON_BevelStyle, BVS_NONE,
		BUTTON_Transparent, TRUE,
		BUTTON_Justification, BCJ_LEFT,
		bold ? BUTTON_SoftStyle : TAG_IGNORE, FSF_BOLD,
	End;
}

static void disposeObjects(Object **objects, size_t count)
{
	for (size_t i = 0; i < count; i++)
		if (objects[i])
			DisposeObject(objects[i]);
}

/* Without a window, the text is stored and drawn with its group later. */
static void setText(struct Window *window, Object *gadget, const char *text)
{
	if (gadget)
		SetGadgetAttrs((struct Gadget *)gadget, window, NULL, GA_Text, text, TAG_DONE);
}

enum { DETAILS_PROMPT, DETAILS_GAME };

/* Only a change between the prompt and a game redraws the whole pane. OM_UPDATE renders the page. */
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
	for (int line = 0; line < DETAIL_LINES; line++)
		ui->detailText[line][0] = '\0';
	if (!game)
		strlcpy(ui->detailTitleText, gameLaunchMessage(GLMSG_DETAILS_EMPTY), sizeof(ui->detailTitleText));
	else
	{
		char buffer[GAME_TITLE_CAPACITY];
		strlcpy(ui->detailTitleText, gameListTitle(game, buffer, sizeof(buffer)), sizeof(ui->detailTitleText));
		int line = 0;
		snprintf(ui->detailText[line++], DETAIL_LINE_SIZE, gameLaunchMessage(GLMSG_DETAILS_GENRE),
			nativeGenreLabel(&ui->list, game->genre));
		if (game->chipset[0])
			snprintf(ui->detailText[line++], DETAIL_LINE_SIZE, gameLaunchMessage(GLMSG_DETAILS_CHIPSET),
				game->chipset);
		if (game->year > 0)
			snprintf(ui->detailText[line++], DETAIL_LINE_SIZE, gameLaunchMessage(GLMSG_DETAILS_YEAR),
				(long)game->year);
		if (game->players > 0)
			snprintf(ui->detailText[line++], DETAIL_LINE_SIZE, gameLaunchMessage(GLMSG_DETAILS_PLAYERS),
				(long)game->players);
	}
	/* Text for the hidden game page, or for a page about to give way to the prompt, isn't drawn. */
	struct Window *window = game && ui->detailsPageShown == DETAILS_GAME ? ui->window : NULL;
	setText(window, ui->detailTitle, ui->detailTitleText);
	for (int line = 0; line < DETAIL_LINES; line++)
		setText(window, ui->detailLines[line], ui->detailText[line]);
}

/*
 * A game shows its page before its preview loads. The prompt covers the area after the preview
 * is released, so an empty selection draws only the prompt.
 */
static void showSelectedDetails(struct NativeWindow *ui, const struct GameRecord *game)
{
	showDetailsText(ui, game);
	if (game)
		showDetailsPage(ui, DETAILS_GAME);
	if (game || ui->detailsPageShown == DETAILS_GAME)
		updateNativePreview(&ui->preview, ui->window, game);
	showDetailsPage(ui, game ? DETAILS_GAME : DETAILS_PROMPT);
}

/* WA_Title keeps the pointer, so the selected title is formatted into the window's buffer. */
static void showGame(struct NativeWindow *ui, const struct GameRecord *game)
{
	if (game)
	{
		char buffer[GAME_TITLE_CAPACITY];
		snprintf(ui->title, sizeof(ui->title), "%s - %s", appTitle,
			gameListTitle(game, buffer, sizeof(buffer)));
		SetAttrs(ui->object, WA_Title, ui->title, TAG_DONE);
	}
	else
		SetAttrs(ui->object, WA_Title, appTitle, TAG_DONE);
	SetGadgetAttrs((struct Gadget *)ui->launch, ui->window, NULL, GA_Disabled, game == NULL, TAG_DONE);
	if (ui->detailsShown)
		showSelectedDetails(ui, game);
}

static BOOL libraryEmpty(void)
{
	for (const struct GameRecord *game = liveGameLibrary.first; game; game = game->next)
		if (!game->deleted)
			return FALSE;
	return TRUE;
}

static void showGameCount(struct NativeWindow *ui)
{
	ULONG count = nativeListCount(&ui->list);
	if (count)
		snprintf(ui->statusText, sizeof(ui->statusText), gameLaunchMessage(GLMSG_LIBRARY_STATUS_VISIBLE_COUNT), (int)count);
	else
		strlcpy(ui->statusText, gameLaunchMessage(libraryEmpty() ? GLMSG_LIBRARY_STATUS_EMPTY : GLMSG_LIBRARY_STATUS_NO_MATCHES),
			sizeof(ui->statusText));
	ui->hintShown = FALSE;
	drawStatus(ui, ui->statusText);
}

/* Live search ignores one or two characters, so the status line says why the list is unchanged. */
static void showSearchHint(struct NativeWindow *ui)
{
	BOOL hint = FALSE;
	if (!ui->list.state.searchOnEnter)
	{
		ULONG text = 0;
		GetAttr(STRINGA_TextVal, ui->list.search, &text);
		size_t length = text ? strlen((const char *)text) : 0;
		hint = length > 0 && length < SEARCH_MIN_CHARS;
	}
	if (hint == ui->hintShown)
		return;
	if (hint)
	{
		ui->hintShown = TRUE;
		drawStatus(ui, gameLaunchMessage(GLMSG_LIBRARY_SEARCH_LIVE_HINT));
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

/* Layout. Wide windows show a sidebar; compact windows show choosers below a full-width search. */

static LONG largest(LONG a, LONG b)
{
	return a > b ? a : b;
}

/*
 * The two layouts differ only in the header and body groups. Measure those for the visible
 * layout, and measure the details and footer groups that both share. The root spacing is the
 * same in both. Each minimum is then exact: changes to the sidebar affect only the wide layout,
 * and changes to the details strip affect both. Choice labels don't change any minimum, because
 * every chooser and text slot has a fixed CHILD_MinWidth.
 */
static void measureLayout(struct NativeWindow *ui, struct TextFont *font, struct Screen *screen)
{
	struct LayoutLimits root, details, footer;
	LayoutLimits((struct Gadget *)ui->layout, &root, font, screen);
	LayoutLimits((struct Gadget *)ui->header, &ui->headerLimits[ui->compact], font, screen);
	LayoutLimits((struct Gadget *)ui->body, &ui->bodyLimits[ui->compact], font, screen);
	LayoutLimits((struct Gadget *)ui->details, &details, font, screen);
	LayoutLimits((struct Gadget *)ui->footer, &footer, font, screen);
	ui->sharedWidth = largest(details.MinWidth, footer.MinWidth);
	ui->sharedHeight = details.MinHeight + footer.MinHeight;
	const struct LayoutLimits *header = &ui->headerLimits[ui->compact];
	const struct LayoutLimits *body = &ui->bodyLimits[ui->compact];
	ui->spareWidth = root.MinWidth - largest(largest(header->MinWidth, body->MinWidth), ui->sharedWidth);
	ui->spareHeight = root.MinHeight - header->MinHeight - body->MinHeight - ui->sharedHeight;
	for (int mode = 0; mode < LAYOUT_MODES; mode++)
	{
		header = &ui->headerLimits[mode];
		body = &ui->bodyLimits[mode];
		ui->limits[mode].MinWidth = largest(largest(header->MinWidth, body->MinWidth), ui->sharedWidth) +
			ui->spareWidth;
		ui->limits[mode].MinHeight = header->MinHeight + body->MinHeight + ui->sharedHeight + ui->spareHeight;
	}
}

static void measureOpenLayout(struct NativeWindow *ui)
{
	measureLayout(ui, ui->window->RPort->Font, ui->window->WScreen);
}

/* window.class limits the window to the visible layout. Allow shrinking into the compact layout. */
static void applyWindowLimits(struct NativeWindow *ui)
{
	struct Window *window = ui->window;
	const struct LayoutLimits *compact = &ui->limits[LAYOUT_COMPACT];
	const struct LayoutLimits *wide = &ui->limits[LAYOUT_WIDE];
	if (ui->compact || !compact->MinWidth || compact->MinWidth > wide->MinWidth)
		return;
	LONG height = compact->MinHeight < wide->MinHeight ? compact->MinHeight : wide->MinHeight;
	WindowLimits(window, compact->MinWidth + window->BorderLeft + window->BorderRight,
		height + window->BorderTop + window->BorderBottom, 0, 0);
}

/*
 * Startup and resizing share this decision. The wide layout needs its measured minimum plus room
 * for a usable search field and Title column when the compact layout is narrower. A compact
 * layout that needs more width can still fit on a short screen if it needs less height.
 */
static LONG wideThreshold(const struct NativeWindow *ui)
{
	if (ui->limits[LAYOUT_COMPACT].MinWidth > ui->limits[LAYOUT_WIDE].MinWidth)
		return ui->limits[LAYOUT_WIDE].MinWidth;
	LONG threshold = ui->limits[LAYOUT_WIDE].MinWidth + ui->usefulWidth;
	LONG compact = ui->limits[LAYOUT_COMPACT].MinWidth + ui->switchGap;
	return threshold > compact ? threshold : compact;
}

static BOOL wantCompactLayout(const struct NativeWindow *ui, LONG width, LONG height)
{
	const struct LayoutLimits *wide = &ui->limits[LAYOUT_WIDE];
	const struct LayoutLimits *compact = &ui->limits[LAYOUT_COMPACT];
	if (width < compact->MinWidth)
		return compact->MinWidth <= wide->MinWidth;
	return width < wideThreshold(ui) || (height < wide->MinHeight && compact->MinHeight < wide->MinHeight);
}

static void removeChild(struct NativeWindow *ui, Object *parent, Object **child)
{
	if (*child)
		SetGadgetAttrs((struct Gadget *)parent, ui->window, NULL, LAYOUT_RemoveChild, *child, TAG_DONE);
	*child = NULL;
}

static Object *newSidebar(struct NativeWindow *ui)
{
	Object *library = ListBrowserObject,
		GA_ID, GID_LIBRARY,
		GA_RelVerify, TRUE,
		LISTBROWSER_ColumnInfo, ui->libraryColumns,
		LISTBROWSER_ColumnTitles, TRUE,
		LISTBROWSER_ShowSelected, TRUE,
		LISTBROWSER_Labels, &ui->list.libraryRows,
		LISTBROWSER_Selected, ui->list.groupIndex,
		/* All five views fit, so the scroller would only take width from the labels. */
		LISTBROWSER_VerticalProp, FALSE,
	End;
	Object *genres = ListBrowserObject,
		GA_ID, GID_GENRE,
		GA_RelVerify, TRUE,
		GA_Disabled, ui->list.state.hiddenOnly,
		LISTBROWSER_ColumnInfo, ui->genreColumns,
		LISTBROWSER_ColumnTitles, TRUE,
		LISTBROWSER_ShowSelected, TRUE,
		LISTBROWSER_Labels, &ui->list.genreRows,
	End;
	if (!library || !genres)
	{
		Object *parts[] = { library, genres };
		disposeObjects(parts, sizeof(parts) / sizeof(parts[0]));
		return NULL;
	}
	Object *sidebar = VLayoutObject,
		LAYOUT_AddChild, library,
		CHILD_WeightedHeight, 0,
		CHILD_MinHeight, ui->libraryHeight,
		LAYOUT_AddChild, genres,
	End;
	if (!sidebar)
		return NULL;
	ui->list.library = library;
	ui->list.genres = genres;
	return sidebar;
}

static Object *newCompactChoices(struct NativeWindow *ui)
{
	Object *group = ChooserObject,
		GA_ID, GID_LIBRARY,
		GA_RelVerify, TRUE,
		GA_TabCycle, TRUE,
		CHOOSER_PopUp, TRUE,
		CHOOSER_LabelArray, ui->list.libraryLabels,
		CHOOSER_Selected, ui->list.groupIndex,
	End;
	Object *genre = ChooserObject,
		GA_ID, GID_GENRE,
		GA_RelVerify, TRUE,
		GA_TabCycle, TRUE,
		GA_Disabled, ui->list.state.hiddenOnly,
		CHOOSER_PopUp, TRUE,
		CHOOSER_MaxLabels, SHRT_MAX,
		CHOOSER_Labels, &ui->list.genreLabels,
	End;
	if (!group || !genre)
	{
		Object *parts[] = { group, genre };
		disposeObjects(parts, sizeof(parts) / sizeof(parts[0]));
		return NULL;
	}
	/*
	 * The choices show "All games", "All genres" and "All chipsets" by default, so they need no
	 * side labels. Reserve room for the localized defaults. Longer choices are clipped in the
	 * box and shown in full in the pop-up.
	 */
	Object *row = HLayoutObject,
		LAYOUT_AddChild, group,
		CHILD_MinWidth, ui->groupChoiceWidth,
		LAYOUT_AddChild, genre,
		CHILD_MinWidth, ui->genreChoiceWidth,
		LAYOUT_AddChild, ui->list.chipsets,
		CHILD_NoDispose, TRUE,
		CHILD_MinWidth, ui->chipsetWidth,
	End;
	if (row)
	{
		ui->list.group = group;
		ui->list.genreChooser = genre;
	}
	return row;
}

static void removeLayoutControls(struct NativeWindow *ui)
{
	removeChild(ui, ui->header, &ui->headerRows[1]);
	removeChild(ui, ui->header, &ui->headerRows[0]);
	removeChild(ui, ui->body, &ui->sidebar);
	ui->list.library = ui->list.genres = ui->list.group = ui->list.genreChooser = NULL;
}

/* Build the controls of one layout around the persistent gadgets. No game rows are touched. */
static BOOL addLayoutControls(struct NativeWindow *ui, BOOL compact)
{
	if (!prepareNativeListChoices(&ui->list, compact, ui->window != NULL))
		return FALSE;
	/* Separate text gadgets let each caption use its own width in the horizontal row. */
	Object *searchCaption = newTextLine(gameLaunchMessage(GLMSG_LIBRARY_SEARCH_LABEL), FALSE);
	Object *chipsetCaption = compact ? NULL : newTextLine(gameLaunchMessage(GLMSG_LIBRARY_CHIPSET_LABEL), FALSE);
	if (!searchCaption || (!compact && !chipsetCaption))
	{
		Object *captions[] = { searchCaption, chipsetCaption };
		disposeObjects(captions, sizeof(captions) / sizeof(captions[0]));
		return FALSE;
	}
	ui->compact = compact;
	if (compact)
	{
		ui->headerRows[0] = HLayoutObject,
			LAYOUT_AddChild, searchCaption,
			CHILD_WeightedWidth, 0,
			LAYOUT_AddChild, ui->list.search,
			CHILD_NoDispose, TRUE,
			CHILD_MinWidth, ui->searchWidth,
		End;
		ui->headerRows[1] = ui->headerRows[0] ? newCompactChoices(ui) : NULL;
	}
	else
	{
		ui->headerRows[0] = HLayoutObject,
			LAYOUT_AddChild, searchCaption,
			CHILD_WeightedWidth, 0,
			LAYOUT_AddChild, ui->list.search,
			CHILD_NoDispose, TRUE,
			CHILD_MinWidth, ui->searchWidth,
			LAYOUT_AddChild, chipsetCaption,
			CHILD_WeightedWidth, 0,
			LAYOUT_AddChild, ui->list.chipsets,
			CHILD_NoDispose, TRUE,
			CHILD_WeightedWidth, 0,
			CHILD_MinWidth, ui->chipsetWidth,
		End;
		ui->sidebar = ui->headerRows[0] ? newSidebar(ui) : NULL;
	}
	for (int row = 0; row < 2; row++)
		if (ui->headerRows[row])
			SetGadgetAttrs((struct Gadget *)ui->header, NULL, NULL,
				LAYOUT_AddChild, ui->headerRows[row], CHILD_WeightedHeight, 0,
				CHILD_CacheDomain, FALSE, TAG_DONE);
	if (ui->sidebar)
		SetGadgetAttrs((struct Gadget *)ui->body, NULL, NULL,
			LAYOUT_Inverted, TRUE,
			LAYOUT_AddChild, ui->sidebar,
			CHILD_WeightedWidth, 0,
			CHILD_MinWidth, ui->sidebarWidth,
			CHILD_CacheDomain, FALSE,
			LAYOUT_Inverted, FALSE,
			TAG_DONE);
	if (!ui->headerRows[0] || (compact ? !ui->headerRows[1] : !ui->sidebar))
		return FALSE;
	/* The new controls get their screen coordinates during the window layout. */
	showNativeListChoices(&ui->list, NULL);
	return TRUE;
}

static BOOL switchLayout(struct NativeWindow *ui, BOOL compact)
{
	removeLayoutControls(ui);
	return addLayoutControls(ui, compact);
}

static void restoreSearchFocus(struct NativeWindow *ui)
{
	if (ui->searchFocused)
		ActivateLayoutGadget((struct Gadget *)ui->layout, ui->window, NULL, (ULONG)ui->list.search);
}

static void rethinkLayout(struct NativeWindow *ui)
{
	DoMethod(ui->object, WM_RETHINK);
	measureOpenLayout(ui);
	applyWindowLimits(ui);
}

/* Switch once per threshold crossing. The pending search, filters and selection stay in place. */
static BOOL applyLayoutMode(struct NativeWindow *ui)
{
	struct Window *window = ui->window;
	LONG width = window->Width - window->BorderLeft - window->BorderRight;
	LONG height = window->Height - window->BorderTop - window->BorderBottom;
	BOOL compact = wantCompactLayout(ui, width, height);
	if (compact != ui->compact)
	{
		BOOL genreFilterWasActive = ui->list.choices.genreFilterActive;
		if (!switchLayout(ui, compact))
			return FALSE;
		rethinkLayout(ui);
		showNativeListChoices(&ui->list, window);
		if (!genreFilterWasActive && selectedSessionGenre(&ui->list.choices) &&
		    !refreshList(ui, GAME_LIST_ATTACH_GENRE, NULL))
			return FALSE;
		/* The wide controls may have drawn over the border before the switch. */
		RefreshWindowFrame(window);
	}
	else
		applyWindowLimits(ui);
	restoreSearchFocus(ui);
	return TRUE;
}

/*
 * The strip pages between a prompt centred over the whole pane and the game page. The game page
 * holds the preview area, then the title, the detail lines and a filler that keeps them at the top.
 */
static Object *newDetailsStrip(struct NativeWindow *ui, ULONG page)
{
	Object *parts[DETAIL_LINES + 3] = { newTextLine(ui->detailTitleText, TRUE) };
	BOOL created = parts[0] != NULL;
	for (int line = 0; line < DETAIL_LINES; line++)
		created = (parts[line + 1] = newTextLine(ui->detailText[line], FALSE)) && created;
	created = (parts[DETAIL_LINES + 1] = VLayoutObject, End) && created;
	created = (parts[DETAIL_LINES + 2] = ButtonObject,
		GA_ReadOnly, TRUE,
		GA_Underscore, 0,
		GA_Text, gameLaunchMessage(GLMSG_DETAILS_EMPTY),
		BUTTON_BevelStyle, BVS_NONE,
		BUTTON_Transparent, TRUE,
		BUTTON_Justification, BCJ_CENTER,
	End) && created;
	if (!created)
	{
		disposeObjects(parts, sizeof(parts) / sizeof(parts[0]));
		return NULL;
	}
	Object *game = HLayoutObject,
		LAYOUT_AddChild, VLayoutObject,
			LAYOUT_AddChild, parts[0], CHILD_WeightedHeight, 0, CHILD_MinWidth, ui->textWidthMin,
			LAYOUT_AddChild, parts[1], CHILD_WeightedHeight, 0, CHILD_MinWidth, ui->textWidthMin,
			LAYOUT_AddChild, parts[2], CHILD_WeightedHeight, 0, CHILD_MinWidth, ui->textWidthMin,
			LAYOUT_AddChild, parts[3], CHILD_WeightedHeight, 0, CHILD_MinWidth, ui->textWidthMin,
			LAYOUT_AddChild, parts[4], CHILD_WeightedHeight, 0, CHILD_MinWidth, ui->textWidthMin,
			LAYOUT_AddChild, parts[5],
		End,
		CHILD_MinWidth, ui->textWidthMin,
	End;
	/* A long translated prompt is clipped rather than widening the window. */
	Object *prompt = game ? VLayoutObject,
		LAYOUT_AddChild, parts[DETAIL_LINES + 2], CHILD_MinWidth, ui->textWidthMin,
	End : NULL;
	Object *pages = prompt ? PageObject,
		PAGE_Add, prompt,
		PAGE_Add, game,
		PAGE_Current, page,
	End : NULL;
	Object *strip = pages ? HLayoutObject,
		LAYOUT_BevelStyle, BVS_GROUP,
		LAYOUT_SpaceOuter, TRUE,
		LAYOUT_AddChild, pages,
	End : NULL;
	if (!strip)
	{
		/* Each group owns its children once created. */
		if (pages)
			DisposeObject(pages);
		else
		{
			DisposeObject(prompt ? prompt : parts[DETAIL_LINES + 2]);
			if (game)
				DisposeObject(game);
		}
		return NULL;
	}
	ui->detailsPage = pages;
	ui->detailsPageShown = page;
	ui->previewPlacement = game;
	ui->detailTitle = parts[0];
	for (int line = 0; line < DETAIL_LINES; line++)
		ui->detailLines[line] = parts[line + 1];
	return strip;
}

/* The strip and its preview are created only while shown. Collapsing it skips preview loading. */
static BOOL showDetails(struct NativeWindow *ui, struct Screen *screen, BOOL shown)
{
	ui->detailsShown = FALSE;
	if (ui->detailsStrip)
	{
		detachNativePreview(&ui->preview);
		removeChild(ui, ui->details, &ui->detailsStrip);
		ui->previewPlacement = ui->detailsPage = NULL;
		ui->detailTitle = NULL;
		for (int line = 0; line < DETAIL_LINES; line++)
			ui->detailLines[line] = NULL;
	}
	if (shown)
	{
		const struct GameRecord *game = ui->window ? nativeListSelection(&ui->list) : NULL;
		/* No page exists yet, so the text is only formatted. */
		showDetailsText(ui, game);
		Object *strip = newDetailsStrip(ui, game ? DETAILS_GAME : DETAILS_PROMPT);
		if (!strip)
			return FALSE;
		ui->detailsStrip = strip;
		configureNativePreview(&ui->preview, screen, ui->previewPlacement, ui->screenshotPreferences);
		SetGadgetAttrs((struct Gadget *)ui->details, ui->window, NULL,
			LAYOUT_AddChild, strip, CHILD_WeightedHeight, 0, CHILD_CacheDomain, FALSE, TAG_DONE);
		ui->detailsShown = TRUE;
	}
	SetGadgetAttrs((struct Gadget *)ui->detailsToggle, ui->window, NULL,
		GA_Text, gameLaunchMessage(shown ? GLMSG_DETAILS_HIDE : GLMSG_DETAILS_SHOW), TAG_DONE);
	return TRUE;
}

static BOOL setDetailsVisible(struct NativeWindow *ui, BOOL shown)
{
	if (!showDetails(ui, ui->window->WScreen, shown))
		return FALSE;
	rethinkLayout(ui);
	const struct GameRecord *game = nativeListSelection(&ui->list);
	if (shown && game)
		updateNativePreview(&ui->preview, ui->window, game);
	return TRUE;
}

static ULONG textWidth(struct Screen *screen, const char *text)
{
	struct IntuiText measure = { 0 };
	measure.ITextFont = screen->Font;
	measure.IText = (UBYTE *)text;
	return IntuiTextLength(&measure);
}

/* A sortable numeric column fits its translated title, four digits, the sort arrow and margins. */
static WORD numericColumnWidth(struct Screen *screen, enum GameLaunchMessageId title)
{
	ULONG width = textWidth(screen, gameLaunchMessage(title));
	if (textWidth(screen, "0000") > width)
		width = textWidth(screen, "0000");
	return width + screen->Font->ta_YSize + 12;
}

static void measureSidebar(struct NativeWindow *ui, struct Screen *screen)
{
	ULONG width = textWidth(screen, gameLaunchMessage(GLMSG_LIBRARY_HEADING));
	const char *allGenres = gameLaunchMessage(GLMSG_LIBRARY_GENRE_ANY);
	const char *labels[] = { allGenres, gameLaunchMessage(GLMSG_LIBRARY_GENRE_HEADING) };
	for (size_t i = 0; i < LIBRARY_VIEW_COUNT; i++)
		if (textWidth(screen, ui->list.libraryLabels[i]) > width)
			width = textWidth(screen, ui->list.libraryLabels[i]);
	for (size_t i = 0; i < sizeof(labels) / sizeof(labels[0]); i++)
		if (textWidth(screen, labels[i]) > width)
			width = textWidth(screen, labels[i]);
	/* Text margins and room for the scroller. */
	ui->sidebarWidth = width + 40;
	/*
	 * Five view rows of one font height each, a title row five pixels taller, the frame and a
	 * pixel of room. A 13-pixel font measured 88 pixels for all five rows.
	 */
	ui->libraryHeight = 6 * screen->Font->ta_YSize + 12;
	/* Labels arrive after the list loads, so reserve room for the default and the pop-up glyph. */
	ui->chipsetWidth = textWidth(screen, gameLaunchMessage(GLMSG_LIBRARY_CHIPSET_ANY)) + 40;
	/* The details toggle alternates between two labels. */
	ui->toggleWidth = textWidth(screen, gameLaunchMessage(GLMSG_DETAILS_SHOW));
	if (textWidth(screen, gameLaunchMessage(GLMSG_DETAILS_HIDE)) > ui->toggleWidth)
		ui->toggleWidth = textWidth(screen, gameLaunchMessage(GLMSG_DETAILS_HIDE));
	ui->toggleWidth += 16;
	/* Beyond the wide minimum, keep about 16 more characters for search and the Title column. */
	ui->usefulWidth = textWidth(screen, "nnnnnnnnnnnnnnnn");
	/* The wide layout always starts a little above the compact minimum. */
	ui->switchGap = textWidth(screen, "nnnn");
	/* Both startup views, plus the pop-up glyph and frame. */
	ui->groupChoiceWidth = largest(textWidth(screen, ui->list.libraryLabels[LIBRARY_VIEW_ALL]),
		textWidth(screen, ui->list.libraryLabels[LIBRARY_VIEW_FAVOURITES])) + 28;
	ui->genreChoiceWidth = textWidth(screen, allGenres) + 28;
	ui->searchWidth = textWidth(screen, "nnnnnnnnnn");
	/* Status and details text is clipped rather than widening the window. */
	ui->textWidthMin = textWidth(screen, "nnnnnnnnnnnn");
}

static Object *newRootLayout(struct NativeWindow *ui)
{
	ui->list.search = StringObject,
		GA_ID, GID_SEARCH,
		GA_RelVerify, TRUE,
		GA_TabCycle, TRUE,
		STRINGA_MaxChars, GAME_TITLE_CAPACITY - 1,
	End;
	ui->list.chipsets = ChooserObject,
		GA_ID, GID_CHIPSET,
		GA_RelVerify, TRUE,
		GA_TabCycle, TRUE,
		CHOOSER_PopUp, TRUE,
		CHOOSER_MaxLabels, SHRT_MAX,
		CHOOSER_Labels, &ui->list.chipsetLabels,
	End;
	if (!ui->list.search || !ui->list.chipsets)
		return NULL;
	Object *root = VLayoutObject,
		LAYOUT_SpaceOuter, TRUE,
		LAYOUT_SpaceInner, TRUE,
		LAYOUT_AddChild, ui->header = VLayoutObject, End,
		CHILD_WeightedHeight, 0,
		LAYOUT_AddChild, ui->body = HLayoutObject,
			LAYOUT_AddChild, ui->list.games = ListBrowserObject,
				GA_ID, GID_GAMES,
				GA_RelVerify, TRUE,
				LISTBROWSER_ColumnInfo, ui->list.columns,
				LISTBROWSER_ColumnTitles, TRUE,
				LISTBROWSER_TitleClickable, TRUE,
				LISTBROWSER_ShowSelected, TRUE,
				LISTBROWSER_Labels, &ui->list.rows,
			End,
		End,
		LAYOUT_AddChild, ui->details = VLayoutObject,
			LAYOUT_AddChild, HLayoutObject,
				LAYOUT_AddChild, VLayoutObject, End,
				LAYOUT_AddChild, ui->detailsToggle = ButtonObject,
					GA_ID, GID_DETAILS,
					GA_RelVerify, TRUE,
					GA_Text, gameLaunchMessage(GLMSG_DETAILS_SHOW),
				End,
				CHILD_WeightedWidth, 0,
				CHILD_MinWidth, ui->toggleWidth,
			End,
			CHILD_WeightedHeight, 0,
		End,
		CHILD_WeightedHeight, 0,
		LAYOUT_AddChild, ui->footer = HLayoutObject,
			LAYOUT_AddChild, ui->status = newTextLine(gameLaunchMessage(GLMSG_LIBRARY_STATUS_LOADING), FALSE),
			CHILD_MinWidth, ui->textWidthMin,
			LAYOUT_AddChild, ui->launch = ButtonObject,
				GA_ID, GID_LAUNCH,
				GA_RelVerify, TRUE,
				GA_Disabled, TRUE,
				GA_Text, gameLaunchMessage(GLMSG_LAUNCH_BUTTON),
			End,
			CHILD_WeightedWidth, 0,
		End,
		CHILD_WeightedHeight, 0,
	End;
	/*
	 * Layout switches and the details toggle change what these groups hold. layout.gadget would
	 * otherwise keep their first sizes, so the compact rows would overlap the list.
	 */
	if (root)
		SetGadgetAttrs((struct Gadget *)root, NULL, NULL,
			LAYOUT_ModifyChild, ui->header, CHILD_CacheDomain, FALSE,
			LAYOUT_ModifyChild, ui->body, CHILD_CacheDomain, FALSE,
			LAYOUT_ModifyChild, ui->details, CHILD_CacheDomain, FALSE,
			TAG_DONE);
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
		DisposeObject(image);
	}
	FreeScreenDrawInfo(screen, drawInfo);
	return height;
}

/*
 * Measure both layouts with the screen font before opening, then open the one that fits.
 * Neither layout loads game rows or pictures here.
 */
static BOOL chooseOpeningLayout(struct NativeWindow *ui, struct Screen *screen, BOOL detailsShown,
	ULONG *innerWidth, ULONG *innerHeight)
{
	struct TextFont *font = screen->RastPort.Font;
	if (!showDetails(ui, screen, detailsShown) || !addLayoutControls(ui, FALSE))
		return FALSE;
	measureLayout(ui, font, screen);
	if (!switchLayout(ui, TRUE))
		return FALSE;
	measureLayout(ui, font, screen);

	LONG fontHeight = screen->Font->ta_YSize;
	LONG availableWidth = screen->Width - screen->WBorLeft - screen->WBorRight;
	/* The title bar and a bottom border that holds the size gadget. */
	LONG availableHeight = screen->Height - screen->WBorTop - fontHeight - 1 - sizeGadgetHeight(screen);
	BOOL wide = !wantCompactLayout(ui, availableWidth, availableHeight);
	if (wide && !switchLayout(ui, FALSE))
		return FALSE;
	/* On a short screen, start with the details strip collapsed for this session. */
	if (!wide && ui->detailsShown && ui->limits[LAYOUT_COMPACT].MinHeight > availableHeight)
	{
		if (!showDetails(ui, screen, FALSE))
			return FALSE;
		measureLayout(ui, font, screen);
	}
	const struct LayoutLimits *limits = &ui->limits[ui->compact];
	LONG width = 559, height = 337;
	if (width < limits->MinWidth)
		width = limits->MinWidth;
	if (height < limits->MinHeight)
		height = limits->MinHeight;
	/* Open wide only at a size the resize rule also treats as wide. */
	if (wide && width < wideThreshold(ui))
		width = wideThreshold(ui);
	if (width > availableWidth && availableWidth >= limits->MinWidth)
		width = availableWidth;
	if (height > availableHeight && availableHeight >= limits->MinHeight)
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
	ULONG windowSignal = 0;
	GetAttr(WINDOW_SigMask, ui->object, &windowSignal);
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
				if (!applyLayoutMode(ui))
					return FALSE;
				continue;
			}
			if (eventClass == WMHI_RAWKEY)
			{
				/* Keys reach the window only while the search field is inactive. */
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
					if (editNativeSettings(window, &session->settings))
					{
						list->state.searchOnEnter = session->settings.searchOnEnter != 0;
						showSearchHint(ui);
						/* A page's child geometry is established before it joins the live layout. */
						if (ui->detailsShown && !setDetailsVisible(ui, TRUE))
							return FALSE;
					}
					break;

				case CMD_EDIT_SCAN_DRAWERS:
					editNativeRepositories(window, &session->repositories);
					break;

				case CMD_ADD_STANDALONE_GAME:
				case CMD_EDIT_GAME_INFO:
				case CMD_EDIT_LAUNCH_OPTIONS:
				{
					struct GameRecord *game = nativeListSelection(list);
					if (action != CMD_ADD_STANDALONE_GAME && !game)
					{
						showError(window, gameLaunchMessage(GLMSG_ALERT_SELECTION_REQUIRED));
						break;
					}
					BOOL changed;
					if (action == CMD_ADD_STANDALONE_GAME)
					{
						game = addNativeGame(window, &list->choices);
						changed = game != NULL;
					}
					else if (action == CMD_EDIT_GAME_INFO)
						changed = editNativeGameInfo(window, game, &list->choices);
					else
						changed = editNativeGameProperties(window, game);
					if (changed)
					{
						saveGameList(window, &session->savedList);
						if (!refreshList(ui, GAME_LIST_EDIT, game))
							return FALSE;
					}
					break;
				}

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
					/* Sidebar lists and choosers share one filter state, so a repeat changes nothing. */
					if (chooseNativeListFilter(list, action == GID_LIBRARY ? NATIVE_CHOICE_GROUP :
					    action == GID_GENRE ? NATIVE_CHOICE_GENRE : NATIVE_CHOICE_CHIPSET))
					{
						if (!refreshList(ui, GAME_LIST_FILTER, NULL))
							return FALSE;
					}
					else
						/* A click on an empty sidebar row clears its highlight. */
						showNativeListChoices(list, window);
					break;

				case GID_DETAILS:
					if (!setDetailsVisible(ui, !ui->detailsShown))
						return FALSE;
					break;

				case CMD_PLAY_SELECTED:
				case GID_LAUNCH:
				{
					struct GameRecord *game = nativeListSelection(list);
					if (!game && action == CMD_PLAY_SELECTED)
						showError(window, gameLaunchMessage(GLMSG_ALERT_SELECTION_REQUIRED));
					else if (game && launchGame(window, game, session))
						statsChanged = TRUE;
					break;
				}

				case CMD_SCAN_LIBRARY:
					if (scanSelectedRepository(ui, session) &&
					    !refreshList(ui, GAME_LIST_RELOAD, NULL))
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

#define WINDOW_MENU_ITEM(message, key, action, flags) { \
	.nm_Type = NM_ITEM, .nm_Label = (STRPTR)gameLaunchMessage(message), \
	.nm_CommKey = (key), .nm_Flags = (flags), .nm_UserData = (APTR)(action) \
}

int main(void)
{
	struct Library *intuition = NULL;
	const struct {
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
			fprintf(stderr, gameLaunchMessage(GLMSG_STARTUP_ERROR_LIBRARY_REQUIRED), libraries[opened].name);
			fputc('\n', stderr);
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

	ui.libraryColumns[0].ci_Width = 100;
	ui.libraryColumns[0].ci_Title = (STRPTR)gameLaunchMessage(GLMSG_LIBRARY_HEADING);
	ui.libraryColumns[1].ci_Width = -1;
	ui.genreColumns[0].ci_Width = 100;
	ui.genreColumns[0].ci_Title = (STRPTR)gameLaunchMessage(GLMSG_LIBRARY_GENRE_HEADING);
	ui.genreColumns[1].ci_Width = -1;
	struct NewMenu menus[] = {
		{ NM_TITLE, (STRPTR)appTitle },
		WINDOW_MENU_ITEM(GLMSG_MENU_WORKBENCH_ABOUT, GL_SHORTCUT_ABOUT, CMD_SHOW_ABOUT, 0),
		WINDOW_MENU_ITEM(GLMSG_MENU_WORKBENCH_GUIDE, NULL, CMD_OPEN_GUIDE, 0),
		WINDOW_MENU_ITEM(GLMSG_MENU_WORKBENCH_QUIT, GL_SHORTCUT_QUIT, CMD_QUIT, 0),
		{ NM_TITLE, (STRPTR)gameLaunchMessage(GLMSG_MENU_PLAY_TITLE) },
		WINDOW_MENU_ITEM(GLMSG_MENU_PLAY_START, NULL, CMD_PLAY_SELECTED, 0),
		WINDOW_MENU_ITEM(GLMSG_MENU_PLAY_LAUNCH_OPTIONS, GL_SHORTCUT_LAUNCH_OPTIONS,
			CMD_EDIT_LAUNCH_OPTIONS, 0),
		WINDOW_MENU_ITEM(GLMSG_MENU_PLAY_OPEN_DRAWER, GL_SHORTCUT_OPEN_DRAWER, CMD_OPEN_GAME_DRAWER, 0),
		{ NM_TITLE, (STRPTR)gameLaunchMessage(GLMSG_MENU_MANAGE_LIBRARY_TITLE) },
		WINDOW_MENU_ITEM(GLMSG_MENU_MANAGE_LIBRARY_SCAN, GL_SHORTCUT_SCAN, CMD_SCAN_LIBRARY, 0),
		WINDOW_MENU_ITEM(GLMSG_MENU_MANAGE_LIBRARY_SCAN_DRAWERS, GL_SHORTCUT_SCAN_DRAWERS, CMD_EDIT_SCAN_DRAWERS, 0),
		WINDOW_MENU_ITEM(GLMSG_MENU_MANAGE_LIBRARY_ADD_GAME, GL_SHORTCUT_ADD_GAME, CMD_ADD_STANDALONE_GAME, 0),
		WINDOW_MENU_ITEM(GLMSG_MENU_MANAGE_LIBRARY_EDIT_INFO, GL_SHORTCUT_EDIT_INFO, CMD_EDIT_GAME_INFO, 0),
		WINDOW_MENU_ITEM(GLMSG_MENU_MANAGE_LIBRARY_HIDDEN_ONLY, GL_SHORTCUT_HIDDEN_ONLY,
			CMD_TOGGLE_HIDDEN_ONLY, CHECKIT | MENUTOGGLE),
		{ NM_TITLE, (STRPTR)gameLaunchMessage(GLMSG_MENU_SETTINGS_TITLE) },
		WINDOW_MENU_ITEM(GLMSG_MENU_SETTINGS_OPEN, GL_SHORTCUT_SETTINGS, CMD_OPEN_SETTINGS, 0),
		{ NM_END }
	};

	/* The layout is measured with the font of the screen the window opens on. */
	screen = LockPubScreen(NULL);
	ULONG innerWidth = 0, innerHeight = 0;
	if (screen)
	{
		if (!allocateNativeListColumns(&ui.list, numericColumnWidth(screen, GLMSG_LIBRARY_COLUMN_YEAR),
		    numericColumnWidth(screen, GLMSG_LIBRARY_COLUMN_PLAYERS)))
		{
			fprintf(stderr, "GameLaunch: %s\n", gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
			goto cleanup;
		}
		measureSidebar(&ui, screen);
		ui.layout = newRootLayout(&ui);
	}
	/* Reserve the details strip before WM_OPEN sizes the window and lays out the panes. */
	if (ui.layout && chooseOpeningLayout(&ui, screen, !session.settings.hideDetailsAtStartup,
	    &innerWidth, &innerHeight))
		ui.object = WindowObject,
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
			WINDOW_Layout, ui.layout,
		End;
	if (ui.object)
		ui.window = RA_OpenWindow(ui.object);
	if (!ui.window)
	{
		fprintf(stderr, "GameLaunch: %s\n", gameLaunchMessage(GLMSG_STARTUP_ERROR_WINDOW));
		goto cleanup;
	}
	UnlockPubScreen(NULL, screen);
	screen = NULL;
	applyWindowLimits(&ui);

	struct WindowBusy busy;
	if (!beginWindowBusy(ui.window, &busy))
	{
		showError(ui.window, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		goto cleanup;
	}
	/* The details strip stays text-only here. Pictures wait for a selected game. */
	enum SavedListLoadResult loadResult = loadSavedList(&session.savedList);
	enum GameLaunchMessageId loadMessage = 0;
	if (loadResult == SAVED_LIST_RECOVERY_FAILED)
		loadMessage = GLMSG_LIBRARY_ERROR_RECOVERY;
	else if (loadResult == SAVED_LIST_READ_FAILED)
		loadMessage = GLMSG_LIBRARY_ERROR_READ;
	else if (loadResult == SAVED_LIST_NO_MEMORY ||
	         updateNativeList(&ui.list, ui.window, GAME_LIST_RELOAD, NULL) == NATIVE_LIST_ERROR)
		loadMessage = GLMSG_ALERT_RESOURCE_UNAVAILABLE;
	else
		showGameCount(&ui);
	endWindowBusy(ui.window, &busy);
	if (loadMessage)
	{
		showError(ui.window, gameLaunchMessage(loadMessage));
		goto cleanup;
	}
	if (!loadNativeRepositories(&session.repositories))
		showError(ui.window, gameLaunchMessage(GLMSG_SCAN_DRAWERS_ERROR_LOAD));
	if (runWindow(&ui, &session))
		result = 0;
	else
		fprintf(stderr, "GameLaunch: %s\n", gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));

cleanup:
	if (ui.object)
		DisposeObject(ui.object);
	else if (ui.layout)
		DisposeObject(ui.layout);
	/* Search and chipset move between layouts, so the window leaves them to us. */
	if (ui.list.search)
		DisposeObject(ui.list.search);
	if (ui.list.chipsets)
		DisposeObject(ui.list.chipsets);
	if (screen)
		UnlockPubScreen(NULL, screen);
	closeNativePreview(&ui.preview);
	freeNativeRepositories(session.repositories);
	freeNativeList(&ui.list);
	gameLibraryClear(&liveGameLibrary);
	closeNativeLocale();
	if (LowLevelBase)
		CloseLibrary(LowLevelBase);
	while (opened > 0)
	{
		opened--;
		CloseLibrary(*libraries[opened].base);
	}
	return result;
}
