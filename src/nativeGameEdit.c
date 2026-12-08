#include "formatText.h"

/* ReAction editors for game information, file properties and manual entries. */

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <clib/alib_protos.h>
#include <gadgets/button.h>
#include <libraries/keymap.h>
#include <proto/button.h>
#include <proto/chooser.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>
#include <proto/intuition.h>
#include <proto/layout.h>
#include <proto/listbrowser.h>
#include <proto/string.h>
#include <proto/window.h>
#define __NOLIBBASE__
#include <proto/checkbox.h>
#include <proto/texteditor.h>
#undef __NOLIBBASE__
#include <reaction/reaction_macros.h>

#include "libraryVectors.h"
#include "nativeControls.h"
#include "nativeLocale.h"

#include "gameList.h"
#include "libraryCodec.h"
#include "nativeGameEdit.h"
#include "repository.h"
#include "savedListFile.h"
#include "sessionChoices.h"
#include "libraryGames.h"
#include "productIdentity.h"
#include "strfuncs.h"
#undef SetGadgetAttrs

enum {
	EDIT_SAVE = 1, EDIT_CANCEL, EDIT_BROWSE, EDIT_PATH, EDIT_GENRE,
	EDIT_TITLE, EDIT_INFO_GENRE, EDIT_PUBLISHER, EDIT_YEAR, EDIT_PLAYERS, EDIT_CHIPSET,
	EDIT_GENRE_LIST, EDIT_DEVELOPER,
	EDIT_GENRE_TEXT = EDIT_INFO_GENRE
};

enum { MAX_MANUAL_PLAYERS = 12 };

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

static void editMessage(struct Window *window, enum CatalogMessageId message)
{
	showNativeMessage(window, APP_DISPLAY_NAME, catalogMessage(GLMSG_ACKNOWLEDGE_OK), catalogMessage(message));
}

static BOOL openEditor(struct GameEditor *editor, struct Window *parent, Object *object)
{
	editor->object = object;
	editor->parent = parent;
	if (!object || !(editor->window = RA_OpenWindow(object)))
	{
		editMessage(parent, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
		return FALSE;
	}
	editor->signals = nativeAttribute(object, WINDOW_SigMask, 0);
	InitRequester(&editor->parentLock);
	editor->parentLocked = Request(&editor->parentLock, parent);
	return TRUE;
}

static void closeEditor(struct GameEditor *editor)
{
	disposeNativeObject(editor->object);
	if (editor->parentLocked)
		EndRequest(&editor->parentLock, editor->parent);
	if (editor->parent)
		ActivateWindow(editor->parent);
}

static ULONG nextEditorAction(struct GameEditor *editor)
{
	return nextNativeDialogAction(editor->object, editor->signals, EDIT_CANCEL, SIGBREAKF_CTRL_C);
}

static Object *editorActions(enum CatalogMessageId save, enum CatalogMessageId cancel)
{
	return newNativeClassObject(LayoutBase, LAYOUT_EvenSize, TRUE,
		LAYOUT_AddChild, newCatalogButton(save, EDIT_SAVE),
		LAYOUT_AddChild, newCatalogButton(cancel, EDIT_CANCEL),
	End;
}

/* Keep the label column aligned across the form, including unlabelled rows. */
enum { EDITOR_EMPTY_LABEL = USHRT_MAX };
/* Field objects are created for each dialog. The corresponding captions are constant. */
static Object *editorForm(const UWORD *labels, Object *const *fields, size_t count)
{
	struct TagItem tags[4 * count + 1], *tag = tags;
	for (size_t i = 0; i < count; i++)
	{
		UWORD label = labels[i];
		*tag++ = (struct TagItem){ LAYOUT_AddChild, (ULONG)fields[i] };
		*tag++ = (struct TagItem){ CHILD_WeightedHeight, 0 };
		*tag++ = (struct TagItem){ CHILD_Label, label == EDITOR_EMPTY_LABEL ? (ULONG)LCLABEL_NOLABEL :
			label ? (ULONG)newCatalogLabel(label) : 0 };
		if (label == GLMSG_GAME_INFO_PLAY_COUNT)
			*tag++ = (struct TagItem){ CHILD_MinWidth, 24 };
	}
	*tag = (struct TagItem){ TAG_DONE, 0 };
	return newNativeOuterLayout(0, TAG_MORE, tags, TAG_DONE);
}

/* The widest caption sets the column width. Long values clip within the row. */
#define EditorValue(value, label) \
	LAYOUT_AddChild, newTextLine(value, NATIVE_TEXT_LEFT), CHILD_Label, newCatalogLabel(label), \
	CHILD_MinWidth, 24, CHILD_WeightedHeight, 0

static Object *editorField(const char *value, ULONG capacity, ULONG id)
{
	return newNativeClassObject(StringBase,
		GA_ID, id, GA_TabCycle, TRUE, STRINGA_MaxChars, capacity, STRINGA_TextVal, value, End;
}

static Object *editorChooser(ULONG id, const char **labels, ULONG selected)
{
	return newNativeClassObject(ChooserBase,
		GA_ID, id, GA_RelVerify, TRUE, GA_TabCycle, TRUE,
		CHOOSER_PopUp, TRUE, CHOOSER_AutoFit, TRUE,
		CHOOSER_LabelArray, labels, CHOOSER_MaxLabels, SHRT_MAX,
		CHOOSER_Selected, selected, End;
}

static Object *genreRow(Object **field, Object **chooser)
{
	return newNativeClassObject(LayoutBase,
		LAYOUT_AddChild, *field = editorField("", GAME_GENRE_CAPACITY, EDIT_GENRE_TEXT),
		LAYOUT_AddChild, *chooser = newNativeClassObject(ButtonBase,
			GA_ID, EDIT_GENRE, GA_RelVerify, TRUE, GA_TabCycle, TRUE,
			BUTTON_AutoButton, BAG_POPUP, End,
		CHILD_WeightedWidth, 0,
	End;
}

static BOOL checkText(struct Window *window, const char *first, const char *second)
{
	if (!csvFieldIsSafe(first) || !csvFieldIsSafe(second))
	{
		editMessage(window, GLMSG_GAME_EDIT_ERROR_TITLE_OR_GENRE);
		return FALSE;
	}
	return TRUE;
}

static ULONG chooserSelection(Object *chooser, size_t count, ULONG original)
{
	ULONG selected;
	return chooser && GetAttr(CHOOSER_Selected, chooser, &selected) && selected < count ? selected : original;
}

static BOOL chooseEditorGenre(struct Window *parent, struct GenreChoices *choices)
{
	struct List rows;
	NewList(&rows);
	for (size_t i = 0; i < choices->count; i++)
	{
		struct Node *row = AllocListBrowserNode(1, LBNA_Column, 0,
			LBNCA_Text, choices->labels[i], TAG_DONE);
		if (!row)
		{
			FreeListBrowserList(&rows);
			editMessage(parent, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
			return FALSE;
		}
		AddTail(&rows, row);
	}

	Object *browser = newNativeDialogList(EDIT_GENRE_LIST, &rows, choices->selected, TRUE);
	Object *actions = editorActions(GLMSG_ACKNOWLEDGE_OK, GLMSG_GAME_EDIT_CANCEL);
	Object *layout = browser && actions ? newNativeOuterLayout(0,
		LAYOUT_AddChild, browser, CHILD_NoDispose, TRUE,
		LAYOUT_AddChild, actions, CHILD_NoDispose, TRUE, CHILD_WeightedHeight, 0,
	End : NULL;
	Object *window = newNativeDialog(parent, catalogMessage(GLMSG_LIBRARY_GENRE_HEADING), 360, 154, layout, FALSE);
	struct GameEditor picker = { 0 };
	BOOL accepted = FALSE;
	if (openEditor(&picker, parent, window))
	{
		ULONG action;
		while ((action = nextEditorAction(&picker)) != EDIT_CANCEL)
		{
			ULONG selected;
			if (!GetAttr(LISTBROWSER_Selected, browser, &selected) || selected >= choices->count)
				continue;
			if (action == EDIT_SAVE || action == (WMHI_RAWKEY | RAWKEY_RETURN) ||
			    action == (WMHI_RAWKEY | RAWKEY_ENTER))
			{
				choices->selected = selected;
				accepted = TRUE;
				break;
			}
			ULONG next = selected;
			if (action == (WMHI_RAWKEY | RAWKEY_HOME))
				next = 0;
			else if (action == (WMHI_RAWKEY | RAWKEY_END))
				next = choices->count - 1;
			else if (action == (WMHI_RAWKEY | RAWKEY_CRSRUP) && selected)
				next--;
			else if (action == (WMHI_RAWKEY | RAWKEY_CRSRDOWN) && selected + 1 < choices->count)
				next++;
			if (next != selected)
				SetGadgetAttrs((struct Gadget *)browser, picker.window, NULL,
					LISTBROWSER_Selected, next, LISTBROWSER_MakeVisible, next, TAG_DONE);
		}
	}
	closeEditor(&picker);
	disposeNativeObject(browser);
	disposeNativeObject(actions);
	FreeListBrowserList(&rows);
	return accepted;
}

BOOL editNativeGameInfo(struct Window *parent, struct GameRecord *game,
	const struct SessionChoices *sessionChoices, struct SavedListSession *session)
{
	if (!game)
	{
		editMessage(parent, GLMSG_ALERT_SELECTION_REQUIRED);
		return FALSE;
	}
	struct Library *checkbox = OpenLibrary("gadgets/checkbox.gadget", 47);
	struct GenreChoices choices = { 0 };
	const char *unset = catalogMessage(GLMSG_GAME_GENRE_UNSPECIFIED);
	if (!checkbox || !loadGameInfoGenreChoices(&choices, game->genre, unset))
	{
		editMessage(parent, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
		closeNativeLibrary(checkbox);
		return FALSE;
	}
	char year[16] = "", legacyPlayers[16], plays[16];
	if (game->year)
		formatText(year, sizeof(year), "%ld", (long)game->year);

	const char *playerLabels[] = {
		unset, "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", NULL, NULL
	};
	ULONG playerIndex = 0;
	if (game->players >= 1 && game->players <= MAX_MANUAL_PLAYERS)
		playerIndex = (ULONG)game->players;
	else if (game->players)
	{
		formatText(legacyPlayers, sizeof(legacyPlayers), "%ld", (long)game->players);
		playerIndex = MAX_MANUAL_PLAYERS + 1;
		playerLabels[playerIndex] = legacyPlayers;
	}

	char chipsetCaption[CHOICE_CAPTION_SIZE];
	const char *chipsetLabels[] = {
		sessionAllChoiceLabel(&sessionChoices->chipsets, unset, game->chipset, chipsetCaption),
		"OCS", "ECS", "AGA", NULL, NULL
	};
	ULONG chipsetIndex = 0;
	if (game->chipset[0])
	{
		chipsetIndex = 1;
		while (chipsetLabels[chipsetIndex] && strcmp(chipsetLabels[chipsetIndex], game->chipset))
			chipsetIndex++;
		if (!chipsetLabels[chipsetIndex])
			chipsetLabels[chipsetIndex] = game->chipset;
	}
	size_t playerCount = MAX_MANUAL_PLAYERS + 1 + (playerLabels[MAX_MANUAL_PLAYERS + 1] != NULL);
	size_t chipsetCount = 4 + (chipsetLabels[4] != NULL);

	formatText(plays, sizeof(plays), "%ld", (long)game->playCount);
	char display[GAME_TITLE_CAPACITY];
	const char *original = gameListTitle(game, display, sizeof(display));
	Object *title = editorField(original, GAME_TITLE_CAPACITY, EDIT_TITLE);
	Object *genreChoice = newNativeClassObject(ButtonBase,
		GA_ID, EDIT_INFO_GENRE, GA_RelVerify, TRUE, GA_TabCycle, TRUE,
		GA_Text, choices.labels[choices.selected], GA_Underscore, 0, BUTTON_Justification, BCJ_LEFT, End;
	const struct GameMetadata *metadata = game->metadata;
	const char *oldPublisher = metadataPublisher(metadata), *oldDeveloper = metadataDeveloper(metadata);
	Object *publisher = editorField(oldPublisher, GAME_PUBLISHER_CAPACITY, EDIT_PUBLISHER);
	Object *developer = editorField(oldDeveloper, GAME_DEVELOPER_CAPACITY, EDIT_DEVELOPER);
	Object *yearField = editorField(year, sizeof(year), EDIT_YEAR);
	Object *playersField = editorChooser(EDIT_PLAYERS, playerLabels, playerIndex);
	Object *chipset = editorChooser(EDIT_CHIPSET, chipsetLabels, chipsetIndex);
	Object *favourite, *hidden;
	Object *options = newNativeClassObject(LayoutBase,
		LAYOUT_AddChild, favourite = newNativeCheckBox(checkbox, GLMSG_GAME_INFO_FAVOURITE, game->favourite != 0),
		CHILD_WeightedWidth, 0,
		LAYOUT_AddChild, hidden = newNativeCheckBox(checkbox, GLMSG_GAME_INFO_HIDDEN, game->hidden != 0),
		CHILD_WeightedWidth, 0,
	End;
	static const UWORD labels[] = {
		GLMSG_GAME_INFO_TITLE_LABEL, GLMSG_GAME_INFO_GENRE, GLMSG_GAME_INFO_PUBLISHER,
		GLMSG_GAME_INFO_DEVELOPER, GLMSG_GAME_INFO_YEAR, GLMSG_GAME_INFO_PLAYERS,
		GLMSG_GAME_CHIPSET, EDITOR_EMPTY_LABEL, GLMSG_GAME_INFO_PLAY_COUNT, 0
	};
	Object *fields[] = { title, genreChoice, publisher, developer, yearField, playersField, chipset,
		options, newTextLine(plays, NATIVE_TEXT_LEFT), editorActions(GLMSG_GAME_EDIT_SAVE, GLMSG_GAME_EDIT_CANCEL) };
	_Static_assert(sizeof(labels) / sizeof(*labels) == sizeof(fields) / sizeof(*fields), "Game Information fields");
	Object *layout = editorForm(labels, fields, sizeof(fields) / sizeof(*fields));
	Object *window = newNativeDialog(parent, catalogMessage(GLMSG_GAME_INFO_TITLE), 380, 180, layout, FALSE);

	struct GameEditor editor = { 0 };
	BOOL saved = FALSE;
	if (openEditor(&editor, parent, window))
	{
		ULONG action;
		while ((action = nextEditorAction(&editor)) != EDIT_CANCEL)
		{
			if (action == EDIT_INFO_GENRE)
			{
				if (chooseEditorGenre(editor.window, &choices))
					setNativeAttribute(genreChoice, editor.window, GA_Text, (ULONG)choices.labels[choices.selected]);
			}
			else if (action == EDIT_SAVE)
			{
				const char *name = nativeStringValue(title);
				const char *category = sessionGenreEditText(&choices, choices.selected);
				const char *company = nativeStringValue(publisher);
				const char *studio = nativeStringValue(developer);
				ULONG platformIndex = chooserSelection(chipset, chipsetCount, chipsetIndex);
				const char *platform = platformIndex ? chipsetLabels[platformIndex] : "";
				const char *newYear = nativeStringValue(yearField);
				if (!checkText(editor.window, name, category) || !checkText(editor.window, company, studio) ||
				    !checkText(editor.window, platform, ""))
					continue;
				struct GameRecord draft = *game;
				if (strcmp(newYear, year) && !parseGameNumber(newYear, &draft.year))
				{
					editMessage(editor.window, GLMSG_GAME_INFO_ERROR_NUMBER);
					continue;
				}
				copyText(draft.genre, canonicalGenre(category), sizeof(draft.genre));
				copyText(draft.chipset, platform, sizeof(draft.chipset));
				ULONG countIndex = chooserSelection(playersField, playerCount, playerIndex);
				if (countIndex <= MAX_MANUAL_PLAYERS)
					draft.players = (int)countIndex;
				draft.favourite = nativeChecked(favourite);
				draft.hidden = nativeChecked(hidden);
				unsigned char cleared = stageGameInfoEdit(&draft, game, metadata, original, name, company, studio);
				draft.metadata = copyGameMetadata(company, studio, cleared);
				if ((*company || *studio || cleared) && !draft.metadata)
				{
					editMessage(editor.window, GLMSG_LIBRARY_ERROR_SAVE);
					continue;
				}
				enum SavedListSaveResult result = saveEditedGameList(session, game, &draft);
				if (result != SAVED_LIST_SAVED && result != SAVED_LIST_SAVED_CLEANUP_FAILED)
				{
					free(draft.metadata);
					editMessage(editor.window, result == SAVED_LIST_SAVE_FAILED ?
						GLMSG_LIBRARY_ERROR_SAVE : GLMSG_LIBRARY_ERROR_PROTECTED);
					continue;
				}
				free(game->metadata);
				*game = draft;
				if (result == SAVED_LIST_SAVED_CLEANUP_FAILED)
					editMessage(editor.window, GLMSG_LIBRARY_ERROR_SAVE_CLEANUP);
				saved = TRUE;
				break;
			}
		}
	}
	closeEditor(&editor);
	CloseLibrary(checkbox);
	freeGenreChoices(&choices);
	return saved;
}

static BOOL pickGameFile(struct Window *window, Object *field)
{
	char path[GAME_PATH_CAPACITY];
	enum NativeFilePickResult result = pickNativeFile(window, catalogMessage(GLMSG_GAME_FILE_PICKER_TITLE),
		nativeStringValue(field), path);
	if (result == NATIVE_FILE_CHOSEN)
		setNativeAttribute(field, window, STRINGA_TextVal, (ULONG)path);
	else if (result != NATIVE_FILE_CANCELLED)
		editMessage(window, result == NATIVE_FILE_NO_MEMORY ?
			GLMSG_ALERT_RESOURCE_UNAVAILABLE : GLMSG_GAME_FILE_ERROR_CHOOSE);
	return result == NATIVE_FILE_CHOSEN;
}

static Object *browseRow(Object **path, const char *initial, struct PathBuffers *buffers)
{
	return newNativeClassObject(LayoutBase,
		LAYOUT_AddChild, *path = newNativeClassObject(StringBase,
			GA_ID, EDIT_PATH, GA_TabCycle, TRUE, GA_RelVerify, TRUE,
			STRINGA_Buffer, buffers->contents, STRINGA_WorkBuffer, buffers->work, STRINGA_UndoBuffer, buffers->undo,
			STRINGA_MaxChars, GAME_PATH_CAPACITY, STRINGA_TextVal, initial,
		End,
		LAYOUT_AddChild, newCatalogButton(GLMSG_GAME_FILE_BROWSE, EDIT_BROWSE), CHILD_WeightedWidth, 0,
	End;
}

static BOOL validateGamePath(struct Window *window, const char *value, char *resolved)
{
	if (!value[0] || !csvFieldIsSafe(value))
	{
		editMessage(window, GLMSG_GAME_FILE_ERROR_CHOOSE);
		return FALSE;
	}

	struct FileInfoBlock *info = AllocDosObject(DOS_FIB, NULL);
	if (!info)
	{
		editMessage(window, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
		return FALSE;
	}
	BPTR lock = Lock(value, SHARED_LOCK);
	/* Both editors store the same canonical identity used by the scanner. */
	BOOL valid = lock && Examine(lock, info) && info->fib_DirEntryType < 0 &&
		NameFromLock(lock, resolved, GAME_PATH_CAPACITY) && csvFieldIsSafe(resolved);
	if (lock)
		UnLock(lock);
	FreeDosObject(DOS_FIB, info);
	if (!valid)
		editMessage(window, GLMSG_GAME_FILE_ERROR_VALIDATE);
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
			return strncmp(tooltype, "IM1=", 4) == 0 || strncmp(tooltype, "IM2=", 4) == 0;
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
	size_t length = copyText(iconPath, path, sizeof(iconPath));
	if (length >= sizeof(iconPath))
		return FALSE;
	if (isSlaveFile(path))
		iconPath[length - (sizeof(".slave") - 1)] = '\0';
	struct DiskObject *icon = iconPath[0] ? GetDiskObject(iconPath) : NULL;
	char *text = icon ? editableTooltypes(icon) : NULL;
	if (icon && !text)
	{
		FreeDiskObject(icon);
		editMessage(window, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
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

/* Split like strtok(text, "\r\n"): empty lines are skipped. */
static char *nextToolTypeLine(char **next)
{
	char *line = *next;
	while (*line == '\r' || *line == '\n')
		line++;
	if (!*line)
		return NULL;
	char *end = line + strcspn(line, "\r\n");
	*next = *end ? end + 1 : end;
	*end = '\0';
	return line;
}

static BOOL saveTooltypes(struct Window *window, const struct TooltypeEditor *tooltypes)
{
	char *text = (char *)DoGadgetMethod((struct Gadget *)tooltypes->gadget, window, NULL,
		GM_TEXTEDITOR_ExportText, NULL);
	if (!text)
	{
		editMessage(window, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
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
		editMessage(window, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
		return FALSE;
	}

	BOOL valid = TRUE;
	size_t count = 0;
	for (char *next = text, *line; (line = nextToolTypeLine(&next)); )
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
		editMessage(window, valid ? GLMSG_LAUNCH_OPTIONS_ERROR_SAVE_TOOLTYPES : GLMSG_LAUNCH_OPTIONS_RESERVED_TOOLTYPE);
	return saved;
}

BOOL editNativeGameProperties(struct Window *parent, struct GameRecord *game)
{
	if (!game)
	{
		editMessage(parent, GLMSG_ALERT_SELECTION_REQUIRED);
		return FALSE;
	}
	struct Library *library = OpenLibrary("gadgets/texteditor.gadget", 47);
	struct PathBuffers buffers = { 0 };
	struct TooltypeEditor tooltypes = { 0 };
	Object *path;
	Object *layout = newNativeOuterLayout(0,
		EditorValue(game->customTitle[0] ? game->customTitle : game->title, GLMSG_GAME_EDIT_GAME_TITLE),
		LAYOUT_AddChild, browseRow(&path, game->path, &buffers),
		CHILD_Label, newCatalogLabel(GLMSG_ADD_GAME_FILE), CHILD_WeightedHeight, 0,
		library ? LAYOUT_AddChild : TAG_IGNORE, library ? (tooltypes.gadget = NewObject(libraryClass(library), NULL,
			GA_TabCycle, TRUE, GA_TEXTEDITOR_WrapBorder, 0, GA_TEXTEDITOR_ReadOnly, TRUE,
		End) : NULL,
		library ? CHILD_Label : TAG_IGNORE, library ? newCatalogLabel(GLMSG_LAUNCH_OPTIONS_TOOLTYPES) : NULL,
		LAYOUT_AddChild, editorActions(GLMSG_GAME_EDIT_SAVE, GLMSG_GAME_EDIT_CANCEL), CHILD_WeightedHeight, 0,
	End;
	Object *window = newNativeDialog(parent, catalogMessage(GLMSG_LAUNCH_OPTIONS_TITLE),
		432, library ? 156 : 60, layout, FALSE);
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
					loadTooltypes(editor.window, &tooltypes, nativeStringValue(path));
			}
			else if (action == EDIT_SAVE)
			{
				const char *name = nativeStringValue(path);
				char resolved[GAME_PATH_CAPACITY];
				if (!validateGamePath(editor.window, name, resolved))
					continue;
				const struct GameRecord *existing = gameLibraryFindPath(&liveGameLibrary, resolved);
				if (existing && existing != game)
				{
					editMessage(editor.window, GLMSG_ADD_GAME_ERROR_DUPLICATE);
					continue;
				}
				BOOL changed = tooltypesChanged(&tooltypes);
				if (changed && strcmp(name, tooltypes.path))
				{
					if (loadTooltypes(editor.window, &tooltypes, name))
						editMessage(editor.window, GLMSG_LAUNCH_OPTIONS_TOOLTYPES_RELOADED);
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
	closeNativeLibrary(library);
	return saved;
}

struct GameRecord *addNativeGame(struct Window *parent, const struct SessionChoices *sessionChoices)
{
	struct GenreChoices choices = { 0 };
	if (!loadSessionGenreChoices(sessionChoices, &choices, "",
		catalogMessage(GLMSG_GAME_GENRE_UNSPECIFIED)))
	{
		editMessage(parent, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
		return NULL;
	}
	struct PathBuffers buffers = { 0 };
	Object *title, *genre, *path, *genreChoice;
	static const UWORD labels[] = { GLMSG_ADD_GAME_GAME_TITLE, GLMSG_ADD_GAME_FILE, GLMSG_ADD_GAME_GENRE, 0 };
	title = editorField("", GAME_TITLE_CAPACITY, EDIT_TITLE);
	Object *fields[] = { title, browseRow(&path, "", &buffers), genreRow(&genre, &genreChoice),
		editorActions(GLMSG_ADD_GAME_ADD, GLMSG_ADD_GAME_CANCEL) };
	_Static_assert(sizeof(labels) / sizeof(*labels) == sizeof(fields) / sizeof(*fields), "Add Game fields");
	Object *layout = editorForm(labels, fields, sizeof(fields) / sizeof(*fields));
	Object *window = newNativeDialog(parent, catalogMessage(GLMSG_ADD_GAME_TITLE), 408, 80, layout, FALSE);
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
			{
				if (chooseEditorGenre(editor.window, &choices))
					setNativeAttribute(genre, editor.window, STRINGA_TextVal, (ULONG)sessionGenreEditText(&choices, choices.selected));
			}
			else if (action == EDIT_SAVE)
			{
				const char *name = nativeStringValue(title);
				const char *category = nativeStringValue(genre);
				char resolved[GAME_PATH_CAPACITY];
				if (!name[0])
				{
					editMessage(editor.window, GLMSG_ADD_GAME_ERROR_TITLE);
					continue;
				}
				if (!checkText(editor.window, name, category) ||
				    !validateGamePath(editor.window, nativeStringValue(path), resolved))
					continue;
				struct GameRecord *game = gameLibraryFindPath(&liveGameLibrary, resolved);
				if (game)
				{
					if (gameIsActive(game))
					{
						editMessage(editor.window, GLMSG_ADD_GAME_ERROR_DUPLICATE);
						continue;
					}
					/* Keep the saved personal data for the already known file. */
					game->deleted = GAME_STANDALONE;
					added = game;
					break;
				}
				game = newGameRecord();
				if (!game)
				{
					editMessage(editor.window, GLMSG_ALERT_RESOURCE_UNAVAILABLE);
					continue;
				}
				copyText(game->title, name, sizeof(game->title));
				copyText(game->genre, canonicalGenre(category), sizeof(game->genre));
				strcpy(game->path, resolved);
				game->deleted = GAME_STANDALONE;
				gameLibraryAppend(&liveGameLibrary, game);
				added = game;
				break;
			}
		}
	}
	closeEditor(&editor);
	freeGenreChoices(&choices);
	return added;
}
