#include "formatText.h"

/* ReAction editors for game information, file properties and manual entries. */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <clib/alib_protos.h>
#include <libraries/asl.h>
#include <proto/asl.h>
#include <proto/button.h>
#include <proto/chooser.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>
#include <proto/intuition.h>
#include <proto/label.h>
#include <proto/layout.h>
#include <proto/string.h>
#include <proto/window.h>
#define __NOLIBBASE__
#include <proto/checkbox.h>
#include <proto/texteditor.h>
#undef __NOLIBBASE__
#include <reaction/reaction_macros.h>

#include "nativeControls.h"
#include "nativeLocale.h"

#include "gameList.h"
#include "gameMetadata.h"
#include "nativeGameEdit.h"
#include "repository.h"
#include "sessionChoices.h"
#include "libraryGames.h"
#include "strfuncs.h"
#undef SetGadgetAttrs

enum {
	EDIT_SAVE = 1, EDIT_CANCEL, EDIT_BROWSE, EDIT_PATH, EDIT_GENRE,
	EDIT_LEMON, EDIT_HOL, EDIT_POUET
};

struct GameEditor
{
	Object *object;
	struct Window *window;
	struct Window *parent;
	struct Requester parentLock;
	ULONG signals;
	BOOL parentLocked;
};

struct PathBuffers
{
	char contents[GAME_PATH_CAPACITY];
	char work[GAME_PATH_CAPACITY];
	char undo[GAME_PATH_CAPACITY];
};

static const char *const linkNames[] = { "Lemon Amiga", "Hall of Light", "Pou\xebt" };
static const char *const linkFormats[] = {
	"https://www.lemonamiga.com/games/details.php?id=%s",
	"https://amiga.abime.net/games/view/game/id/%s",
	"https://www.pouet.net/prod.php?which=%s"
};

/* URL_OpenA is OpenURL's first public entry, with URL in A0 and tags in A1. */
#ifdef __VBCC__
static ULONG openGameURL(__reg("a6") struct Library *, __reg("a0") const char *,
	__reg("a1") struct TagItem *) = "\tjsr\t-30(a6)";
#else
/* The portable NDK prototypes omit these register-ABI entry points. */
extern ULONG openGameURL(struct Library *, const char *, struct TagItem *);
extern Class *__CHECKBOX_GetClass(void *);
extern Class *__TEXTEDITOR_GetClass(void *);
#endif

static void editMessage(struct Window *window, const char *message)
{
	struct EasyStruct request = {
		.es_StructSize = sizeof(request), .es_Title = "GameLaunch",
		.es_TextFormat = "%s", .es_GadgetFormat = (STRPTR)gameLaunchMessage(GLMSG_ACKNOWLEDGE_OK)
	};
	ULONG args[] = { (ULONG)message };
	EasyRequestArgs(window, &request, NULL, args);
}

static BOOL openEditor(struct GameEditor *editor, struct Window *parent, Object *object)
{
	editor->object = object;
	editor->parent = parent;
	if (!object || !(editor->window = RA_OpenWindow(object)))
	{
		editMessage(parent, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		return FALSE;
	}
	GetAttr(WINDOW_SigMask, object, &editor->signals);
	InitRequester(&editor->parentLock);
	editor->parentLocked = Request(&editor->parentLock, parent);
	return TRUE;
}

static void closeEditor(struct GameEditor *editor)
{
	if (editor->object)
		DisposeObject(editor->object);
	if (editor->parentLocked)
		EndRequest(&editor->parentLock, editor->parent);
	if (editor->parent)
		ActivateWindow(editor->parent);
}

/* Every editor owns its layout and a separate IDCMP port. */
static Object *editorWindow(struct Window *parent, const char *title, ULONG width, ULONG height, Object *layout)
{
	return newNativeClassObject(WindowBase, WA_Title, title, WA_InnerWidth, width, WA_InnerHeight, height,
		WA_Activate, TRUE, WA_DragBar, TRUE, WA_CloseGadget, TRUE,
		WA_AutoAdjust, TRUE, WA_CustomScreen, parent->WScreen,
		WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_GADGETUP | IDCMP_RAWKEY,
		WINDOW_RefWindow, parent, WINDOW_Position, WPOS_CENTERWINDOW,
		WINDOW_Layout, layout,
	End;
}

static ULONG nextEditorAction(struct GameEditor *editor)
{
	for (;;)
	{
		UWORD code;
		ULONG event;
		while ((event = RA_HandleInput(editor->object, &code)) != WMHI_LASTMSG)
		{
			ULONG kind = event & WMHI_CLASSMASK;
			if (kind == WMHI_GADGETUP)
				return event & WMHI_GADGETMASK;
			if (kind == WMHI_CLOSEWINDOW || (kind == WMHI_RAWKEY && (event & WMHI_KEYMASK) == 0x45))
				return EDIT_CANCEL;
		}
		if (Wait(editor->signals | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)
		{
			Signal(FindTask(NULL), SIGBREAKF_CTRL_C);
			return EDIT_CANCEL;
		}
	}
}

static Object *editorActions(enum GameLaunchMessageId save, enum GameLaunchMessageId cancel)
{
	return newNativeClassObject(LayoutBase,
		LAYOUT_AddChild, newNativeButton(gameLaunchMessage(save), EDIT_SAVE),
		LAYOUT_AddChild, newNativeButton(gameLaunchMessage(cancel), EDIT_CANCEL),
	End;
}

static Object *readOnlyField(const char *value)
{
	return newNativeClassObject(StringBase, GA_ReadOnly, TRUE, STRINGA_TextVal, value, End;
}

static const char *stringValue(Object *gadget)
{
	ULONG value = 0;
	GetAttr(STRINGA_TextVal, gadget, &value);
	return value ? (const char *)value : "";
}

static BOOL csvFieldIsSafe(const char *value)
{
	/* The CSV reader treats an embedded quote followed by ';' as a field boundary. */
	return !strpbrk(value, "\r\n") && !strstr(value, "\";");
}

static BOOL checkText(struct Window *window, const char *title, const char *genre)
{
	if (!csvFieldIsSafe(title) || !csvFieldIsSafe(genre))
	{
		editMessage(window, gameLaunchMessage(GLMSG_GAME_EDIT_ERROR_TITLE_OR_GENRE));
		return FALSE;
	}
	return TRUE;
}

static const char *splitGamePath(const char *path, char *drawer)
{
	const char *filename = FilePart(path);
	size_t length = filename - path;
	memcpy(drawer, path, length);
	drawer[length] = '\0';
	return filename;
}

static void pickGenre(struct Window *window, Object *chooser, Object *field, const struct GenreChoices *choices)
{
	ULONG selected = 0;
	if (GetAttr(CHOOSER_Selected, chooser, &selected) && selected < choices->count)
		SetGadgetAttrs((struct Gadget *)field, window, NULL, STRINGA_TextVal,
			sessionGenreEditText(choices, selected), TAG_DONE);
}

static void readInfoForGame(const struct GameRecord *game, struct GameInfoMetadata *details)
{
	char path[GAME_PATH_CAPACITY];
	splitGamePath(game->path, path);
	if (AddPart(path, GAME_METADATA_FILE, sizeof(path)))
		readGameInfoMetadata(path, details);
}

static void followGameLink(struct Window *window, struct Library *browser, const struct GameInfoMetadata *details, ULONG action)
{
	size_t index = action - EDIT_LEMON;
	char url[128];
	struct TagItem defaults[] = { { TAG_DONE, 0 } };
	formatText(url, sizeof(url), linkFormats[index], details->linkIds[index]);
	if (!openGameURL(browser, url, defaults))
		editMessage(window, url);
}

BOOL editNativeGameInfo(struct Window *parent, struct GameRecord *game, const struct SessionChoices *sessionChoices)
{
	if (!game)
	{
		editMessage(parent, gameLaunchMessage(GLMSG_ALERT_SELECTION_REQUIRED));
		return FALSE;
	}
	struct Library *checkbox = OpenLibrary("gadgets/checkbox.gadget", 47);
	struct GenreChoices choices = { 0 };
	if (!checkbox || !loadSessionGenreChoices(sessionChoices, &choices,
		game->genre, gameLaunchMessage(GLMSG_GAME_GENRE_UNSPECIFIED)))
	{
		editMessage(parent, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		if (checkbox)
			CloseLibrary(checkbox);
		return FALSE;
	}
	Class *checkboxClass = __CHECKBOX_GetClass(checkbox);
	struct GameInfoMetadata details = { 0 };
	readInfoForGame(game, &details);
	struct Library *browser = OpenLibrary("openurl.library", 4);
	BOOL lemon = browser && details.linkIds[0][0];
	BOOL hol = browser && details.linkIds[1][0];
	BOOL pouet = browser && details.linkIds[2][0];
	BOOL links = lemon || hol || pouet;

	char year[16], players[16], plays[16];
	formatText(year, sizeof(year), "%d", game->year);
	formatText(players, sizeof(players), "%d", game->players);
	formatText(plays, sizeof(plays), "%d", game->playCount);
	char display[GAME_TITLE_CAPACITY];
	const char *original = gameListTitle(game, display, sizeof(display));
	Object *title, *genre, *genreChoice, *favourite, *hidden;
	Object *layout = newNativeClassObject(LayoutBase, LAYOUT_Orientation, LAYOUT_ORIENT_VERT, LAYOUT_SpaceOuter, TRUE, LAYOUT_SpaceInner, TRUE,
		LAYOUT_AddChild, title = newNativeClassObject(StringBase,
			GA_TabCycle, TRUE, STRINGA_MaxChars, GAME_TITLE_CAPACITY, STRINGA_TextVal, original, End,
		CHILD_Label, newNativeLabel(gameLaunchMessage(GLMSG_GAME_EDIT_GAME_TITLE)),
		LAYOUT_AddChild, newNativeClassObject(LayoutBase,
			LAYOUT_AddChild, genre = newNativeClassObject(StringBase,
				GA_TabCycle, TRUE, STRINGA_MaxChars, GAME_GENRE_CAPACITY, STRINGA_TextVal,
				genreLabel(game->genre, ""), End,
			CHILD_Label, newNativeLabel(gameLaunchMessage(GLMSG_GAME_INFO_GENRE)),
			LAYOUT_AddChild, genreChoice = newNativeClassObject(ChooserBase,
				GA_ID, EDIT_GENRE, GA_RelVerify, TRUE, GA_TabCycle, TRUE,
				CHOOSER_PopUp, TRUE, CHOOSER_LabelArray, choices.labels, CHOOSER_MaxLabels, SHRT_MAX,
				CHOOSER_Selected, choices.selected, End,
			CHILD_WeightedWidth, 0,
		End,
		LAYOUT_AddChild, readOnlyField(year), CHILD_Label, newNativeLabel(gameLaunchMessage(GLMSG_GAME_INFO_YEAR)),
		LAYOUT_AddChild, readOnlyField(details.publisher), CHILD_Label, newNativeLabel(gameLaunchMessage(GLMSG_GAME_INFO_PUBLISHER)),
		LAYOUT_AddChild, readOnlyField(game->chipset), CHILD_Label, newNativeLabel(gameLaunchMessage(GLMSG_GAME_CHIPSET)),
		LAYOUT_AddChild, readOnlyField(players), CHILD_Label, newNativeLabel(gameLaunchMessage(GLMSG_GAME_INFO_PLAYERS)),
		LAYOUT_AddChild, readOnlyField(plays), CHILD_Label, newNativeLabel(gameLaunchMessage(GLMSG_GAME_INFO_PLAY_COUNT)),
		LAYOUT_AddChild, newNativeClassObject(LayoutBase,
			LAYOUT_AddChild, favourite = NewObject(checkboxClass, NULL,
				GA_Text, gameLaunchMessage(GLMSG_GAME_INFO_FAVOURITE), GA_TabCycle, TRUE, GA_RelVerify, TRUE,
				CHECKBOX_Checked, game->favourite != 0, End,
			LAYOUT_AddChild, hidden = NewObject(checkboxClass, NULL,
				GA_Text, gameLaunchMessage(GLMSG_GAME_INFO_HIDDEN), GA_TabCycle, TRUE, GA_RelVerify, TRUE,
				CHECKBOX_Checked, game->hidden != 0, End,
		End,
		links ? LAYOUT_AddChild : TAG_IGNORE, links ? (newNativeClassObject(LayoutBase,
			lemon ? LAYOUT_AddChild : TAG_IGNORE, lemon ? newNativeButton(linkNames[0], EDIT_LEMON) : NULL,
			hol ? LAYOUT_AddChild : TAG_IGNORE, hol ? newNativeButton(linkNames[1], EDIT_HOL) : NULL,
			pouet ? LAYOUT_AddChild : TAG_IGNORE, pouet ? newNativeButton(linkNames[2], EDIT_POUET) : NULL,
		End) : NULL,
		LAYOUT_AddChild, editorActions(GLMSG_GAME_EDIT_SAVE, GLMSG_GAME_EDIT_CANCEL),
	End;
	Object *window = editorWindow(parent, gameLaunchMessage(GLMSG_GAME_INFO_TITLE), 380, 206, layout);

	struct GameEditor editor = { 0 };
	BOOL saved = FALSE;
	if (openEditor(&editor, parent, window))
	{
		ULONG action;
		while ((action = nextEditorAction(&editor)) != EDIT_CANCEL)
		{
			if (action == EDIT_GENRE)
				pickGenre(editor.window, genreChoice, genre, &choices);
			else if (action >= EDIT_LEMON && action <= EDIT_POUET)
				followGameLink(editor.window, browser, &details, action);
			else if (action == EDIT_SAVE)
			{
				const char *name = stringValue(title);
				const char *category = stringValue(genre);
				if (!checkText(editor.window, name, category))
					continue;
				if (strcmp(name, original))
					strlcpy(game->customTitle, strcmp(name, game->title) ? name : "", sizeof(game->customTitle));
				strlcpy(game->genre, canonicalGenre(category), sizeof(game->genre));
				ULONG checked = 0;
				if (!GetAttr(CHECKBOX_Checked, favourite, &checked))
					checked = ((struct Gadget *)favourite)->Flags & GFLG_SELECTED;
				game->favourite = !!checked;
				checked = 0;
				if (!GetAttr(CHECKBOX_Checked, hidden, &checked))
					checked = ((struct Gadget *)hidden)->Flags & GFLG_SELECTED;
				game->hidden = !!checked;
				saved = TRUE;
				break;
			}
		}
	}
	closeEditor(&editor);
	if (browser)
		CloseLibrary(browser);
	CloseLibrary(checkbox);
	free(choices.labels);
	return saved;
}

static BOOL pickGameFile(struct Window *window, Object *field)
{
	struct FileRequester *request = AllocAslRequest(ASL_FileRequest, NULL);
	if (!request)
	{
		editMessage(window, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		return FALSE;
	}
	char drawer[GAME_PATH_CAPACITY];
	const char *filename = splitGamePath(stringValue(field), drawer);
	BOOL chosen = AslRequestTags(request,
		ASLFR_Window, window,
		ASLFR_TitleText, gameLaunchMessage(GLMSG_GAME_FILE_PICKER_TITLE),
		ASLFR_InitialDrawer, drawer[0] ? drawer : "PROGDIR:",
		ASLFR_InitialFile, filename,
		ASLFR_SleepWindow, TRUE,
		TAG_DONE);
	if (chosen)
	{
		chosen = request->fr_File[0] &&
			strlcpy(drawer, request->fr_Drawer, sizeof(drawer)) < sizeof(drawer) &&
			AddPart(drawer, request->fr_File, sizeof(drawer));
		if (chosen)
			SetGadgetAttrs((struct Gadget *)field, window, NULL, STRINGA_TextVal, drawer, TAG_DONE);
		else
			editMessage(window, gameLaunchMessage(GLMSG_GAME_FILE_ERROR_CHOOSE));
	}
	FreeAslRequest(request);
	return chosen;
}

static Object *browseRow(Object **path, const char *initial, struct PathBuffers *buffers,
	enum GameLaunchMessageId label)
{
	return newNativeClassObject(LayoutBase,
		LAYOUT_AddChild, *path = newNativeClassObject(StringBase,
			GA_ID, EDIT_PATH, GA_TabCycle, TRUE, GA_RelVerify, TRUE,
			STRINGA_Buffer, buffers->contents, STRINGA_WorkBuffer, buffers->work, STRINGA_UndoBuffer, buffers->undo,
			STRINGA_MaxChars, GAME_PATH_CAPACITY, STRINGA_TextVal, initial,
		End,
		CHILD_Label, newNativeLabel(gameLaunchMessage(label)),
		LAYOUT_AddChild, newNativeButton("...", EDIT_BROWSE), CHILD_WeightedWidth, 0,
	End;
}

static BOOL validateGamePath(struct Window *window, const char *value, char *resolved)
{
	if (!value[0] || !csvFieldIsSafe(value))
	{
		editMessage(window, gameLaunchMessage(GLMSG_GAME_FILE_ERROR_CHOOSE));
		return FALSE;
	}

	struct FileInfoBlock *info = AllocDosObject(DOS_FIB, NULL);
	if (!info)
	{
		editMessage(window, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		return FALSE;
	}
	BPTR lock = Lock(value, SHARED_LOCK);
	BOOL valid = lock && Examine(lock, info) && info->fib_DirEntryType < 0;
	if (valid)
	{
		/* Keep explicit volume and assign paths. Resolve relative paths before saving. */
		valid = strchr(value, ':') ? strlcpy(resolved, value, GAME_PATH_CAPACITY) < GAME_PATH_CAPACITY :
			NameFromLock(lock, resolved, GAME_PATH_CAPACITY);
		valid = valid && csvFieldIsSafe(resolved);
	}
	if (lock)
		UnLock(lock);
	FreeDosObject(DOS_FIB, info);
	if (!valid)
		editMessage(window, gameLaunchMessage(GLMSG_GAME_FILE_ERROR_VALIDATE));
	return valid;
}

struct TooltypeEditor
{
	Object *gadget;
	struct DiskObject *icon;
	char path[GAME_PATH_CAPACITY];
	char iconPath[GAME_PATH_CAPACITY];
};

static BOOL originalIconData(const char *tooltype)
{
	static const char marker[] = "*** DON'T EDIT";

	switch (tooltype[0])
	{
		case 'I':
			return tooltype[1] == 'M';
		case '*':
			return strncmp(tooltype, marker, sizeof(marker) - 1) == 0;
		default:
			return FALSE;
	}
}

static char *editableTooltypes(const struct DiskObject *icon)
{
	size_t size = 1;
	for (STRPTR *type = icon->do_ToolTypes; type && *type; type++)
		if (!originalIconData(*type))
			size += strlen(*type) + 1;
	char *text = malloc(size);
	if (!text)
		return NULL;
	char *end = text;
	for (STRPTR *type = icon->do_ToolTypes; type && *type; type++)
	{
		if (originalIconData(*type))
			continue;
		size_t length = strlen(*type);
		memcpy(end, *type, length);
		end += length;
		*end++ = '\n';
	}
	*end = '\0';
	return text;
}

static BOOL loadTooltypes(struct Window *window, struct TooltypeEditor *tooltypes, const char *path)
{
	if (!tooltypes->gadget || !strcmp(path, tooltypes->path))
		return TRUE;
	char iconPath[GAME_PATH_CAPACITY];
	size_t length = strlcpy(iconPath, path, sizeof(iconPath));
	if (length >= sizeof(iconPath))
		return FALSE;
	if (isSlaveFile(path))
		iconPath[length - (sizeof(".slave") - 1)] = '\0';
	struct DiskObject *icon = iconPath[0] ? GetDiskObject(iconPath) : NULL;
	char *text = icon ? editableTooltypes(icon) : NULL;
	if (icon && !text)
	{
		FreeDiskObject(icon);
		editMessage(window, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		return FALSE;
	}
	SetGadgetAttrs((struct Gadget *)tooltypes->gadget, window, NULL,
		GA_TEXTEDITOR_Contents, text ? text : "", GA_TEXTEDITOR_HasChanged, FALSE,
		GA_TEXTEDITOR_ReadOnly, icon == NULL, TAG_DONE);
	free(text);
	if (tooltypes->icon)
		FreeDiskObject(tooltypes->icon);
	tooltypes->icon = icon;
	strcpy(tooltypes->path, path);
	strcpy(tooltypes->iconPath, iconPath);
	return TRUE;
}

static BOOL tooltypesChanged(const struct TooltypeEditor *tooltypes)
{
	ULONG changed = FALSE;
	if (tooltypes->icon)
		GetAttr(GA_TEXTEDITOR_HasChanged, tooltypes->gadget, &changed);
	return changed != 0;
}

static BOOL saveTooltypes(struct Window *window, const struct TooltypeEditor *tooltypes)
{
	char *text = (char *)DoGadgetMethod((struct Gadget *)tooltypes->gadget, window, NULL,
		GM_TEXTEDITOR_ExportText, NULL);
	if (!text)
	{
		editMessage(window, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		return FALSE;
	}
	STRPTR *original = tooltypes->icon->do_ToolTypes;
	size_t size = 2;
	for (const char *ch = text; *ch; ch++)
		if (*ch == '\n' || *ch == '\r')
			size++;
	for (STRPTR *type = original; type && *type; type++)
		if (originalIconData(*type))
			size++;
	STRPTR *replacement = calloc(size, sizeof(*replacement));
	if (!replacement)
	{
		FreeVec(text);
		editMessage(window, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		return FALSE;
	}

	BOOL valid = TRUE;
	size_t count = 0;
	for (char *line = strtok(text, "\r\n"); line; line = strtok(NULL, "\r\n"))
	{
		if (originalIconData(line))
		{
			valid = FALSE;
			break;
		}
		replacement[count++] = line;
	}
	BOOL saved = FALSE;
	if (valid)
	{
		for (STRPTR *type = original; type && *type; type++)
			if (originalIconData(*type))
				replacement[count++] = *type;
		tooltypes->icon->do_ToolTypes = replacement;
		saved = PutIconTags(tooltypes->iconPath, tooltypes->icon, TAG_DONE);
		tooltypes->icon->do_ToolTypes = original;
	}
	free(replacement);
	FreeVec(text);
	if (!saved)
		editMessage(window, gameLaunchMessage(valid ? GLMSG_LAUNCH_OPTIONS_ERROR_SAVE_TOOLTYPES : GLMSG_LAUNCH_OPTIONS_RESERVED_TOOLTYPE));
	return saved;
}

BOOL editNativeGameProperties(struct Window *parent, struct GameRecord *game)
{
	if (!game)
	{
		editMessage(parent, gameLaunchMessage(GLMSG_ALERT_SELECTION_REQUIRED));
		return FALSE;
	}
	struct Library *library = OpenLibrary("gadgets/texteditor.gadget", 47);
	struct PathBuffers buffers = { 0 };
	struct TooltypeEditor tooltypes = { 0 };
	Object *path;
	Object *layout = newNativeClassObject(LayoutBase, LAYOUT_Orientation, LAYOUT_ORIENT_VERT, LAYOUT_SpaceOuter, TRUE, LAYOUT_SpaceInner, TRUE,
		LAYOUT_AddChild, readOnlyField(game->customTitle[0] ? game->customTitle : game->title),
		CHILD_Label, newNativeLabel(gameLaunchMessage(GLMSG_GAME_EDIT_GAME_TITLE)),
		LAYOUT_AddChild, browseRow(&path, game->path, &buffers, GLMSG_LAUNCH_OPTIONS_FILE),
		CHILD_WeightedHeight, 0,
		library ? LAYOUT_AddChild : TAG_IGNORE, library ? (tooltypes.gadget = NewObject(__TEXTEDITOR_GetClass(library), NULL,
			GA_TabCycle, TRUE, GA_TEXTEDITOR_WrapBorder, 0, GA_TEXTEDITOR_ReadOnly, TRUE,
		End) : NULL,
		library ? CHILD_Label : TAG_IGNORE, library ? (LabelObject, LABEL_Text, gameLaunchMessage(GLMSG_LAUNCH_OPTIONS_TOOLTYPES), End) : NULL,
		LAYOUT_AddChild, editorActions(GLMSG_GAME_EDIT_SAVE, GLMSG_GAME_EDIT_CANCEL), CHILD_WeightedHeight, 0,
	End;
	Object *window = editorWindow(parent, gameLaunchMessage(GLMSG_LAUNCH_OPTIONS_TITLE), 432, library ? 200 : 82, layout);
	struct GameEditor editor = { 0 };
	BOOL saved = FALSE;
	if (openEditor(&editor, parent, window) && loadTooltypes(editor.window, &tooltypes, game->path))
	{
		ULONG action;
		while ((action = nextEditorAction(&editor)) != EDIT_CANCEL)
		{
			if (action == EDIT_BROWSE || action == EDIT_PATH)
			{
				if (action == EDIT_PATH || pickGameFile(editor.window, path))
					loadTooltypes(editor.window, &tooltypes, stringValue(path));
			}
			else if (action == EDIT_SAVE)
			{
				const char *name = stringValue(path);
				char resolved[GAME_PATH_CAPACITY];
				if (!validateGamePath(editor.window, name, resolved))
					continue;
				BOOL changed = tooltypesChanged(&tooltypes);
				if (changed && strcmp(name, tooltypes.path))
				{
					if (loadTooltypes(editor.window, &tooltypes, name))
						editMessage(editor.window, gameLaunchMessage(GLMSG_LAUNCH_OPTIONS_TOOLTYPES_RELOADED));
					continue;
				}
				if (changed && !saveTooltypes(editor.window, &tooltypes))
					continue;
				saved = changed || strcmp(game->path, resolved) != 0;
				strcpy(game->path, resolved);
				break;
			}
		}
	}
	closeEditor(&editor);
	if (tooltypes.icon)
		FreeDiskObject(tooltypes.icon);
	if (library)
		CloseLibrary(library);
	return saved;
}

struct GameRecord *addNativeGame(struct Window *parent, const struct SessionChoices *sessionChoices)
{
	struct GenreChoices choices = { 0 };
	if (!loadSessionGenreChoices(sessionChoices, &choices, "",
		gameLaunchMessage(GLMSG_GAME_GENRE_UNSPECIFIED)))
	{
		editMessage(parent, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
		return NULL;
	}
	struct PathBuffers buffers = { 0 };
	Object *title, *genre, *path, *genreChoice;
	Object *layout = newNativeClassObject(LayoutBase, LAYOUT_Orientation, LAYOUT_ORIENT_VERT, LAYOUT_SpaceOuter, TRUE, LAYOUT_SpaceInner, TRUE,
		LAYOUT_AddChild, title = newNativeClassObject(StringBase,
			GA_TabCycle, TRUE, STRINGA_MaxChars, GAME_TITLE_CAPACITY, End,
		CHILD_Label, newNativeLabel(gameLaunchMessage(GLMSG_ADD_GAME_GAME_TITLE)),
		LAYOUT_AddChild, browseRow(&path, "", &buffers, GLMSG_ADD_GAME_FILE),
		LAYOUT_AddChild, newNativeClassObject(LayoutBase,
			LAYOUT_AddChild, genre = newNativeClassObject(StringBase,
				GA_TabCycle, TRUE, STRINGA_MaxChars, GAME_GENRE_CAPACITY, End,
			CHILD_Label, newNativeLabel(gameLaunchMessage(GLMSG_ADD_GAME_GENRE)),
			LAYOUT_AddChild, genreChoice = newNativeClassObject(ChooserBase,
				GA_ID, EDIT_GENRE, GA_RelVerify, TRUE, GA_TabCycle, TRUE,
				CHOOSER_PopUp, TRUE, CHOOSER_LabelArray, choices.labels, CHOOSER_MaxLabels, SHRT_MAX, End,
			CHILD_WeightedWidth, 0,
		End,
		LAYOUT_AddChild, editorActions(GLMSG_ADD_GAME_ADD, GLMSG_ADD_GAME_CANCEL),
	End;
	Object *window = editorWindow(parent, gameLaunchMessage(GLMSG_ADD_GAME_TITLE), 408, 100, layout);
	struct GameEditor editor = { 0 };
	struct GameRecord *added = NULL;
	if (openEditor(&editor, parent, window))
	{
		ULONG action;
		while ((action = nextEditorAction(&editor)) != EDIT_CANCEL)
		{
			if (action == EDIT_BROWSE)
				pickGameFile(editor.window, path);
			else if (action == EDIT_GENRE)
				pickGenre(editor.window, genreChoice, genre, &choices);
			else if (action == EDIT_SAVE)
			{
				const char *name = stringValue(title);
				const char *category = stringValue(genre);
				char resolved[GAME_PATH_CAPACITY];
				if (!name[0])
				{
					editMessage(editor.window, gameLaunchMessage(GLMSG_ADD_GAME_ERROR_TITLE));
					continue;
				}
				if (!checkText(editor.window, name, category) ||
				    !validateGamePath(editor.window, stringValue(path), resolved))
					continue;
				struct GameRecord *game = calloc(1, sizeof(*game));
				if (!game)
				{
					editMessage(editor.window, gameLaunchMessage(GLMSG_ALERT_RESOURCE_UNAVAILABLE));
					continue;
				}
				strlcpy(game->title, name, sizeof(game->title));
				strlcpy(game->genre, canonicalGenre(category), sizeof(game->genre));
				strcpy(game->path, resolved);
				gameLibraryAppend(&liveGameLibrary, game);
				added = game;
				break;
			}
		}
	}
	closeEditor(&editor);
	free(choices.labels);
	return added;
}
