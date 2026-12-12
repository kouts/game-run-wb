/* Game rows, filters, sorting and selection for the native ReAction window. */

#include <string.h>

#include <clib/alib_protos.h>
#include <utility/hooks.h>
#include <proto/chooser.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/listbrowser.h>
#include <proto/string.h>

#include "nativeControls.h"
#include "nativeLocale.h"

#include "asciiText.h"
#include "nativeListView.h"
#include "sessionChoices.h"
#include "libraryGames.h"
#include "strfuncs.h"
#undef SetGadgetAttrs

enum { COL_TITLE, COL_YEAR, COL_PLAYERS, COLUMN_COUNT, COL_NONE = COLUMN_COUNT };

/* MUI sorts titles with strcmp. ListBrowser already compares integer columns numerically.
 * The sort calls this for every comparison, so it takes the hook registers directly
 * instead of going through HookEntry, and needs no A4 because it reads no globals. */
static LONG compareTitles(struct Hook *hook __asm("a0"), Object *browser __asm("a2"),
	const struct LBSortMsg *message __asm("a1"))
{
	return textOrder(message->lbsm_DataA.Text, message->lbsm_DataB.Text);
}

static struct Hook titleCompare = { .h_Entry = (HOOKFUNC)compareTitles };

static BOOL addGameRow(void *context, struct GameRecord *game, const char *title, BOOL prepend)
{
	/* The row borrows its numbers until it is detached, just as it borrows its title. */
	_Static_assert(sizeof(game->year) == sizeof(LONG), "ListBrowser integer width");
	struct List *rows = context;
	struct Node *row = AllocListBrowserNode(COLUMN_COUNT,
		LBNA_UserData, game,
		LBNA_Column, COL_TITLE,
		/* Only the per-game title fields outlive this callback. */
		LBNCA_CopyText, title != game->title && title != game->customTitle,
		LBNCA_Text, title,
		LBNA_Column, COL_YEAR,
		LBNCA_Integer, &game->year,
		LBNA_Column, COL_PLAYERS,
		LBNCA_Integer, &game->players,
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
	ULONG row = nativeAttribute(browser, LISTBROWSER_SelectedNode, 0);
	ULONG data = 0;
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

const char *nativeGenreLabel(const struct NativeListView *view, const char *value)
{
	const char *unset = view->unsetGenreCaption[0] ? view->unsetGenreCaption : catalogMessage(GLMSG_GAME_GENRE_UNSPECIFIED);
	return genreLabel(value, unset);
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

static BOOL buildChoiceLabels(struct List *labels, const struct SessionChoiceList *choices,
	enum CatalogMessageId allMessage, const char *unsetValue, char *allCaption, char *unsetCaption)
{
	unsetCaption[0] = '\0';
	const char *unset = sessionUnsetChoiceLabel(choices, unsetValue,
		catalogMessage(GLMSG_GAME_GENRE_UNSPECIFIED), unsetCaption);
	const char *all = sessionAllChoiceLabel(choices, catalogMessage(allMessage), unset, allCaption);
	if (!addChooserLabel(labels, all))
		return FALSE;
	for (size_t index = 1; index <= choices->count; index++)
	{
		const char *value = sessionChoiceValue(choices, index);
		if (!addChooserLabel(labels, strcmp(value, unsetValue) ? value : unset))
			return FALSE;
	}
	return TRUE;
}

BOOL prepareNativeListChoices(struct NativeListView *view)
{
	return buildChoiceLabels(&view->genreLabels, &view->choices.genres, GLMSG_LIBRARY_GENRE_ANY,
		canonicalGenre(""), view->allGenreCaption, view->unsetGenreCaption) &&
		buildChoiceLabels(&view->chipsetLabels, &view->choices.chipsets, GLMSG_LIBRARY_CHIPSET_ANY,
		"", view->allChipsetCaption, view->unsetChipsetCaption);
}

static BOOL refreshChoices(struct NativeListView *view, struct Window *window)
{
	/* Chooser labels can borrow text from the model. Release them before replacing it. */
	setNativeAttribute(view->genreChooser, window, CHOOSER_Labels, ~0UL);
	setNativeAttribute(view->chipsets, window, CHOOSER_Labels, ~0UL);
	freeChooserLabels(&view->genreLabels);
	freeChooserLabels(&view->chipsetLabels);

	struct SessionChoices *choices = &view->choices;
	if (!refreshSessionChoices(choices, liveGameLibrary.first) || !prepareNativeListChoices(view))
		return FALSE;

	SetGadgetAttrs((struct Gadget *)view->genreChooser, window, NULL,
		CHOOSER_Labels, &view->genreLabels, CHOOSER_Selected, choices->genres.selected,
		TAG_DONE);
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

void initNativeList(struct NativeListView *view, ULONG groupIndex)
{
	memset(view, 0, sizeof(*view));
	view->groupIndex = groupIndex;
	/* MUI starts in title order. The first click on any heading sorts forward. */
	view->sortColumn = COL_NONE;
	view->sortDirection = LBMSORT_FORWARD;
	NewList(&view->rows);
	NewList(&view->genreLabels);
	NewList(&view->chipsetLabels);
}

BOOL allocateNativeListColumns(struct NativeListView *view, WORD yearWidth, WORD playersWidth)
{
	view->columns = nativeColumns(COLUMN_COUNT, NativeFields(
		ValueTag(LBCIA_Column, COL_TITLE), ValueTag(LBCIA_Title, catalogMessage(GLMSG_LIBRARY_COLUMN_TITLE)),
		FixedTag(LBCIA_Weight), FixedTag(LBCIA_Sortable), FixedTag(LBCIA_SortArrow),
		ValueTag(LBCIA_Column, COL_YEAR), ValueTag(LBCIA_Title, catalogMessage(GLMSG_LIBRARY_COLUMN_YEAR)),
		ValueTag(LBCIA_Width, yearWidth), FixedTag(LBCIA_Sortable), FixedTag(LBCIA_SortArrow),
		ValueTag(LBCIA_Column, COL_PLAYERS), ValueTag(LBCIA_Title, catalogMessage(GLMSG_LIBRARY_COLUMN_PLAYERS)),
		ValueTag(LBCIA_Width, playersWidth), FixedTag(LBCIA_Sortable), FixedTag(LBCIA_SortArrow)));
	if (!view->columns)
		return FALSE;
	static const enum CatalogMessageId libraryMessages[LIBRARY_VIEW_COUNT] = {
		[LIBRARY_VIEW_ALL] = GLMSG_LIBRARY_VIEW_ALL,
		[LIBRARY_VIEW_FAVOURITES] = GLMSG_LIBRARY_VIEW_FAVOURITES,
		[LIBRARY_VIEW_RECENTLY_PLAYED] = GLMSG_LIBRARY_VIEW_LAST_PLAYED,
		[LIBRARY_VIEW_MOST_PLAYED] = GLMSG_LIBRARY_VIEW_MOST_PLAYED,
		[LIBRARY_VIEW_UNPLAYED] = GLMSG_LIBRARY_VIEW_NEVER_PLAYED
	};
	for (size_t index = 0; index < sizeof(libraryMessages) / sizeof(libraryMessages[0]); index++)
		view->libraryLabels[index] = catalogMessage(libraryMessages[index]);
	return TRUE;
}

BOOL chooseNativeListFilter(struct NativeListView *view, enum NativeListChoice choice)
{
	Object *chooser = choice == NATIVE_CHOICE_GROUP ? view->group :
		choice == NATIVE_CHOICE_CHIPSET ? view->chipsets : view->genreChooser;
	ULONG selected = nativeAttribute(chooser, CHOOSER_Selected, ~0UL);
	if (choice == NATIVE_CHOICE_GROUP)
	{
		if (selected >= LIBRARY_VIEW_COUNT || selected == view->groupIndex)
			return FALSE;
		view->groupIndex = selected;
		return TRUE;
	}
	return chooseSessionValue(choice == NATIVE_CHOICE_CHIPSET ?
		&view->choices.chipsets : &view->choices.genres, selected);
}

void freeNativeList(struct NativeListView *view)
{
	if (view->columns)
		FreeLBColumnInfo(view->columns);
	if (ListBrowserBase)
		FreeListBrowserList(&view->rows);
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
	ULONG count = nativeAttribute(view->games, LISTBROWSER_TotalNodes, 0);
	return count;
}

static void selectRow(struct NativeListView *view, struct Window *window, LONG index);

enum NativeListUpdate updateNativeList(struct NativeListView *view, struct Window *window,
	enum GameListEvent event, const struct GameRecord *edited)
{
	const char *search = nativeStringValue(view->search);
	struct GameListTransition change = changeGameList(&view->state, event, search, edited);
	if (!change.refresh)
		return NATIVE_LIST_UNCHANGED;
	if (change.reloadChoices && !refreshChoices(view, window))
		return NATIVE_LIST_ERROR;

	const struct GameListFilters filters = {
		.genre = sessionChoiceValue(&view->choices.genres, view->choices.genres.selected),
		.chipset = sessionChoiceValue(&view->choices.chipsets, view->choices.chipsets.selected),
		.group = view->groupIndex
	};
	setNativeAttribute(view->games, window, LISTBROWSER_Labels, ~0UL);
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
	ULONG column = nativeAttribute(view->games, LISTBROWSER_RelColumn, COL_NONE);
	if (column >= COLUMN_COUNT)
		return;

	BOOL reverse = column == view->sortColumn && view->sortDirection == LBMSORT_FORWARD;
	view->sortDirection = reverse ? LBMSORT_REVERSE : LBMSORT_FORWARD;
	view->sortColumn = column;
	sortNativeList(view, window);
}

enum NativeListClick clickNativeList(struct NativeListView *view, struct Window *window)
{
	ULONG relEvent = nativeAttribute(view->games, LISTBROWSER_RelEvent, 0);
	if (relEvent & LBRE_TITLECLICK)
	{
		sortByClickedColumn(view, window);
		return NATIVE_LIST_SORTED;
	}
	return relEvent & LBRE_DOUBLECLICK ? NATIVE_LIST_DOUBLE_CLICKED : NATIVE_LIST_SELECTED;
}

__attribute__((noinline))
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
	return text ? asciiUpper((unsigned char)text[0]) : 0;
}

BOOL moveNativeList(struct NativeListView *view, struct Window *window, enum NativeListMove move)
{
	ULONG selected = nativeAttribute(view->games, LISTBROWSER_Selected, ~0UL);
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
