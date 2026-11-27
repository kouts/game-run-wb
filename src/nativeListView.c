/* Game rows, filters, sorting and selection for the native ReAction window. */

#include <ctype.h>
#include <string.h>

#include <clib/alib_protos.h>
#include <utility/hooks.h>
#include <proto/chooser.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/listbrowser.h>
#include <proto/string.h>

#include "nativeLocale.h"

#include "nativeListView.h"
#include "sessionChoices.h"
#include "libraryGames.h"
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

static BOOL addGameRow(void *context, struct GameRecord *game, const char *title, BOOL prepend)
{
	struct List *rows = context;
	LONG year = game->year;
	LONG players = game->players;
	struct Node *row = AllocListBrowserNode(COLUMN_COUNT,
		LBNA_UserData, game,
		LBNA_Column, COL_TITLE,
		/* Only the per-game title fields outlive this callback. */
		LBNCA_CopyText, title != game->title && title != game->customTitle,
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

static BOOL addChoiceRow(struct List *rows, const char *label)
{
	struct Node *row = AllocListBrowserNode(1, LBNCA_CopyText, TRUE, LBNCA_Text, label, TAG_DONE);
	if (!row)
		return FALSE;
	AddTail(rows, row);
	return TRUE;
}

const char *nativeGenreLabel(const struct NativeListView *view, const char *value)
{
	const char *unset = view->unsetGenreCaption[0] ? view->unsetGenreCaption : gameLaunchMessage(GLMSG_GAME_GENRE_UNSPECIFIED);
	return genreLabel(value, unset);
}

static const char *prepareGenreCaptions(struct NativeListView *view)
{
	const struct SessionChoiceList *genres = &view->choices.genres;
	view->unsetGenreCaption[0] = '\0';
	const char *unset = sessionUnsetGenreLabel(genres, gameLaunchMessage(GLMSG_GAME_GENRE_UNSPECIFIED), view->unsetGenreCaption);
	return sessionAllChoiceLabel(genres, gameLaunchMessage(GLMSG_LIBRARY_GENRE_ANY), unset, view->allGenreCaption);
}

static BOOL buildGenreRows(struct NativeListView *view, const char *all)
{
	const struct SessionChoiceList *genres = &view->choices.genres;
	if (!addChoiceRow(&view->genreRows, all))
		return FALSE;
	for (size_t index = 1; index <= genres->count; index++)
		if (!addChoiceRow(&view->genreRows, nativeGenreLabel(view, sessionChoiceValue(genres, index))))
			return FALSE;
	return TRUE;
}

static BOOL addChooserLabel(struct List *labels, const char *name)
{
	struct Node *label = AllocChooserNode(CNA_Text, name, TAG_DONE);
	if (!label)
		return FALSE;
	AddTail(labels, label);
	return TRUE;
}

static void freeChooserLabels(struct List *labels)
{
	struct Node *label;
	while ((label = RemHead(labels)))
		FreeChooserNode(label);
}

static BOOL buildGenreLabels(struct NativeListView *view, const char *all)
{
	const struct SessionChoiceList *genres = &view->choices.genres;
	if (!addChooserLabel(&view->genreLabels, all))
		return FALSE;
	for (size_t index = 1; index <= genres->count; index++)
		if (!addChooserLabel(&view->genreLabels, nativeGenreLabel(view, sessionChoiceValue(genres, index))))
			return FALSE;
	return TRUE;
}

static BOOL buildChipsetLabels(struct NativeListView *view)
{
	const struct SessionChoiceList *chipsets = &view->choices.chipsets;
	struct List *labels = &view->chipsetLabels;
	const char *all = sessionAllChoiceLabel(chipsets, gameLaunchMessage(GLMSG_LIBRARY_CHIPSET_ANY),
		NULL, view->allChipsetCaption);
	if (!addChooserLabel(labels, all))
		return FALSE;
	for (size_t index = 1; index <= chipsets->count; index++)
		if (!addChooserLabel(labels, sessionChoiceValue(chipsets, index)))
			return FALSE;
	return TRUE;
}

static BOOL refreshChoices(struct NativeListView *view, struct Window *window, BOOL reloaded)
{
	/* Chooser labels can borrow text from the model. Release them before replacing it. */
	if (view->genres)
		SetGadgetAttrs((struct Gadget *)view->genres, window, NULL, LISTBROWSER_Labels, ~0UL, TAG_DONE);
	if (view->genreChooser)
		SetGadgetAttrs((struct Gadget *)view->genreChooser, window, NULL, CHOOSER_Labels, ~0UL, TAG_DONE);
	if (view->chipsets)
		SetGadgetAttrs((struct Gadget *)view->chipsets, window, NULL, CHOOSER_Labels, ~0UL, TAG_DONE);
	FreeListBrowserList(&view->genreRows);
	freeChooserLabels(&view->genreLabels);
	freeChooserLabels(&view->chipsetLabels);

	struct SessionChoices *choices = &view->choices;
	if (!refreshSessionChoices(choices, liveGameLibrary.first, view->genres || view->genreChooser, reloaded))
		return FALSE;
	const char *all = prepareGenreCaptions(view);
	if ((view->genres && !buildGenreRows(view, all)) ||
	    (view->genreChooser && !buildGenreLabels(view, all)) ||
	    (view->chipsets && !buildChipsetLabels(view)))
		return FALSE;

	ULONG genre = choices->genres.selected;
	if (view->genres)
		SetGadgetAttrs((struct Gadget *)view->genres, window, NULL,
			LISTBROWSER_Labels, &view->genreRows,
			LISTBROWSER_Selected, genre, LISTBROWSER_MakeVisible, genre,
			GA_Disabled, view->state.hiddenOnly, TAG_DONE);
	if (view->genreChooser)
		SetGadgetAttrs((struct Gadget *)view->genreChooser, window, NULL,
			CHOOSER_Labels, &view->genreLabels, CHOOSER_Selected, genre,
			GA_Disabled, view->state.hiddenOnly, TAG_DONE);
	if (view->chipsets)
		SetGadgetAttrs((struct Gadget *)view->chipsets, window, NULL,
			CHOOSER_Labels, &view->chipsetLabels, CHOOSER_Selected, choices->chipsets.selected,
			TAG_DONE);
	return TRUE;
}

static void sortNativeList(struct NativeListView *view, struct Window *window)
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

void initNativeList(struct NativeListView *view, ULONG groupIndex)
{
	memset(view, 0, sizeof(*view));
	view->groupIndex = groupIndex;
	/* MUI starts in title order. The first click on any heading sorts forward. */
	view->sortColumn = COL_NONE;
	view->sortDirection = LBMSORT_FORWARD;
	NewList(&view->rows);
	NewList(&view->genreRows);
	NewList(&view->genreLabels);
	NewList(&view->libraryRows);
	NewList(&view->chipsetLabels);
}

BOOL allocateNativeListColumns(struct NativeListView *view, WORD yearWidth, WORD playersWidth)
{
	view->columns = AllocLBColumnInfo(COLUMN_COUNT,
		LBCIA_Column, COL_TITLE, LBCIA_Title, gameLaunchMessage(GLMSG_LIBRARY_COLUMN_TITLE),
		LBCIA_Weight, 100, LBCIA_Sortable, TRUE, LBCIA_SortArrow, TRUE,
		LBCIA_Column, COL_YEAR, LBCIA_Title, gameLaunchMessage(GLMSG_LIBRARY_COLUMN_YEAR),
		LBCIA_Width, yearWidth, LBCIA_Sortable, TRUE, LBCIA_SortArrow, TRUE,
		LBCIA_Column, COL_PLAYERS, LBCIA_Title, gameLaunchMessage(GLMSG_LIBRARY_COLUMN_PLAYERS),
		LBCIA_Width, playersWidth, LBCIA_Sortable, TRUE, LBCIA_SortArrow, TRUE,
		TAG_DONE);
	if (!view->columns)
		return FALSE;
	static const enum GameLaunchMessageId libraryMessages[LIBRARY_VIEW_COUNT] = {
		[LIBRARY_VIEW_ALL] = GLMSG_LIBRARY_VIEW_ALL,
		[LIBRARY_VIEW_FAVOURITES] = GLMSG_LIBRARY_VIEW_FAVOURITES,
		[LIBRARY_VIEW_RECENTLY_PLAYED] = GLMSG_LIBRARY_VIEW_LAST_PLAYED,
		[LIBRARY_VIEW_MOST_PLAYED] = GLMSG_LIBRARY_VIEW_MOST_PLAYED,
		[LIBRARY_VIEW_UNPLAYED] = GLMSG_LIBRARY_VIEW_NEVER_PLAYED
	};
	for (size_t index = 0; index < sizeof(libraryMessages) / sizeof(libraryMessages[0]); index++)
	{
		view->libraryLabels[index] = gameLaunchMessage(libraryMessages[index]);
		if (!addChoiceRow(&view->libraryRows, view->libraryLabels[index]))
			return FALSE;
	}
	return TRUE;
}

BOOL prepareNativeListChoices(struct NativeListView *view, BOOL compact, BOOL libraryLoaded)
{
	FreeListBrowserList(&view->genreRows);
	freeChooserLabels(&view->genreLabels);
	if (libraryLoaded && !activateSessionGenreFilter(&view->choices, liveGameLibrary.first))
		return FALSE;
	const char *all = prepareGenreCaptions(view);
	return compact ? buildGenreLabels(view, all) : buildGenreRows(view, all);
}

static void setGenreDisabled(struct NativeListView *view, struct Window *window)
{
	if (view->genres)
		SetGadgetAttrs((struct Gadget *)view->genres, window, NULL,
			GA_Disabled, view->state.hiddenOnly, TAG_DONE);
	if (view->genreChooser)
		SetGadgetAttrs((struct Gadget *)view->genreChooser, window, NULL,
			GA_Disabled, view->state.hiddenOnly, TAG_DONE);
}

void showNativeListChoices(struct NativeListView *view, struct Window *window)
{
	if (view->library)
		SetGadgetAttrs((struct Gadget *)view->library, window, NULL,
			LISTBROWSER_Selected, view->groupIndex, LISTBROWSER_MakeVisible, view->groupIndex, TAG_DONE);
	if (view->group)
		SetGadgetAttrs((struct Gadget *)view->group, window, NULL, CHOOSER_Selected, view->groupIndex, TAG_DONE);
	ULONG genre = view->choices.genres.selected;
	if (view->genres)
		SetGadgetAttrs((struct Gadget *)view->genres, window, NULL,
			LISTBROWSER_Selected, genre, LISTBROWSER_MakeVisible, genre, TAG_DONE);
	if (view->genreChooser)
		SetGadgetAttrs((struct Gadget *)view->genreChooser, window, NULL,
			CHOOSER_Selected, genre, TAG_DONE);
	if (view->chipsets)
		SetGadgetAttrs((struct Gadget *)view->chipsets, window, NULL,
			CHOOSER_Selected, view->choices.chipsets.selected, TAG_DONE);
	setGenreDisabled(view, window);
}

BOOL chooseNativeListFilter(struct NativeListView *view, enum NativeListChoice choice)
{
	ULONG selected = ~0UL;
	if (choice == NATIVE_CHOICE_GROUP)
	{
		if (view->library)
			GetAttr(LISTBROWSER_Selected, view->library, &selected);
		else if (view->group)
			GetAttr(CHOOSER_Selected, view->group, &selected);
		if (selected >= LIBRARY_VIEW_COUNT || selected == view->groupIndex)
			return FALSE;
		view->groupIndex = selected;
		return TRUE;
	}
	if (choice == NATIVE_CHOICE_CHIPSET)
	{
		if (view->chipsets)
			GetAttr(CHOOSER_Selected, view->chipsets, &selected);
		return chooseSessionValue(&view->choices.chipsets, selected);
	}
	if (view->genres)
		GetAttr(LISTBROWSER_Selected, view->genres, &selected);
	else if (view->genreChooser)
		GetAttr(CHOOSER_Selected, view->genreChooser, &selected);
	return chooseSessionValue(&view->choices.genres, selected);
}

void freeNativeList(struct NativeListView *view)
{
	if (view->columns)
		FreeLBColumnInfo(view->columns);
	if (ListBrowserBase)
	{
		FreeListBrowserList(&view->rows);
		FreeListBrowserList(&view->genreRows);
		FreeListBrowserList(&view->libraryRows);
	}
	if (ChooserBase)
	{
		freeChooserLabels(&view->genreLabels);
		freeChooserLabels(&view->chipsetLabels);
	}
	freeSessionChoices(&view->choices);
}

struct GameRecord *nativeListSelection(const struct NativeListView *view)
{
	return selectedRowData(view->games);
}

ULONG nativeListCount(const struct NativeListView *view)
{
	ULONG count = 0;
	GetAttr(LISTBROWSER_TotalNodes, view->games, &count);
	return count;
}

static void selectRow(struct NativeListView *view, struct Window *window, LONG index);

enum NativeListUpdate updateNativeList(struct NativeListView *view, struct Window *window,
	enum GameListEvent event, const struct GameRecord *edited)
{
	const char *search = searchText(view);
	struct GameListTransition change = changeGameList(&view->state, event, search, edited);
	if (!change.refresh)
		return NATIVE_LIST_UNCHANGED;
	if (event == GAME_LIST_TOGGLE_HIDDEN)
		setGenreDisabled(view, window);
	if (change.reloadChoices && !refreshChoices(view, window, event == GAME_LIST_RELOAD))
		return NATIVE_LIST_ERROR;

	const struct GameListFilters filters = {
		.genre = selectedSessionGenre(&view->choices),
		.chipset = sessionChoiceValue(&view->choices.chipsets, view->choices.chipsets.selected),
		.group = view->groupIndex
	};
	SetGadgetAttrs((struct Gadget *)view->games, window, NULL,
		LISTBROWSER_Labels, ~0UL, TAG_DONE);
	FreeListBrowserList(&view->rows);
	struct GameListRows built = visitGameList(&view->state, &filters, liveGameLibrary.first,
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
