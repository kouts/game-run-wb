/* Game rows, filters, sorting and selection for the native ReAction window. */

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include <clib/alib_protos.h>
#include <utility/hooks.h>
#include <proto/chooser.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/listbrowser.h>
#include <proto/string.h>

#define iGame_NUMBERS
#include "iGame_strings.h"

#include "iGameExtern.h"
#include "chipsetList.h"
#include "genresList.h"
#include "nativeListView.h"
#include "slavesList.h"
#include "strfuncs.h"

enum { COL_TITLE, COL_YEAR, COL_PLAYERS, COLUMN_COUNT, COL_NONE = COLUMN_COUNT };

static LONG compareTitles(struct Hook *hook, Object *browser, const struct LBSortMsg *message)
{
	return strcmp(message->lbsm_DataA.Text, message->lbsm_DataB.Text);
}

/* MUI sorts titles with strcmp. ListBrowser already compares integer columns numerically. */
static struct Hook titleCompare = {
	.h_Entry = (HOOKFUNC)HookEntry,
	.h_SubEntry = (HOOKFUNC)compareTitles
};

static BOOL addGameRow(void *context, slavesList *game, const char *title, BOOL prepend)
{
	struct List *rows = context;
	LONG year = game->year;
	LONG players = game->players;
	struct Node *row = AllocListBrowserNode(COLUMN_COUNT,
		LBNA_UserData, game,
		LBNA_Column, COL_TITLE,
		/* Only the per-game title fields outlive this callback. */
		LBNCA_CopyText, title != game->title && title != game->user_title,
		LBNCA_Text, title,
		LBNA_Column, COL_YEAR,
		LBNCA_CopyInteger, TRUE,
		LBNCA_Integer, &year,
		LBNA_Column, COL_PLAYERS,
		LBNCA_CopyInteger, TRUE,
		LBNCA_Integer, &players,
		TAG_DONE);
	if (!row)
		return FALSE;
	if (prepend)
		AddHead(rows, row);
	else
		AddTail(rows, row);
	return TRUE;
}

static APTR selectedRowData(Object *browser)
{
	ULONG row = 0;
	ULONG data = 0;
	GetAttr(LISTBROWSER_SelectedNode, browser, &row);
	if (row)
		GetListBrowserNodeAttrs((struct Node *)row, LBNA_UserData, &data, TAG_DONE);
	return (APTR)data;
}

static LONG rowIndexForData(const struct List *rows, const void *data)
{
	LONG index = 0;
	for (struct Node *row = rows->lh_Head; row->ln_Succ; row = row->ln_Succ, index++)
	{
		ULONG value = 0;
		GetListBrowserNodeAttrs(row, LBNA_UserData, &value, TAG_DONE);
		if ((const void *)value == data)
			return index;
	}
	return -1;
}

static BOOL rememberGenre(const char *name)
{
	return !name[0] || genresListSearchByTitle(name, MAX_GENRE_NAME_SIZE) ||
		addGenreInList(name) != NULL;
}

static BOOL readGenreFile(void)
{
	FILE *file = fopen(DEFAULT_GENRES_FILE, "r");
	if (!file)
		return TRUE;

	char line[MAX_GENRE_NAME_SIZE + 2];
	BOOL success = TRUE;
	while (fgets(line, sizeof(line), file))
	{
		size_t end = strcspn(line, "\r\n");
		if (!line[end] && end == sizeof(line) - 1)
		{
			int ch;
			do {
				ch = fgetc(file);
			} while (ch != '\n' && ch != EOF);
			continue;
		}
		line[end] = '\0';
		if (end < MAX_GENRE_NAME_SIZE && !rememberGenre(line))
		{
			success = FALSE;
			break;
		}
	}
	fclose(file);
	return success;
}

static BOOL addGenreRow(struct List *rows, const char *label, const char *genre)
{
	struct Node *row = AllocListBrowserNode(1, LBNA_UserData, genre,
		LBNCA_CopyText, TRUE, LBNCA_Text, label, TAG_DONE);
	if (!row)
		return FALSE;
	AddTail(rows, row);
	return TRUE;
}

static BOOL buildGenreRows(struct List *rows, const slavesList *edited)
{
	const slavesList *end = edited ? edited->next : NULL;
	for (const slavesList *game = edited ? edited : getSlavesListHead(); game != end; game = game->next)
		if (!rememberGenre(game->genre))
			return FALSE;
	if (!readGenreFile() || !rememberGenre(GetMBString(MSG_UnknownGenre)))
		return FALSE;
	sortGenresList();

	if (!addGenreRow(rows, GetMBString(MSG_NativeAllGenres), NULL))
		return FALSE;
	for (const genresList *genre = getGenresListHead(); genre; genre = genre->next)
		if (!addGenreRow(rows, genre->title, genre->title))
			return FALSE;
	return TRUE;
}

static BOOL refreshGenres(struct NativeListView *view, struct Window *window, BOOL keepSelection,
	const slavesList *edited)
{
	if (!view->genres)
		return TRUE;
	const char *genre = keepSelection ? selectedRowData(view->genres) : NULL;
	SetGadgetAttrs((struct Gadget *)view->genres, window, NULL, LISTBROWSER_Labels, ~0UL, TAG_DONE);
	FreeListBrowserList(&view->genreRows);
	/* As in MUI, choices stay available until restart even when their games change genre. */
	if (!buildGenreRows(&view->genreRows, edited))
		return FALSE;
	LONG selected = rowIndexForData(&view->genreRows, genre);
	if (selected < 0)
		selected = 0;
	SetGadgetAttrs((struct Gadget *)view->genres, window, NULL, LISTBROWSER_Labels, &view->genreRows,
		LISTBROWSER_Selected, selected, LISTBROWSER_MakeVisible, selected, TAG_DONE);
	return TRUE;
}

static BOOL addChipsetLabel(struct List *labels, const char *name, const char *chipset)
{
	struct Node *label = AllocChooserNode(CNA_Text, name, CNA_UserData, chipset, TAG_DONE);
	if (!label)
		return FALSE;
	AddTail(labels, label);
	return TRUE;
}

static BOOL buildChipsetLabels(struct List *labels, const slavesList *edited)
{
	const slavesList *end = edited ? edited->next : NULL;
	for (const slavesList *game = edited ? edited : getSlavesListHead(); game != end; game = game->next)
		if (!addChipsetInList(game->chipset))
			return FALSE;
	if (!addChipsetLabel(labels, GetMBString(MSG_NativeAllChipsets), NULL))
		return FALSE;
	for (const chipsetList *chipset = getChipsetListHead(); chipset; chipset = chipset->next)
		if (!addChipsetLabel(labels, chipset->title, chipset->title))
			return FALSE;
	return TRUE;
}

static void freeChipsetLabels(struct List *labels)
{
	struct Node *label;
	while ((label = RemHead(labels)))
		FreeChooserNode(label);
}

static BOOL refreshChipsets(struct NativeListView *view, struct Window *window, const slavesList *edited)
{
	if (!view->chipsets)
		return TRUE;
	ULONG selected = 0;
	GetAttr(CHOOSER_Selected, view->chipsets, &selected);
	SetGadgetAttrs((struct Gadget *)view->chipsets, window, NULL, CHOOSER_Labels, ~0UL, TAG_DONE);
	freeChipsetLabels(&view->chipsetLabels);
	/* MUI retains known chipset choices in first-seen order until restart. */
	if (!buildChipsetLabels(&view->chipsetLabels, edited))
		return FALSE;
	SetGadgetAttrs((struct Gadget *)view->chipsets, window, NULL,
		CHOOSER_Labels, &view->chipsetLabels, CHOOSER_Selected, selected, TAG_DONE);
	return TRUE;
}

static const char *selectedChipset(const struct NativeListView *view)
{
	ULONG selected = 0;
	GetAttr(CHOOSER_Selected, view->chipsets, &selected);
	struct Node *label = view->chipsetLabels.lh_Head;
	while (label->ln_Succ && selected)
	{
		label = label->ln_Succ;
		selected--;
	}
	ULONG chipset = 0;
	if (label->ln_Succ)
		GetChooserNodeAttrs(label, CNA_UserData, &chipset, TAG_DONE);
	return (const char *)chipset;
}

void sortNativeList(struct NativeListView *view, struct Window *window)
{
	ULONG column = view->sortColumn < COLUMN_COUNT ? view->sortColumn : COL_TITLE;
	DoGadgetMethod((struct Gadget *)view->games, window, NULL, LBM_SORT, NULL, column,
		view->sortDirection, column == COL_TITLE ? &titleCompare : NULL);
}

static const char *searchText(const struct NativeListView *view)
{
	ULONG query = 0;
	GetAttr(STRINGA_TextVal, view->search, &query);
	return query ? (const char *)query : "";
}

void initNativeList(struct NativeListView *view)
{
	memset(view, 0, sizeof(*view));
	/* MUI starts in title order. The first click on any heading sorts forward. */
	view->sortColumn = COL_NONE;
	view->sortDirection = LBMSORT_FORWARD;
	NewList(&view->rows);
	NewList(&view->genreRows);
	NewList(&view->chipsetLabels);
}

BOOL buildNativeList(struct NativeListView *view, ULONG group, BOOL sidePanel)
{
	const struct GameListFilters initial = { .group = group };
	struct GameListRows built = visitGameList(&view->state, &initial, getSlavesListHead(),
		NULL, addGameRow, &view->rows);
	if (!built.complete ||
	    (sidePanel && (!buildGenreRows(&view->genreRows, NULL) || !buildChipsetLabels(&view->chipsetLabels, NULL))))
		return FALSE;

	view->columns = AllocLBColumnInfo(COLUMN_COUNT,
		LBCIA_Column, COL_TITLE, LBCIA_Title, GetMBString(MSG_LV_GAMESLIST_TITLE),
		LBCIA_Weight, 70, LBCIA_Sortable, TRUE, LBCIA_SortArrow, TRUE,
		LBCIA_Column, COL_YEAR, LBCIA_Title, GetMBString(MSG_LV_GAMESLIST_YEAR),
		LBCIA_Weight, 15, LBCIA_Sortable, TRUE, LBCIA_SortArrow, TRUE,
		LBCIA_Column, COL_PLAYERS, LBCIA_Title, GetMBString(MSG_LV_GAMESLIST_PLAYERS),
		LBCIA_Weight, 15, LBCIA_Sortable, TRUE, LBCIA_SortArrow, TRUE,
		TAG_DONE);
	return view->columns != NULL;
}

void freeNativeList(struct NativeListView *view)
{
	if (view->columns)
		FreeLBColumnInfo(view->columns);
	if (ListBrowserBase)
	{
		FreeListBrowserList(&view->rows);
		FreeListBrowserList(&view->genreRows);
	}
	if (ChooserBase)
		freeChipsetLabels(&view->chipsetLabels);
}

slavesList *nativeListSelection(const struct NativeListView *view)
{
	return selectedRowData(view->games);
}

static void selectRow(struct NativeListView *view, struct Window *window, LONG index);

enum NativeListUpdate updateNativeList(struct NativeListView *view, struct Window *window,
	enum GameListEvent event, const slavesList *edited)
{
	const char *search = searchText(view);
	struct GameListTransition change = changeGameList(&view->state, event, search, edited);
	if (!change.refresh)
		return NATIVE_LIST_UNCHANGED;
	if (event == GAME_LIST_TOGGLE_HIDDEN && view->genres)
		SetGadgetAttrs((struct Gadget *)view->genres, window, NULL,
			GA_Disabled, view->state.hiddenOnly, TAG_DONE);
	/* Every changed genre or chipset must be learned here from its edited row or a full scan. */
	const slavesList *choiceGame = event == GAME_LIST_EDIT ? edited : NULL;
	if (change.reloadChoices &&
	    (!refreshGenres(view, window, change.keepGenre, choiceGame) || !refreshChipsets(view, window, choiceGame)))
		return NATIVE_LIST_ERROR;

	ULONG selectedGroup = GROUP_SHOWALL;
	GetAttr(CHOOSER_Selected, view->group, &selectedGroup);
	const struct GameListFilters filters = {
		.genre = view->genres ? selectedRowData(view->genres) : NULL,
		.chipset = view->chipsets ? selectedChipset(view) : NULL,
		.group = selectedGroup
	};
	SetGadgetAttrs((struct Gadget *)view->games, window, NULL,
		LISTBROWSER_Labels, ~0UL, TAG_DONE);
	FreeListBrowserList(&view->rows);
	struct GameListRows built = visitGameList(&view->state, &filters, getSlavesListHead(),
		change.reselect, addGameRow, &view->rows);
	if (!built.complete)
		return NATIVE_LIST_ERROR;
	SetGadgetAttrs((struct Gadget *)view->games, NULL, NULL,
		LISTBROWSER_Labels, &view->rows, LISTBROWSER_Selected, -1, LISTBROWSER_Top, 0,
		TAG_DONE);
	sortNativeList(view, window);
	if (built.selected)
	{
		LONG index = rowIndexForData(&view->rows, built.selected);
		if (index >= 0)
			selectRow(view, window, index);
	}
	return NATIVE_LIST_REFRESHED;
}

static void sortByClickedColumn(struct NativeListView *view, struct Window *window)
{
	ULONG column = COL_NONE;
	GetAttr(LISTBROWSER_RelColumn, view->games, &column);
	if (column >= COLUMN_COUNT)
		return;

	BOOL reverse = column == view->sortColumn && view->sortDirection == LBMSORT_FORWARD;
	view->sortDirection = reverse ? LBMSORT_REVERSE : LBMSORT_FORWARD;
	view->sortColumn = column;
	sortNativeList(view, window);
}

enum NativeListClick clickNativeList(struct NativeListView *view, struct Window *window)
{
	ULONG relEvent = 0;
	GetAttr(LISTBROWSER_RelEvent, view->games, &relEvent);
	if (relEvent & LBRE_TITLECLICK)
	{
		sortByClickedColumn(view, window);
		return NATIVE_LIST_SORTED;
	}
	return relEvent & LBRE_DOUBLECLICK ? NATIVE_LIST_DOUBLE_CLICKED : NATIVE_LIST_SELECTED;
}

static void selectRow(struct NativeListView *view, struct Window *window, LONG index)
{
	SetGadgetAttrs((struct Gadget *)view->games, window, NULL,
		LISTBROWSER_Selected, index, LISTBROWSER_MakeVisible, index, TAG_DONE);
}

static int rowInitial(struct Node *row)
{
	ULONG value = 0;
	GetListBrowserNodeAttrs(row, LBNA_Column, COL_TITLE, LBNCA_Text, &value, TAG_DONE);
	const char *text = (const char *)value;
	return text ? toupper((unsigned char)text[0]) : 0;
}

BOOL moveNativeList(struct NativeListView *view, struct Window *window, enum NativeListMove move)
{
	ULONG selected = (ULONG)-1;
	GetAttr(LISTBROWSER_Selected, view->games, &selected);
	struct Node *row = view->rows.lh_Head;
	if (!row->ln_Succ)
		return FALSE;
	LONG index = (LONG)selected;
	if (index < 0)
		index = 0;
	else
	{
		for (LONG i = 0; i < index && row->ln_Succ; i++)
			row = row->ln_Succ;
		if (!row->ln_Succ)
			return FALSE;
		if (move == NATIVE_LIST_UP && index > 0)
			index--;
		else if (move == NATIVE_LIST_DOWN && row->ln_Succ->ln_Succ)
			index++;
		else if (move == NATIVE_LIST_NEXT_INITIAL)
		{
			int initial = rowInitial(row);
			LONG next = index;
			for (row = row->ln_Succ; row->ln_Succ; row = row->ln_Succ)
			{
				next++;
				if (rowInitial(row) != initial)
				{
					index = next;
					break;
				}
			}
		}
		else if (move == NATIVE_LIST_PREVIOUS_INITIAL)
		{
			int initial = rowInitial(row);
			LONG previous = index;
			while (previous > 0 && rowInitial(row) == initial)
			{
				row = row->ln_Pred;
				previous--;
			}
			if (rowInitial(row) != initial)
			{
				initial = rowInitial(row);
				while (previous > 0 && rowInitial(row->ln_Pred) == initial)
				{
					row = row->ln_Pred;
					previous--;
				}
				index = previous;
			}
		}
	}
	selectRow(view, window, index);
	return TRUE;
}
