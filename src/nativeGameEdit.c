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

#define iGame_NUMBERS
#include "iGame_strings.h"

#include "nativeGameEdit.h"
#include "gameMetadata.h"
#include "genresList.h"
#include "repository.h"
#include "slavesList.h"
#include "strfuncs.h"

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

struct GenreChoices
{
	const char **labels;
	ULONG selected;
	size_t count;
};

struct PathBuffers
{
	char contents[MAX_PATH_SIZE];
	char work[MAX_PATH_SIZE];
	char undo[MAX_PATH_SIZE];
};

static const char unknownGenre[] = "Unknown";
static const char *const linkNames[] = { "Lemon Amiga", "Hall of Light", "Pou\xebt" };
static const char *const linkFormats[] = { DEFAULT_LEMONAMIGA_URL, DEFAULT_HOL_URL, DEFAULT_POUET_URL };

/* URL_OpenA is OpenURL's first public entry, with URL in A0 and tags in A1. */
static ULONG openGameURL(__reg("a6") struct Library *, __reg("a0") const char *,
	__reg("a1") struct TagItem *) = "\tjsr\t-30(a6)";

static void editMessage(struct Window *window, const char *message)
{
	struct EasyStruct request = {
		.es_StructSize = sizeof(request), .es_Title = "iGame",
		.es_TextFormat = "%s", .es_GadgetFormat = (STRPTR)GetMBString(MSG_BT_AboutOK)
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
		editMessage(parent, GetMBString(MSG_NotEnoughMemory));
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
#define EditorWindow(title, width, height) \
	WindowObject, WA_Title, title, WA_InnerWidth, width, WA_InnerHeight, height, \
		WA_Activate, TRUE, WA_DragBar, TRUE, WA_CloseGadget, TRUE, \
		WA_AutoAdjust, TRUE, WA_CustomScreen, parent->WScreen, \
		WA_IDCMP, IDCMP_CLOSEWINDOW | IDCMP_GADGETUP | IDCMP_RAWKEY, \
		WINDOW_RefWindow, parent, WINDOW_Position, WPOS_CENTERWINDOW, \
		WINDOW_Layout, VLayoutObject, LAYOUT_SpaceOuter, TRUE, LAYOUT_SpaceInner, TRUE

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

static Object *readOnlyField(const char *value)
{
	return StringObject, GA_ReadOnly, TRUE, STRINGA_TextVal, value, End;
}

static const char *stringValue(Object *gadget)
{
	ULONG value = 0;
	GetAttr(STRINGA_TextVal, gadget, &value);
	return value ? (const char *)value : "";
}

static BOOL csvFieldIsSafe(const char *value)
{
	/* The legacy CSV reader treats an embedded quote followed by ';' as a field boundary. */
	return !strpbrk(value, "\r\n") && !strstr(value, "\";");
}

static BOOL checkText(struct Window *window, const char *title, const char *genre)
{
	if (!csvFieldIsSafe(title) || !csvFieldIsSafe(genre))
	{
		editMessage(window, GetMBString(MSG_InvalidCSVField));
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

static BOOL loadGenreChoices(struct GenreChoices *choices, const char *current)
{
	size_t count = 2;
	for (const genresList *genre = getGenresListHead(); genre; genre = genre->next)
		count++;
	choices->labels = calloc(count, sizeof(*choices->labels));
	if (!choices->labels)
		return FALSE;

	size_t index = 1;
	choices->labels[0] = unknownGenre;
	for (const genresList *genre = getGenresListHead(); genre; genre = genre->next)
	{
		if (!strcmp(genre->title, unknownGenre))
			continue;
		if (!strcmp(genre->title, current))
			choices->selected = index;
		choices->labels[index++] = genre->title;
	}
	choices->count = index;
	return TRUE;
}

static void pickGenre(struct Window *window, Object *chooser, Object *field, const struct GenreChoices *choices)
{
	ULONG selected = 0;
	if (GetAttr(CHOOSER_Selected, chooser, &selected) && selected < choices->count)
		SetGadgetAttrs((struct Gadget *)field, window, NULL, STRINGA_TextVal, choices->labels[selected], TAG_DONE);
}

static void readInfoForGame(const slavesList *game, struct GameInfoMetadata *details)
{
	char path[MAX_PATH_SIZE];
	splitGamePath(game->path, path);
	if (AddPart(path, DEFAULT_IGAMEDATA_FILE, sizeof(path)))
		readGameInfoMetadata(path, details);
}

static void followGameLink(struct Window *window, struct Library *browser, const struct GameInfoMetadata *details, ULONG action)
{
	size_t index = action - EDIT_LEMON;
	char url[128];
	struct TagItem defaults[] = { { TAG_DONE, 0 } };
	snprintf(url, sizeof(url), linkFormats[index], details->linkIds[index]);
	if (!openGameURL(browser, url, defaults))
		editMessage(window, url);
}

BOOL editNativeGameInfo(struct Window *parent, slavesList *game)
{
	if (!game)
	{
		editMessage(parent, GetMBString(MSG_SelectGameFromList));
		return FALSE;
	}
	struct Library *checkbox = OpenLibrary("gadgets/checkbox.gadget", 47);
	struct GenreChoices choices = { 0 };
	if (!checkbox || !loadGenreChoices(&choices, game->genre))
	{
		editMessage(parent, GetMBString(MSG_NotEnoughMemory));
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
	snprintf(year, sizeof(year), "%d", game->year);
	snprintf(players, sizeof(players), "%d", game->players);
	snprintf(plays, sizeof(plays), "%d", game->times_played);
	char display[MAX_SLAVE_TITLE_SIZE];
	const char *original = game->user_title[0] ? game->user_title : game->title;
	if (!game->user_title[0] && game->instance > 0)
	{
		snprintf(display, sizeof(display), "%s [%d]", game->title, game->instance);
		original = display;
	}
	Object *title, *genre, *genreChoice, *favourite, *hidden;
	Object *window = EditorWindow(GetMBString(MSG_WI_Information), 380, 206),
		LAYOUT_AddChild, title = StringObject,
			GA_TabCycle, TRUE, STRINGA_MaxChars, MAX_SLAVE_TITLE_SIZE, STRINGA_TextVal, original, End,
		Label(GetMBString(MSG_STR_PropertiesGameTitleTitle)),
		LAYOUT_AddChild, HLayoutObject,
			LAYOUT_AddChild, genre = StringObject,
				GA_TabCycle, TRUE, STRINGA_MaxChars, MAX_GENRE_NAME_SIZE, STRINGA_TextVal, game->genre, End,
			Label(GetMBString(MSG_LA_PropertiesGenre)),
			LAYOUT_AddChild, genreChoice = ChooserObject,
				GA_ID, EDIT_GENRE, GA_RelVerify, TRUE, GA_TabCycle, TRUE,
				CHOOSER_PopUp, TRUE, CHOOSER_LabelArray, choices.labels, CHOOSER_MaxLabels, SHRT_MAX,
				CHOOSER_Selected, choices.selected, End,
			CHILD_WeightedWidth, 0,
		End,
		LAYOUT_AddChild, readOnlyField(year), Label(GetMBString(MSG_LA_ReleaseYear)),
		LAYOUT_AddChild, readOnlyField(details.publisher), Label(GetMBString(MSG_LA_ReleasedBy)),
		LAYOUT_AddChild, readOnlyField(game->chipset), Label(GetMBString(MSG_LA_Chipset)),
		LAYOUT_AddChild, readOnlyField(players), Label(GetMBString(MSG_LA_NoOfPlayers)),
		LAYOUT_AddChild, readOnlyField(plays), Label(GetMBString(MSG_LA_TimesPlayed)),
		LAYOUT_AddChild, HLayoutObject,
			LAYOUT_AddChild, favourite = NewObject(checkboxClass, NULL,
				GA_Text, GetMBString(MSG_LA_Favourite), GA_TabCycle, TRUE, GA_RelVerify, TRUE,
				CHECKBOX_Checked, game->favourite != 0, End,
			LAYOUT_AddChild, hidden = NewObject(checkboxClass, NULL,
				GA_Text, GetMBString(MSG_LA_Hidden), GA_TabCycle, TRUE, GA_RelVerify, TRUE,
				CHECKBOX_Checked, game->hidden != 0, End,
		End,
		links ? LAYOUT_AddChild : TAG_IGNORE, links ? (HLayoutObject,
			lemon ? LAYOUT_AddChild : TAG_IGNORE, lemon ? Button(linkNames[0], EDIT_LEMON) : NULL,
			hol ? LAYOUT_AddChild : TAG_IGNORE, hol ? Button(linkNames[1], EDIT_HOL) : NULL,
			pouet ? LAYOUT_AddChild : TAG_IGNORE, pouet ? Button(linkNames[2], EDIT_POUET) : NULL,
		End) : NULL,
		LAYOUT_AddChild, HLayoutObject,
			LAYOUT_AddChild, Button(GetMBString(MSG_BT_PropertiesOK), EDIT_SAVE),
			LAYOUT_AddChild, Button(GetMBString(MSG_BT_PropertiesCancel), EDIT_CANCEL),
		End,
	End, End;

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
					strlcpy(game->user_title, strcmp(name, game->title) ? name : "", sizeof(game->user_title));
				strlcpy(game->genre, category[0] ? category : unknownGenre, sizeof(game->genre));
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
		editMessage(window, GetMBString(MSG_NotEnoughMemory));
		return FALSE;
	}
	char drawer[MAX_PATH_SIZE];
	const char *filename = splitGamePath(stringValue(field), drawer);
	BOOL chosen = AslRequestTags(request,
		ASLFR_Window, window,
		ASLFR_TitleText, GetMBString(MSG_ItemExecutableOrSlave),
		ASLFR_InitialDrawer, drawer[0] ? drawer : PROGDIR,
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
			editMessage(window, GetMBString(MSG_NoExecutableSpecified));
	}
	FreeAslRequest(request);
	return chosen;
}

static Object *pathField(const char *initial, struct PathBuffers *buffers)
{
	return StringObject,
		GA_ID, EDIT_PATH, GA_TabCycle, TRUE, GA_RelVerify, TRUE,
		STRINGA_Buffer, buffers->contents, STRINGA_WorkBuffer, buffers->work, STRINGA_UndoBuffer, buffers->undo,
		STRINGA_MaxChars, MAX_PATH_SIZE, STRINGA_TextVal, initial,
	End;
}

static BOOL validateGamePath(struct Window *window, const char *value, char *resolved)
{
	if (!value[0] || !csvFieldIsSafe(value))
	{
		editMessage(window, GetMBString(MSG_NoExecutableSpecified));
		return FALSE;
	}

	struct FileInfoBlock *info = AllocDosObject(DOS_FIB, NULL);
	if (!info)
	{
		editMessage(window, GetMBString(MSG_NotEnoughMemory));
		return FALSE;
	}
	BPTR lock = Lock(value, SHARED_LOCK);
	BOOL valid = lock && Examine(lock, info) && info->fib_DirEntryType < 0;
	if (valid)
	{
		/* Keep explicit volume and assign paths. Resolve relative paths before saving. */
		valid = strchr(value, ':') ? strlcpy(resolved, value, MAX_PATH_SIZE) < MAX_PATH_SIZE :
			NameFromLock(lock, resolved, MAX_PATH_SIZE);
		valid = valid && csvFieldIsSafe(resolved);
	}
	if (lock)
		UnLock(lock);
	FreeDosObject(DOS_FIB, info);
	if (!valid)
		editMessage(window, GetMBString(MSG_slavePathDoesntExist));
	return valid;
}

struct TooltypeEditor
{
	Object *gadget;
	struct DiskObject *icon;
	char path[MAX_PATH_SIZE];
	char iconPath[MAX_PATH_SIZE];
};

static BOOL originalIconData(const char *tooltype)
{
	/* Expose the editable tooltypes and preserve legacy NewIcon picture data. */
	return !strncmp(tooltype, "*** DON'T EDIT", 14) || !strncmp(tooltype, "IM", 2);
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
	char iconPath[MAX_PATH_SIZE];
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
		editMessage(window, GetMBString(MSG_NotEnoughMemory));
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
		editMessage(window, GetMBString(MSG_NotEnoughMemory));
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
		editMessage(window, GetMBString(MSG_NotEnoughMemory));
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
		editMessage(window, GetMBString(valid ? MSG_ICONPICTURESTORE_FAILED : MSG_BadTooltype));
	return saved;
}

BOOL editNativeGameProperties(struct Window *parent, slavesList *game)
{
	if (!game)
	{
		editMessage(parent, GetMBString(MSG_SelectGameFromList));
		return FALSE;
	}
	struct Library *library = OpenLibrary("gadgets/texteditor.gadget", 47);
	struct PathBuffers buffers = { 0 };
	struct TooltypeEditor tooltypes = { 0 };
	Object *path;
	Object *window = EditorWindow(GetMBString(MSG_WI_Properties), 432, library ? 200 : 82),
		LAYOUT_AddChild, readOnlyField(game->user_title[0] ? game->user_title : game->title),
		Label(GetMBString(MSG_STR_PropertiesGameTitleTitle)),
		LAYOUT_AddChild, HLayoutObject,
			LAYOUT_AddChild, path = pathField(game->path, &buffers),
			Label(GetMBString(MSG_LA_PropertiesSlavePath)),
			LAYOUT_AddChild, Button("...", EDIT_BROWSE), CHILD_WeightedWidth, 0,
		End, CHILD_WeightedHeight, 0,
		library ? LAYOUT_AddChild : TAG_IGNORE, library ? (tooltypes.gadget = NewObject(__TEXTEDITOR_GetClass(library), NULL,
			GA_TabCycle, TRUE, GA_TEXTEDITOR_WrapBorder, 0, GA_TEXTEDITOR_ReadOnly, TRUE,
		End) : NULL,
		library ? CHILD_Label : TAG_IGNORE, library ? (LabelObject, LABEL_Text, GetMBString(MSG_TX_PropertiesTooltypesTitle), End) : NULL,
		LAYOUT_AddChild, HLayoutObject,
			LAYOUT_AddChild, Button(GetMBString(MSG_BT_PropertiesOK), EDIT_SAVE),
			LAYOUT_AddChild, Button(GetMBString(MSG_BT_PropertiesCancel), EDIT_CANCEL),
		End, CHILD_WeightedHeight, 0,
	End, End;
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
				char resolved[MAX_PATH_SIZE];
				if (!validateGamePath(editor.window, name, resolved))
					continue;
				BOOL changed = tooltypesChanged(&tooltypes);
				if (changed && strcmp(name, tooltypes.path))
				{
					if (loadTooltypes(editor.window, &tooltypes, name))
						editMessage(editor.window, GetMBString(MSG_TooltypesReloaded));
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

slavesList *addNativeGame(struct Window *parent)
{
	struct GenreChoices choices = { 0 };
	if (!loadGenreChoices(&choices, unknownGenre))
	{
		editMessage(parent, GetMBString(MSG_NotEnoughMemory));
		return NULL;
	}
	struct PathBuffers buffers = { 0 };
	Object *title, *genre, *path, *genreChoice;
	Object *window = EditorWindow(GetMBString(MSG_WI_AddNonWHDLoad), 408, 100),
		LAYOUT_AddChild, title = StringObject,
			GA_TabCycle, TRUE, STRINGA_MaxChars, MAX_SLAVE_TITLE_SIZE, End,
		Label(GetMBString(MSG_LA_AddGameTitle)),
		LAYOUT_AddChild, HLayoutObject,
			LAYOUT_AddChild, path = pathField("", &buffers), Label(GetMBString(MSG_LA_AddGamePath)),
			LAYOUT_AddChild, Button("...", EDIT_BROWSE), CHILD_WeightedWidth, 0,
		End,
		LAYOUT_AddChild, HLayoutObject,
			LAYOUT_AddChild, genre = StringObject,
				GA_TabCycle, TRUE, STRINGA_MaxChars, MAX_GENRE_NAME_SIZE, STRINGA_TextVal, unknownGenre, End,
			Label(GetMBString(MSG_LA_AddGameGenre)),
			LAYOUT_AddChild, genreChoice = ChooserObject,
				GA_ID, EDIT_GENRE, GA_RelVerify, TRUE, GA_TabCycle, TRUE,
				CHOOSER_PopUp, TRUE, CHOOSER_LabelArray, choices.labels, CHOOSER_MaxLabels, SHRT_MAX, End,
			CHILD_WeightedWidth, 0,
		End,
		LAYOUT_AddChild, HLayoutObject,
			LAYOUT_AddChild, Button(GetMBString(MSG_BT_AddGameOK), EDIT_SAVE),
			LAYOUT_AddChild, Button(GetMBString(MSG_BT_AddGameCancel), EDIT_CANCEL),
		End,
	End, End;
	struct GameEditor editor = { 0 };
	slavesList *added = NULL;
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
				char resolved[MAX_PATH_SIZE];
				if (!name[0])
				{
					editMessage(editor.window, GetMBString(MSG_NoTitleSpecified));
					continue;
				}
				if (!checkText(editor.window, name, category) ||
				    !validateGamePath(editor.window, stringValue(path), resolved))
					continue;
				slavesList *game = calloc(1, sizeof(*game));
				if (!game)
				{
					editMessage(editor.window, GetMBString(MSG_NotEnoughMemory));
					continue;
				}
				strlcpy(game->title, name, sizeof(game->title));
				strlcpy(game->genre, category[0] ? category : unknownGenre, sizeof(game->genre));
				strcpy(game->path, resolved);
				game->exists = 1;
				slavesListAddTail(game);
				added = game;
				break;
			}
		}
	}
	closeEditor(&editor);
	free(choices.labels);
	return added;
}
