#include "formatText.h"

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
#include "nativeControls.h"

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

LONG __stack = 32768;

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
	CMD_EDIT_SCAN_DRAWERS,
	CMD_ADD_STANDALONE_GAME,
	CMD_EDIT_GAME_INFO,
	CMD_TOGGLE_HIDDEN_ONLY,
	CMD_OPEN_SETTINGS,
	CMD_TOGGLE_DETAILS
};
enum { KEY_UP = 0x4c, KEY_DOWN = 0x4d, KEY_RIGHT = 0x4e, KEY_LEFT = 0x4f,
	KEY_RETURN = 0x44, KEY_ENTER = 0x43 };
/* Matches MIN_TITLE_FILTER_CHARS in gameList.c. */
enum { SEARCH_MIN_CHARS = 3 };
enum { DETAIL_LINES = 4, DETAIL_LINE_SIZE = GAME_GENRE_CAPACITY + 48 };

static const char appTitle[] = "GameLaunch";

enum { WINDOW_TITLE_SIZE = sizeof(appTitle) + 3 + GAME_TITLE_CAPACITY };

struct NativeWindow
{
	Object *object, *layout;
	struct Window *window;
	struct NativeListView list;
	struct NativePreview preview;
	Object *previewPlacement, *previewStatus, *status;
	Object *details, *detailsStrip, *detailsPage;
	Object *detailTitle, *detailLines[DETAIL_LINES];
	/* The details page shows the prompt for an empty selection and the game otherwise. */
	ULONG detailsPageShown;
	BOOL detailsShown, searchFocused, hintShown;
	ULONG chipsetWidth, groupChoiceWidth, genreChoiceWidth, searchWidth, textWidthMin, previewStatusWidth;
	const struct NativeScreenshotPreferences *screenshotPreferences;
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
	formatText(text, sizeof(text), "%s " GAMELAUNCH_VERSION " (" GAMELAUNCH_STRINGIFY(RELEASE_DATE) ")\n%s "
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
		formatText(message, sizeof(message), gameLaunchMessage(GLMSG_SCAN_ERROR_CODE), (long)error);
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
	formatText(ui->statusText, sizeof(ui->statusText), gameLaunchMessage(GLMSG_SCAN_STATUS_DRAWER), name);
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
		formatText(ui->detailText[line++], DETAIL_LINE_SIZE, gameLaunchMessage(GLMSG_DETAILS_GENRE),
			nativeGenreLabel(&ui->list, game->genre));
		if (game->chipset[0])
			formatText(ui->detailText[line++], DETAIL_LINE_SIZE, gameLaunchMessage(GLMSG_DETAILS_CHIPSET),
				game->chipset);
		if (game->year > 0)
			formatText(ui->detailText[line++], DETAIL_LINE_SIZE, gameLaunchMessage(GLMSG_DETAILS_YEAR),
				(long)game->year);
		if (game->players > 0)
			formatText(ui->detailText[line++], DETAIL_LINE_SIZE, gameLaunchMessage(GLMSG_DETAILS_PLAYERS),
				(long)game->players);
	}
	/* Text for the hidden game page, or for a page about to give way to the prompt, isn't drawn. */
	struct Window *window = game && ui->detailsPageShown == DETAILS_GAME ? ui->window : NULL;
	setText(window, ui->detailTitle, ui->detailTitleText);
	for (int line = 0; line < DETAIL_LINES; line++)
		setText(window, ui->detailLines[line], ui->detailText[line]);
}

static void showDetailsPreview(struct NativeWindow *ui, const struct GameRecord *game)
{
	BOOL available = updateNativePreview(&ui->preview, ui->window, game);
	setText(ui->window, ui->previewStatus,
		game && !available ? gameLaunchMessage(GLMSG_DETAILS_PREVIEW_UNAVAILABLE) : "");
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
		showDetailsPreview(ui, game);
	showDetailsPage(ui, game ? DETAILS_GAME : DETAILS_PROMPT);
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
		formatText(ui->statusText, sizeof(ui->statusText), gameLaunchMessage(GLMSG_LIBRARY_STATUS_VISIBLE_COUNT), (int)count);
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

static void removeChild(struct NativeWindow *ui, Object *parent, Object **child)
{
	if (*child)
		SetGadgetAttrs((struct Gadget *)parent, ui->window, NULL, LAYOUT_RemoveChild, *child, TAG_DONE);
	*child = NULL;
}

/*
 * The strip pages between a prompt centred over the whole pane and the game page. The game page
 * holds the preview beside the game title, detail lines and preview status.
 */
static Object *newDetailsStrip(struct NativeWindow *ui, ULONG page)
{
	Object *parts[DETAIL_LINES + 3] = { newTextLine(ui->detailTitleText, TRUE) };
	BOOL created = parts[0] != NULL;
	for (int line = 0; line < DETAIL_LINES; line++)
		created = (parts[line + 1] = newTextLine(ui->detailText[line], FALSE)) && created;
	created = (parts[DETAIL_LINES + 1] = newTextLine("", FALSE)) && created;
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
	Object *game = newNativeClassObject(LayoutBase,
		LAYOUT_AddChild, newNativeClassObject(LayoutBase, LAYOUT_Orientation, LAYOUT_ORIENT_VERT,
			LAYOUT_AddChild, parts[0], CHILD_WeightedHeight, 0, CHILD_MinWidth, ui->textWidthMin,
			LAYOUT_AddChild, parts[1], CHILD_WeightedHeight, 0, CHILD_MinWidth, ui->textWidthMin,
			LAYOUT_AddChild, parts[2], CHILD_WeightedHeight, 0, CHILD_MinWidth, ui->textWidthMin,
			LAYOUT_AddChild, parts[3], CHILD_WeightedHeight, 0, CHILD_MinWidth, ui->textWidthMin,
			LAYOUT_AddChild, parts[4], CHILD_WeightedHeight, 0, CHILD_MinWidth, ui->textWidthMin,
			LAYOUT_AddChild, parts[DETAIL_LINES + 1], CHILD_MinWidth, ui->previewStatusWidth,
		End,
	End;
	/* A long translated prompt is clipped rather than widening the window. */
	Object *prompt = game ? newNativeClassObject(LayoutBase, LAYOUT_Orientation, LAYOUT_ORIENT_VERT,
		LAYOUT_AddChild, parts[DETAIL_LINES + 2], CHILD_MinWidth, ui->textWidthMin,
	End : NULL;
	Object *pages = prompt ? PageObject,
		PAGE_Add, prompt,
		PAGE_Add, game,
		PAGE_Current, page,
	End : NULL;
	Object *strip = pages ? newNativeClassObject(LayoutBase,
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
	ui->previewStatus = parts[DETAIL_LINES + 1];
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
		ui->previewPlacement = ui->previewStatus = ui->detailsPage = NULL;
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
	return TRUE;
}

static BOOL setDetailsVisible(struct NativeWindow *ui, BOOL shown)
{
	if (!showDetails(ui, ui->window->WScreen, shown))
		return FALSE;
	DoMethod(ui->object, WM_RETHINK);
	const struct GameRecord *game = nativeListSelection(&ui->list);
	if (shown && game)
		showDetailsPreview(ui, game);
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

static void measureControls(struct NativeWindow *ui, struct Screen *screen)
{
	/* Labels arrive after the list loads, so reserve room for the default and the pop-up glyph. */
	ui->chipsetWidth = textWidth(screen, gameLaunchMessage(GLMSG_LIBRARY_CHIPSET_ANY)) + 40;
	/* Both startup views, plus the pop-up glyph and frame. */
	ULONG allGames = textWidth(screen, ui->list.libraryLabels[LIBRARY_VIEW_ALL]);
	ULONG favourites = textWidth(screen, ui->list.libraryLabels[LIBRARY_VIEW_FAVOURITES]);
	ui->groupChoiceWidth = (allGames > favourites ? allGames : favourites) + 28;
	ui->genreChoiceWidth = textWidth(screen, gameLaunchMessage(GLMSG_LIBRARY_GENRE_ANY)) + 28;
	ui->searchWidth = textWidth(screen, "nnnnnnnnnn");
	/* Status and details text is clipped rather than widening the window. */
	ui->textWidthMin = textWidth(screen, "nnnnnnnnnnnn");
	/* Leave room for the localized preview status and the text gadget's padding. */
	ui->previewStatusWidth = textWidth(screen, gameLaunchMessage(GLMSG_DETAILS_PREVIEW_UNAVAILABLE)) + 8;
}

/*
 * Keep the children caller-owned until the layout is built. Both unattached
 * children and children reached before a failed construction can then be freed
 * here. A successful layout takes ownership of all of them.
 */
#define LayoutChild(child) { LAYOUT_AddChild, (ULONG)(child) }, { CHILD_NoDispose, TRUE }

static Object *newOwnedLayout(struct TagItem *tags)
{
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
	return layout;
}

static Object *newSearchRow(struct NativeWindow *ui)
{
	Object *caption = newTextLine(gameLaunchMessage(GLMSG_LIBRARY_SEARCH_LABEL), FALSE);
	ui->list.search = newNativeClassObject(StringBase,
		GA_ID, GID_SEARCH,
		GA_RelVerify, TRUE,
		GA_TabCycle, TRUE,
		STRINGA_MaxChars, GAME_TITLE_CAPACITY - 1,
	End;
	return newOwnedLayout((struct TagItem[]){
		LayoutChild(caption), { CHILD_WeightedWidth, 0 },
		LayoutChild(ui->list.search), { CHILD_MinWidth, ui->searchWidth },
		{ TAG_DONE, 0 },
	});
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
	list->genreChooser = newNativeClassObject(ChooserBase,
		GA_ID, GID_GENRE,
		GA_RelVerify, TRUE,
		GA_TabCycle, TRUE,
		GA_Disabled, list->state.hiddenOnly,
		CHOOSER_PopUp, TRUE,
		CHOOSER_MaxLabels, SHRT_MAX,
		CHOOSER_Labels, &list->genreLabels,
		CHOOSER_Selected, list->choices.genres.selected,
	End;
	list->chipsets = newNativeClassObject(ChooserBase,
		GA_ID, GID_CHIPSET,
		GA_RelVerify, TRUE,
		GA_TabCycle, TRUE,
		CHOOSER_PopUp, TRUE,
		CHOOSER_MaxLabels, SHRT_MAX,
		CHOOSER_Labels, &list->chipsetLabels,
		CHOOSER_Selected, list->choices.chipsets.selected,
	End;
	/*
	 * Reserve room for the localized defaults. Longer choices are clipped
	 * in the box and shown in full in the pop-up.
	 */
	return newOwnedLayout((struct TagItem[]){
		LayoutChild(list->group), { CHILD_MinWidth, ui->groupChoiceWidth },
		LayoutChild(list->genreChooser), { CHILD_MinWidth, ui->genreChoiceWidth },
		LayoutChild(list->chipsets), { CHILD_MinWidth, ui->chipsetWidth },
		{ TAG_DONE, 0 },
	});
}

static Object *newRootLayout(struct NativeWindow *ui)
{
	if (!prepareNativeListChoices(&ui->list))
		return NULL;
	Object *header = newOwnedLayout((struct TagItem[]){
		{ LAYOUT_Orientation, LAYOUT_ORIENT_VERT },
		LayoutChild(newSearchRow(ui)), { CHILD_WeightedHeight, 0 },
		LayoutChild(newChoiceRow(ui)), { CHILD_WeightedHeight, 0 },
		{ TAG_DONE, 0 },
	});
	ui->list.games = newNativeClassObject(ListBrowserBase,
		GA_ID, GID_GAMES,
		GA_RelVerify, TRUE,
		LISTBROWSER_ColumnInfo, ui->list.columns,
		LISTBROWSER_ColumnTitles, TRUE,
		LISTBROWSER_TitleClickable, TRUE,
		LISTBROWSER_ShowSelected, TRUE,
		LISTBROWSER_Labels, &ui->list.rows,
	End;
	Object *body = newOwnedLayout((struct TagItem[]){
		LayoutChild(ui->list.games),
		{ TAG_DONE, 0 },
	});
	ui->details = newNativeClassObject(LayoutBase, LAYOUT_Orientation, LAYOUT_ORIENT_VERT, End;
	Object *root = newOwnedLayout((struct TagItem[]){
		{ LAYOUT_Orientation, LAYOUT_ORIENT_VERT },
		{ LAYOUT_SpaceOuter, TRUE },
		{ LAYOUT_SpaceInner, TRUE },
		LayoutChild(header), { CHILD_WeightedHeight, 0 },
		LayoutChild(body),
		LayoutChild(ui->details), { CHILD_WeightedHeight, 0 },
		LayoutChild(ui->status = newTextLine(gameLaunchMessage(GLMSG_LIBRARY_STATUS_LOADING), FALSE)),
		{ CHILD_WeightedHeight, 0 }, { CHILD_MinWidth, ui->textWidthMin },
		{ TAG_DONE, 0 },
	});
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
						showError(window, gameLaunchMessage(GLMSG_ALERT_SELECTION_REQUIRED));
					else if (launchGame(window, game, session))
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

/* A zero action starts a menu. The first menu uses the application title. */
static const struct MenuEntry
{
	enum GameLaunchMessageId message;
	UBYTE action;
	char key[2];
} menuEntries[] = {
	{ 0, 0, "" },
	{ GLMSG_MENU_WORKBENCH_ABOUT, CMD_SHOW_ABOUT, GL_SHORTCUT_ABOUT },
	{ GLMSG_MENU_WORKBENCH_GUIDE, CMD_OPEN_GUIDE, "" },
	{ GLMSG_MENU_SETTINGS_OPEN, CMD_OPEN_SETTINGS, GL_SHORTCUT_SETTINGS },
	{ GLMSG_MENU_WORKBENCH_QUIT, CMD_QUIT, GL_SHORTCUT_QUIT },
	{ GLMSG_MENU_PLAY_TITLE, 0, "" },
	{ GLMSG_MENU_PLAY_START, CMD_PLAY_SELECTED, "" },
	{ GLMSG_MENU_MANAGE_LIBRARY_EDIT_INFO, CMD_EDIT_GAME_INFO, GL_SHORTCUT_EDIT_INFO },
	{ GLMSG_MENU_PLAY_LAUNCH_OPTIONS, CMD_EDIT_LAUNCH_OPTIONS, GL_SHORTCUT_LAUNCH_OPTIONS },
	{ GLMSG_MENU_PLAY_OPEN_DRAWER, CMD_OPEN_GAME_DRAWER, GL_SHORTCUT_OPEN_DRAWER },
	{ GLMSG_MENU_MANAGE_LIBRARY_TITLE, 0, "" },
	{ GLMSG_MENU_MANAGE_LIBRARY_SCAN, CMD_SCAN_LIBRARY, GL_SHORTCUT_SCAN },
	{ GLMSG_MENU_MANAGE_LIBRARY_SCAN_DRAWERS, CMD_EDIT_SCAN_DRAWERS, GL_SHORTCUT_SCAN_DRAWERS },
	{ GLMSG_MENU_MANAGE_LIBRARY_ADD_GAME, CMD_ADD_STANDALONE_GAME, GL_SHORTCUT_ADD_GAME },
	{ GLMSG_MENU_VIEW_TITLE, 0, "" },
	{ GLMSG_DETAILS_SHOW, CMD_TOGGLE_DETAILS, "" },
	{ GLMSG_MENU_MANAGE_LIBRARY_HIDDEN_ONLY, CMD_TOGGLE_HIDDEN_ONLY, GL_SHORTCUT_HIDDEN_ONLY },
};

static void buildMenus(struct NewMenu *menus, BOOL detailsShown)
{
	for (size_t i = 0; i < sizeof(menuEntries) / sizeof(menuEntries[0]); i++)
	{
		const struct MenuEntry *entry = &menuEntries[i];
		struct NewMenu *menu = &menus[i];
		menu->nm_Type = entry->action ? NM_ITEM : NM_TITLE;
		menu->nm_Label = (STRPTR)(entry->message ? gameLaunchMessage(entry->message) : appTitle);
		menu->nm_CommKey = entry->key[0] ? (STRPTR)entry->key : NULL;
		menu->nm_UserData = (APTR)(ULONG)entry->action;
		if (entry->action == CMD_TOGGLE_DETAILS || entry->action == CMD_TOGGLE_HIDDEN_ONLY)
			menu->nm_Flags = CHECKIT | MENUTOGGLE;
		if (entry->action == CMD_TOGGLE_DETAILS && detailsShown)
			menu->nm_Flags |= CHECKED;
	}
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
			formatFile(stderr, gameLaunchMessage(GLMSG_STARTUP_ERROR_LIBRARY_REQUIRED), libraries[opened].name);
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

	/* The layout is measured with the font of the screen the window opens on. */
	screen = LockPubScreen(NULL);
	ULONG innerWidth = 0, innerHeight = 0;
	if (screen)
	{
		if (!allocateNativeListColumns(&ui.list, numericColumnWidth(screen, GLMSG_LIBRARY_COLUMN_YEAR),
		    numericColumnWidth(screen, GLMSG_LIBRARY_COLUMN_PLAYERS)))
		{
			formatFile(stderr, "GameLaunch: %s\n", gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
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
		formatFile(stderr, "GameLaunch: %s\n", gameLaunchMessage(GLMSG_STARTUP_ERROR_WINDOW));
		goto cleanup;
	}
	UnlockPubScreen(NULL, screen);
	screen = NULL;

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
		formatFile(stderr, "GameLaunch: %s\n", gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));

cleanup:
	if (ui.object)
		DisposeObject(ui.object);
	else if (ui.layout)
		DisposeObject(ui.layout);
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
