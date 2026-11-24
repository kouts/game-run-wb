/* Experimental AmigaOS 3.2 ReAction frontend for iGame. */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <clib/alib_protos.h>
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
#define __NOLIBBASE__
#include <proto/locale.h>
#undef __NOLIBBASE__
#include <proto/string.h>
#include <proto/window.h>
#include <proto/wb.h>
#include <reaction/reaction_macros.h>

#define iGame_NUMBERS
#include "iGame_strings.h"

#include "iGameExtern.h"
#include "chipsetList.h"
#include "gameLaunch.h"
#include "genresList.h"
#include "nativeGameEdit.h"
#include "nativeListView.h"
#include "nativePreview.h"
#include "nativeRepositories.h"
#include "nativeSettings.h"
#include "repository.h"
#include "savedListFile.h"
#include "slavesList.h"
#include "strfuncs.h"
#include "version.h"

const char iGameVersionTag[] = "\0" VERSION;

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
struct Library *LocaleBase;
struct Library *WorkbenchBase;
struct Library *LowLevelBase;
struct Library *AmigaGuideBase;
struct Catalog *Catalog;

LONG __stack = 32768;

enum { GID_SEARCH = 1, GID_GAMES, GID_GROUP, GID_GENRE, GID_CHIPSET };
enum { MENU_COMMAND = 100, MENU_GUIDE = MENU_LAST };
enum { KEY_UP = 0x4c, KEY_DOWN = 0x4d, KEY_RIGHT = 0x4e, KEY_LEFT = 0x4f,
	KEY_RETURN = 0x44, KEY_ENTER = 0x43, KEY_HELP = 0x5f };

static const char appTitle[] = "iGame 68K";

enum { WINDOW_TITLE_SIZE = sizeof(appTitle) + 3 + MAX_SLAVE_TITLE_SIZE };

struct NativeWindow
{
	Object *object, *layout;
	struct Window *window;
	struct NativeListView list;
	struct NativePreview preview;
	Object *previewPlacement, *status;
	char title[WINDOW_TITLE_SIZE];
	char statusText[MAX_SLAVE_TITLE_SIZE];
};

struct NativeSession
{
	igame_settings settings;
	repos_list *repositories;
	struct SavedListSession savedList;
};

static void showError(struct Window *window, const char *message)
{
	struct EasyStruct requester = {
		sizeof(requester), 0, (STRPTR)GetMBString(MSG_ErrorTitle), "%s", (STRPTR)GetMBString(MSG_BT_AboutOK)
	};
	ULONG args[] = { (ULONG)message };
	EasyRequestArgs(window, &requester, NULL, args);
}

static void showAbout(struct Window *window)
{
	char text[384];
	snprintf(text, sizeof(text), "%s " IGAME_VERSION " (" IGAME_STRINGIFY(RELEASE_DATE) ")\n%s "
		IGAME_STRINGIFY(IGAME_TARGET_CPU) "\n\nGiannis Koutsaftakis\n\nCopyright 2005-%d\n%s", appTitle,
		GetMBString(MSG_compiledForAboutWin), COPY_END_YEAR, GetMBString(MSG_TX_About));
	struct EasyStruct requester = {
		sizeof(requester), 0, (STRPTR)GetMBString(MSG_WI_About), "%s", (STRPTR)GetMBString(MSG_BT_AboutOK)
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
		showError(window, GetMBString(MSG_NotEnoughMemory));
		return;
	}
	AmigaGuideBase = OpenLibrary("amigaguide.library", 39);
	BOOL shown = FALSE;
	if (AmigaGuideBase)
	{
		struct NewAmigaGuide request = { 0 };
		request.nag_Name = PROGDIR "iGame.guide";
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
		showError(window, GetMBString(MSG_NativeGuideFailed));
}

static void openGameFolder(struct Window *window, const slavesList *game)
{
	if (!game)
	{
		showError(window, GetMBString(MSG_SelectGameFromList));
		return;
	}
	char drawer[MAX_PATH_SIZE];
	const char *file = FilePart(game->path);
	size_t length = file - game->path;
	if (length == 0)
		strcpy(drawer, PROGDIR);
	else
	{
		memcpy(drawer, game->path, length);
		drawer[length] = '\0';
	}
	if (!openWorkbenchPath(drawer))
		showError(window, GetMBString(MSG_DirectoryNotFound));
}

static void showScanError(struct Window *window, LONG error)
{
	char message[128];
	if (!Fault(error, GetMBString(MSG_ScanIncomplete), message, sizeof(message)))
		snprintf(message, sizeof(message), GetMBString(MSG_RepoScanFailed), (long)error);
	showError(window, message);
}

static void saveGameList(struct Window *window, struct SavedListSession *savedList)
{
	enum SavedListSaveResult saveResult = saveSavedList(savedList);
	if (saveResult == SAVED_LIST_WARN_PROTECTED)
		showError(window, GetMBString(MSG_OriginalListKept));
	else if (saveResult == SAVED_LIST_SAVE_FAILED)
		showError(window, GetMBString(MSG_ListSaveFailed));
}

static void drawStatus(struct NativeWindow *ui, const char *text)
{
	SetGadgetAttrs((struct Gadget *)ui->status, ui->window, NULL, GA_Text, text, TAG_DONE);
}

static void showScanDrawer(struct NativeWindow *ui, const char *name)
{
	/* button.gadget clips GA_Text to the current gadget width. */
	snprintf(ui->statusText, sizeof(ui->statusText), GetMBString(MSG_ScanningPleaseWait), name);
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
			ASLFR_TitleText, GetMBString(MSG_MNlabelScan),
			ASLFR_InitialDrawer, PROGDIR,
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
	const char *path = session->repositories ? session->repositories->repo : drawer;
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
		drawStatus(ui, GetMBString(MSG_SavingGamelist));
		saveGameList(window, &session->savedList);
	}
	drawStatus(ui, GetMBString(result.error ? MSG_ScanIncomplete : MSG_ScanCompletedUpdatingList));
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

static BOOL launchGame(struct Window *window, slavesList *game, struct NativeSession *session)
{
	struct LaunchFeedback feedback = { .window = window, .savedList = &session->savedList };
	const struct GameLaunchHooks hooks = { saveLaunchStats, showLaunchBusy, &feedback };
	struct GameLaunchResult result = launchNativeGame(game, session->settings.save_stats_on_exit, &hooks);
	if (result.status != GAME_LAUNCH_SUCCEEDED)
		showError(window, GetMBString(result.status == GAME_LAUNCH_MISSING ?
			MSG_slavePathDoesntExist : MSG_ErrorExecutingWhdload));
	return result.saveOnExit;
}

/* WA_Title keeps the pointer, so the selected title is formatted into the window's buffer. */
static void showGame(struct NativeWindow *ui, const slavesList *game)
{
	if (game)
	{
		char buffer[MAX_SLAVE_TITLE_SIZE];
		snprintf(ui->title, sizeof(ui->title), "%s - %s", appTitle,
			gameListTitle(game, buffer, sizeof(buffer)));
		SetAttrs(ui->object, WA_Title, ui->title, TAG_DONE);
	}
	else
		SetAttrs(ui->object, WA_Title, appTitle, TAG_DONE);
	updateNativePreview(&ui->preview, ui->window, game);
}

static void showGameCount(struct NativeWindow *ui)
{
	ULONG count = 0;
	GetAttr(LISTBROWSER_TotalNodes, ui->list.games, &count);
	snprintf(ui->statusText, sizeof(ui->statusText), GetMBString(MSG_TotalNumberOfGames), (int)count);
	drawStatus(ui, ui->statusText);
}

static BOOL refreshList(struct NativeWindow *ui, enum GameListEvent event, const slavesList *edited)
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
			slavesList *game = nativeListSelection(&ui->list);
			return game && launchGame(ui->window, game, session);
		}
		default:
			return FALSE;
	}
	if (moveNativeList(&ui->list, ui->window, move))
		showGame(ui, nativeListSelection(&ui->list));
	return FALSE;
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
				/* Live search applies before the joystick is read in the same tick. */
				if (!refreshList(ui, GAME_LIST_TICK, NULL))
					return FALSE;
				if (LowLevelBase && handleListKey(ui, session, joystickKey(&previousJoystick)))
					statsChanged = TRUE;
				continue;
			}
			if (eventClass == WMHI_RAWKEY)
			{
				if (action == KEY_HELP)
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
				action = MENU_COMMAND + (ULONG)GTMENUITEM_USERDATA(item);
			}
			else if (eventClass != WMHI_GADGETUP)
				continue;

			switch (action)
			{
				case MENU_COMMAND + MENU_QUIT:
					goto done;

				case MENU_COMMAND + MENU_ABOUT:
					showAbout(window);
					break;

				case MENU_COMMAND + MENU_GUIDE:
					showGuide(window);
					break;

				case MENU_COMMAND + MENU_GAMEFOLDER:
					openGameFolder(window, nativeListSelection(list));
					break;

				case MENU_COMMAND + MENU_SETTINGS:
					if (editNativeSettings(window, &session->settings))
					{
						list->state.searchOnEnter = session->settings.filter_use_enter != 0;
						configureNativePreview(&ui->preview, ui->object, window, window->WScreen,
							ui->previewPlacement, &session->settings, nativeListSelection(list));
					}
					break;

				case MENU_COMMAND + MENU_REPOSITORIES:
					editNativeRepositories(window, &session->repositories);
					break;

				case MENU_COMMAND + MENU_ADDGAME:
				case MENU_COMMAND + MENU_ITEMINFO:
				case MENU_COMMAND + MENU_GAMEPROPERTIES:
				{
					slavesList *game = nativeListSelection(list);
					if (action != MENU_COMMAND + MENU_ADDGAME && !game)
					{
						showError(window, GetMBString(MSG_SelectGameFromList));
						break;
					}
					BOOL changed;
					if (action == MENU_COMMAND + MENU_ADDGAME)
					{
						game = addNativeGame(window, !list->genres);
						changed = game != NULL;
					}
					else if (action == MENU_COMMAND + MENU_ITEMINFO)
						changed = editNativeGameInfo(window, game, !list->genres);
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

				case MENU_COMMAND + MENU_SHOWHIDDEN:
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
				case GID_GROUP:
				case GID_GENRE:
				case GID_CHIPSET:
					if (!refreshList(ui, GAME_LIST_FILTER, NULL))
						return FALSE;
					break;

				case MENU_COMMAND + MENU_SCAN:
					if (scanSelectedRepository(ui, session) &&
					    !refreshList(ui, GAME_LIST_RELOAD, NULL))
						return FALSE;
					break;

				case GID_GAMES:
				{
					enum NativeListClick click = clickNativeList(list, window);
					if (click == NATIVE_LIST_SORTED)
						break;
					slavesList *game = nativeListSelection(list);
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
	initNativeList(&ui.list);

	int result = 10;
	int opened = 0;
	struct Screen *previewScreen = NULL;
	for (; opened < sizeof(libraries) / sizeof(libraries[0]); opened++)
	{
		struct Library *base = OpenLibrary(libraries[opened].name, 47);
		if (!base)
		{
			fprintf(stderr, "iGame requires %s version 47.\n", libraries[opened].name);
			goto cleanup;
		}
		*libraries[opened].base = base;
	}
	IntuitionBase = (struct IntuitionBase *)intuition;
	LowLevelBase = OpenLibrary("lowlevel.library", 40);

	LocaleBase = OpenLibrary("locale.library", 37);
	if (LocaleBase)
		Catalog = OpenCatalog(NULL, "iGame.catalog", OC_BuiltInLanguage, "english", TAG_DONE);
	loadNativeSettings(&session.settings);
	ui.list.state.searchOnEnter = session.settings.filter_use_enter != 0;
	ULONG initialGroup = session.settings.start_with_favorites ? GROUP_FAVOURITES : GROUP_SHOWALL;

	if (!allocateNativeListColumns(&ui.list))
	{
		fprintf(stderr, "iGame: %s\n", GetMBString(MSG_NotEnoughMemory));
		goto cleanup;
	}

	const char *groups[] = {
		[GROUP_SHOWALL] = GetMBString(MSG_NativeAllGames),
		[GROUP_FAVOURITES] = GetMBString(MSG_FilterFavorites),
		[GROUP_LAST_PLAYED] = GetMBString(MSG_FilterLastPlayed),
		[GROUP_MOST_PLAYED] = GetMBString(MSG_FilterMostPlayed),
		[GROUP_NEVER_PLAYED] = GetMBString(MSG_FilterNeverPlayed),
		NULL
	};
	struct ColumnInfo genreColumns[] = {
		{ 100, (STRPTR)GetMBString(MSG_LV_GenresListTitle), 0 },
		{ -1, NULL, 0 }
	};
	struct NewMenu menus[] = {
		{ NM_TITLE, (STRPTR)GetMBString(MSG_MNlabel2Actions) },
		{ NM_ITEM, (STRPTR)GetMBString(MSG_MNlabelScan), MENU_SCANREPOS_HOTKEY, 0, 0, (APTR)MENU_SCAN },
		{ NM_ITEM, (STRPTR)GetMBString(MSG_MNMainAddnonWHDLoadgame), MENU_ADDNONWHDLOADGAME_HOTKEY, 0, 0,
			(APTR)MENU_ADDGAME },
		{ NM_ITEM, (STRPTR)GetMBString(MSG_MNMainMenuShowHidehiddenentries), "H", CHECKIT | MENUTOGGLE, 0,
			(APTR)MENU_SHOWHIDDEN },
		{ NM_ITEM, (STRPTR)GetMBString(MSG_NativeGuide), NULL, 0, 0, (APTR)MENU_GUIDE },
		{ NM_ITEM, (STRPTR)GetMBString(MSG_MNMainAbout), MENU_ABOUT_HOTKEY, 0, 0, (APTR)MENU_ABOUT },
		{ NM_ITEM, (STRPTR)GetMBString(MSG_MNMainQuit), MENU_QUIT_HOTKEY, 0, 0, (APTR)MENU_QUIT },
		{ NM_TITLE, (STRPTR)GetMBString(MSG_MNlabel2Game) },
		{ NM_ITEM, (STRPTR)GetMBString(MSG_MNMainProperties), MENU_PROPERTIES_HOTKEY, 0, 0,
			(APTR)MENU_GAMEPROPERTIES },
		{ NM_ITEM, (STRPTR)GetMBString(MSG_MNMainIformation), MENU_INFORMATION_HOTKEY, 0, 0,
			(APTR)MENU_ITEMINFO },
		{ NM_ITEM, (STRPTR)GetMBString(MSG_MNMainOpenCurrentDir), MENU_DELETE_HOTKEY, 0, 0, (APTR)MENU_GAMEFOLDER },
		{ NM_TITLE, (STRPTR)GetMBString(MSG_MNMainPreferences) },
		{ NM_ITEM, (STRPTR)GetMBString(MSG_MNMainiGameSettings), "T", 0, 0, (APTR)MENU_SETTINGS },
		{ NM_ITEM, (STRPTR)GetMBString(MSG_MNlabel2GameRepositories), "E", 0, 0, (APTR)MENU_REPOSITORIES },
		{ NM_END }
	};
	ui.object = WindowObject,
		WA_Title, appTitle,
		/* Match the MUI reference's outer size with the native window borders. */
		WA_InnerWidth, 559,
		WA_InnerHeight, 337,
		WA_Activate, TRUE,
		WA_AutoAdjust, TRUE,
		WA_DragBar, TRUE,
		WA_DepthGadget, TRUE,
		WA_CloseGadget, TRUE,
		WA_SizeGadget, TRUE,
		WA_SizeBBottom, TRUE,
		WA_IDCMP, IDCMP_GADGETUP | IDCMP_CLOSEWINDOW | IDCMP_NEWSIZE | IDCMP_MENUPICK |
			IDCMP_RAWKEY | IDCMP_INTUITICKS,
		WINDOW_NewMenu, menus,
		WINDOW_Layout, ui.layout = VLayoutObject,
			LAYOUT_SpaceOuter, TRUE,
			LAYOUT_SpaceInner, TRUE,
			LAYOUT_AddChild, HLayoutObject,
				LAYOUT_AddChild, ui.list.search = StringObject,
					GA_ID, GID_SEARCH,
					GA_RelVerify, TRUE,
					GA_TabCycle, TRUE,
					STRINGA_MaxChars, MAX_SLAVE_TITLE_SIZE - 1,
				End,
				Label(GetMBString(MSG_LA_Filter)),
			End,
			CHILD_WeightedHeight, 0,
			LAYOUT_AddChild, HLayoutObject,
				LAYOUT_AddChild, VLayoutObject,
					LAYOUT_AddChild, ui.list.group = ChooserObject,
						GA_ID, GID_GROUP,
						GA_RelVerify, TRUE,
						GA_TabCycle, TRUE,
						CHOOSER_PopUp, TRUE,
						CHOOSER_LabelArray, groups,
						CHOOSER_Selected, initialGroup,
					End,
					CHILD_WeightedHeight, 0,
					LAYOUT_AddChild, ui.list.games = ListBrowserObject,
						GA_ID, GID_GAMES,
						GA_RelVerify, TRUE,
						LISTBROWSER_ColumnInfo, ui.list.columns,
						LISTBROWSER_ColumnTitles, TRUE,
						LISTBROWSER_TitleClickable, TRUE,
						LISTBROWSER_ShowSelected, TRUE,
						LISTBROWSER_Labels, &ui.list.rows,
					End,
				End,
				session.settings.hide_side_panel ? TAG_IGNORE : CHILD_WeightBar, TRUE,
				session.settings.hide_side_panel ? TAG_IGNORE : LAYOUT_AddChild,
					session.settings.hide_side_panel ? NULL : (ui.previewPlacement = VLayoutObject,
					LAYOUT_AddChild, ui.list.chipsets = ChooserObject,
						GA_ID, GID_CHIPSET,
						GA_RelVerify, TRUE,
						GA_TabCycle, TRUE,
						CHOOSER_PopUp, TRUE,
						CHOOSER_MaxLabels, SHRT_MAX,
						CHOOSER_Labels, &ui.list.chipsetLabels,
					End,
					CHILD_WeightedHeight, 0,
					LAYOUT_AddChild, ui.list.genres = ListBrowserObject,
						GA_ID, GID_GENRE,
						GA_RelVerify, TRUE,
						LISTBROWSER_ColumnInfo, genreColumns,
						LISTBROWSER_ColumnTitles, TRUE,
						LISTBROWSER_ShowSelected, TRUE,
						LISTBROWSER_Labels, &ui.list.genreRows,
						LISTBROWSER_Selected, 0,
					End,
					/* Reserve room in the genre list while the pane sizes to all its children. */
					CHILD_MinWidth, 180,
				End),
			End,
			LAYOUT_AddChild, ui.status = ButtonObject,
				GA_ReadOnly, TRUE,
				GA_Underscore, 0,
				GA_Text, GetMBString(MSG_LoadingSavedList),
				BUTTON_BevelStyle, BVS_NONE,
				BUTTON_Transparent, TRUE,
				BUTTON_Justification, BCJ_LEFT,
			End,
			CHILD_WeightedHeight, 0,
		End,
	End;

	/* Reserve the preview space before WM_OPEN sizes the window and lays out the panes. */
	if (ui.object && ui.previewPlacement && !session.settings.hide_screenshots)
		previewScreen = LockPubScreen(NULL);
	if (previewScreen)
	{
		SetAttrs(ui.object, WA_PubScreen, previewScreen, TAG_DONE);
		configureNativePreview(&ui.preview, ui.object, NULL, previewScreen, ui.previewPlacement,
			&session.settings, NULL);
	}
	if (ui.object)
		ui.window = RA_OpenWindow(ui.object);
	if (!ui.window)
	{
		fprintf(stderr, "iGame: %s\n", GetMBString(MSG_NativeWindowFailed));
		goto cleanup;
	}
	if (previewScreen)
	{
		UnlockPubScreen(NULL, previewScreen);
		previewScreen = NULL;
	}

	struct WindowBusy busy;
	if (!beginWindowBusy(ui.window, &busy))
	{
		showError(ui.window, GetMBString(MSG_NotEnoughMemory));
		goto cleanup;
	}
	if (ui.preview.area)
		updateNativePreview(&ui.preview, ui.window, NULL);
	else
		configureNativePreview(&ui.preview, ui.object, ui.window, ui.window->WScreen,
			ui.previewPlacement, &session.settings, NULL);
	enum SavedListLoadResult loadResult = loadSavedList(&session.savedList);
	ULONG loadMessage = 0;
	if (loadResult == SAVED_LIST_RECOVERY_FAILED)
		loadMessage = MSG_ListRecoveryFailed;
	else if (loadResult == SAVED_LIST_READ_FAILED)
		loadMessage = MSG_FailedOpeningGameslist;
	else if (loadResult == SAVED_LIST_NO_MEMORY ||
	         updateNativeList(&ui.list, ui.window, GAME_LIST_RELOAD, NULL) == NATIVE_LIST_ERROR)
		loadMessage = MSG_NotEnoughMemory;
	else
		showGameCount(&ui);
	endWindowBusy(ui.window, &busy);
	if (loadMessage)
	{
		showError(ui.window, GetMBString(loadMessage));
		goto cleanup;
	}
	if (!loadNativeRepositories(&session.repositories))
		showError(ui.window, GetMBString(MSG_RepositoryLoadFailed));
	if (runWindow(&ui, &session))
		result = 0;
	else
		fprintf(stderr, "iGame: %s\n", GetMBString(MSG_NotEnoughMemory));

cleanup:
	if (ui.object)
		DisposeObject(ui.object);
	if (previewScreen)
		UnlockPubScreen(NULL, previewScreen);
	closeNativePreview(&ui.preview);
	freeNativeRepositories(session.repositories);
	freeNativeList(&ui.list);
	emptyGenresList();
	emptyChipsetList();
	emptySlavesList();
	if (Catalog)
		CloseCatalog(Catalog);
	if (LocaleBase)
		CloseLibrary(LocaleBase);
	if (LowLevelBase)
		CloseLibrary(LowLevelBase);
	while (opened > 0)
	{
		opened--;
		CloseLibrary(*libraries[opened].base);
	}
	return result;
}
