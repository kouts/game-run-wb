/* Game rows, filters, sorting and selection for the native ReAction window. */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <clib/alib_protos.h>
#include <utility/hooks.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/listbrowser.h>
#include <proto/string.h>

#include "native_controls.h"
#include "native_locale.h"

#include "ascii_text.h"
#include "native_list_view.h"
#include "session_choices.h"
#include "library_games.h"
#include "text_utilities.h"

/* COL_NONE starts in title order. COL_RANK keeps the order the rows were listed in. */
enum { COL_TITLE, COL_YEAR, COL_PLAYERS, COLUMN_COUNT, COL_NONE = COLUMN_COUNT, COL_RANK };

/* MUI sorts titles with strcmp. ListBrowser already compares integer columns numerically.
 * The sort calls this for every comparison, so it takes the hook registers directly
 * instead of going through HookEntry, and needs no A4 because it reads no globals. */
static LONG compareTitles(struct Hook *hook __asm("a0"), Object *browser __asm("a2"),
	const struct LBSortMsg *message __asm("a1"))
{
	return textOrder(message->lbsm_DataA.Text, message->lbsm_DataB.Text);
}

static struct Hook titleCompare = { .h_Entry = (HOOKFUNC)compareTitles };

/* An unknown Year or Players is zero. Its cell keeps the integer for sorting and draws nothing. */
static LONG blankZero(struct Hook *hook __asm("a0"), struct Node *node __asm("a2"),
	const struct LBDrawMsg *message __asm("a1"))
{
	return message->lbdm_MethodID == LB_DRAW ? LBCB_OK : LBCB_UNKNOWN;
}

static struct Hook zeroBlank = { .h_Entry = (HOOKFUNC)blankZero };

static BOOL addGameRow(void *context, struct GameRecord *game, const char *title)
{
	/* The row borrows its numbers until it is detached, just as it borrows its title. */
	_Static_assert(sizeof(game->year) == sizeof(LONG), "ListBrowser integer width");
	_Static_assert(COL_TITLE == 0, "ListBrowser default column");
	struct List *rows = context;
	struct Node *row = AllocListBrowserNode(COLUMN_COUNT,
		LBNA_UserData, game,
		/* ListBrowser starts at column zero. Only formatted titles need a copy. */
		title == game->title || title == game->customTitle ? TAG_IGNORE : LBNCA_CopyText, TRUE,
		LBNCA_Text, title,
		LBNA_Column, COL_YEAR,
		LBNCA_Integer, &game->year,
		game->year ? TAG_IGNORE : LBNCA_RenderHook, &zeroBlank,
		LBNA_Column, COL_PLAYERS,
		LBNCA_Integer, &game->players,
		game->players ? TAG_DONE : LBNCA_RenderHook, &zeroBlank,
		TAG_DONE);
	if (!row)
		return FALSE;
	AddTail(rows, row);
	return TRUE;
}

static APTR selectedRowData(Object *browser)
{
	ULONG row = nativeAttribute(browser, LISTBROWSER_SelectedNode, 0);
	return row ? nativeRowData((struct Node *)row) : NULL;
}

static LONG rowIndexForData(const struct List *rows, const void *data)
{
	LONG index = 0;
	for (struct Node *row = rows->lh_Head; row->ln_Succ; row = row->ln_Succ, index++)
	{
		if (nativeRowData(row) == data)
			return index;
	}
	return -1;
}

static const char **buildChoiceLabels(const struct SessionChoiceList *choices,
	enum CatalogMessageId allMessage, const char *unsetValue, char *allCaption, char *unsetCaption)
{
	/* The first entry means All. The last terminates CHOOSER_LabelArray. */
	const char **labels = calloc(choices->count + 2, sizeof(*labels));
	if (!labels)
		return NULL;
	const char *unset = sessionUnsetChoiceLabel(choices, unsetValue,
		catalogMessage(GLMSG_GAME_GENRE_UNSPECIFIED), unsetCaption);
	labels[0] = sessionAllChoiceLabel(choices, catalogMessage(allMessage), unset, allCaption);
	for (size_t index = 1; index <= choices->count; index++)
	{
		const char *value = sessionChoiceValue(choices, index);
		labels[index] = strcmp(value, unsetValue) ? value : unset;
	}
	return labels;
}

BOOL prepareNativeListChoices(struct NativeListView *view)
{
	free(view->genreLabels);
	free(view->chipsetLabels);
	view->genreLabels = buildChoiceLabels(&view->choices.genres, GLMSG_LIBRARY_GENRE_ANY,
		canonicalGenre(""), view->allGenreCaption, view->unsetGenreCaption);
	view->chipsetLabels = buildChoiceLabels(&view->choices.chipsets, GLMSG_LIBRARY_CHIPSET_ANY,
		"", view->allChipsetCaption, view->unsetChipsetCaption);
	return view->genreLabels && view->chipsetLabels;
}

/* LabelArray can silently stop at the first node it cannot allocate. */
size_t nativeChooserLabelCount(Object *chooser)
{
	const struct List *labels = (const struct List *)nativeAttribute(chooser, CHOOSER_Labels, 0);
	if (!labels || labels == (const struct List *)~0UL)
		return 0;
	size_t count = 0;
	for (const struct Node *node = labels->lh_Head; node->ln_Succ; node = node->ln_Succ)
		count++;
	return count;
}

static BOOL refreshChoices(struct NativeListView *view, struct Window *window)
{
	/* Edits and reloads can change titles and which records the order borrows. */
	free(view->titleOrder);
	view->titleOrder = NULL;

	/* Detach both native lists before replacing session values or reusing the caption buffers. */
	setNativeAttribute(view->genreChooser, window, CHOOSER_Labels, ~0UL);
	setNativeAttribute(view->chipsets, window, CHOOSER_Labels, ~0UL);

	struct SessionChoices *choices = &view->choices;
	if (!refreshSessionChoices(choices, liveGameLibrary.first) || !prepareNativeListChoices(view))
		return FALSE;

	SetNativeAttrs(view->genreChooser, window,
		ValueTag(CHOOSER_LabelArray, view->genreLabels), ValueTag(CHOOSER_Selected, choices->genres.selected));
	SetNativeAttrs(view->chipsets, window,
		ValueTag(CHOOSER_LabelArray, view->chipsetLabels), ValueTag(CHOOSER_Selected, choices->chipsets.selected));
	return nativeChooserLabelCount(view->genreChooser) == choices->genres.count + 1 &&
		nativeChooserLabelCount(view->chipsets) == choices->chipsets.count + 1;
}

static void sortNativeList(struct NativeListView *view, struct Window *window)
{
	view->titleOrdered = FALSE;
	if (view->sortColumn == COL_RANK)
	{
		/* Hiding the arrow leaves its direction intact. If an edit freed the title order
		 * or allocation failed, keep the native sort when leaving Recently Played. */
		view->nativeTitleForward = view->nativeTitleForward && view->titleOrder;
		SetNativeAttrs(view->games, window, ValueTag(LISTBROWSER_SortColumn, -1),
			ValueTag(LISTBROWSER_Labels, &view->rows));
		return;
	}
	ULONG column = view->sortColumn < COLUMN_COUNT ? view->sortColumn : COL_TITLE;
	view->nativeTitleForward = column == COL_TITLE && view->sortDirection == LBMSORT_FORWARD;
	gadgetMethod(view->games, window, LBM_SORT, NULL, column,
		view->sortDirection, column == COL_TITLE ? &titleCompare : NULL);
}

static void attachNativeList(struct NativeListView *view, struct Window *window, BOOL presorted)
{
	if (presorted)
	{
		/* The arrow already points forward on Title. */
		SetNativeAttrs(view->games, window, ValueTag(LISTBROWSER_SortColumn, COL_TITLE),
			ValueTag(LISTBROWSER_Labels, &view->rows), ValueTag(LISTBROWSER_Selected, -1),
			FixedTag(Top));
		view->titleOrdered = TRUE;
		return;
	}
	SetNativeAttrs(view->games, NULL,
		ValueTag(LISTBROWSER_Labels, &view->rows), ValueTag(LISTBROWSER_Selected, -1),
		FixedTag(Top));
	sortNativeList(view, window);
}

void initNativeList(struct NativeListView *view)
{
	/* MUI starts in title order. The first click on any heading sorts forward. */
	view->nativeTitleForward = TRUE;
	view->sortColumn = COL_NONE;
	view->sortDirection = LBMSORT_FORWARD;
	newNativeList(&view->rows);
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
	static const CatalogSlot libraryMessages[LIBRARY_VIEW_COUNT] = {
		[LIBRARY_VIEW_ALL] = GLMSG_LIBRARY_VIEW_ALL,
		[LIBRARY_VIEW_FAVOURITES] = GLMSG_LIBRARY_VIEW_FAVOURITES,
		[LIBRARY_VIEW_RECENTLY_PLAYED] = GLMSG_LIBRARY_VIEW_LAST_PLAYED,
		[LIBRARY_VIEW_UNPLAYED] = GLMSG_LIBRARY_VIEW_NEVER_PLAYED,
		[LIBRARY_VIEW_HIDDEN] = GLMSG_LIBRARY_VIEW_HIDDEN
	};
	for (size_t index = 0; index < sizeof(libraryMessages) / sizeof(libraryMessages[0]); index++)
		view->libraryLabels[index] = catalogMessage(libraryMessages[index]);
	return TRUE;
}

void setNativeListGroup(struct NativeListView *view, ULONG group)
{
	BOOL wasHistory = view->groupIndex == LIBRARY_VIEW_RECENTLY_PLAYED;
	BOOL history = group == LIBRARY_VIEW_RECENTLY_PLAYED;
	if (history && !wasHistory)
	{
		view->librarySortColumn = view->sortColumn;
		view->librarySortDirection = view->sortDirection;
		view->sortColumn = COL_RANK;
	}
	else if (wasHistory && !history)
	{
		view->sortColumn = view->librarySortColumn;
		view->sortDirection = view->librarySortDirection;
	}
	view->groupIndex = group;
}

const char *nativeChoiceCaption(const struct NativeListView *view, enum NativeListChoice choice)
{
	if (choice == NATIVE_CHOICE_GROUP)
		return view->libraryLabels[view->groupIndex < LIBRARY_VIEW_COUNT ? view->groupIndex : LIBRARY_VIEW_ALL];
	if (choice == NATIVE_CHOICE_GENRE)
		return view->genreLabels[view->choices.genres.selected];
	return view->chipsetLabels[view->choices.chipsets.selected];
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
		setNativeListGroup(view, selected);
		return TRUE;
	}
	return chooseSessionValue(choice == NATIVE_CHOICE_CHIPSET ?
		&view->choices.chipsets : &view->choices.genres, selected);
}

void freeNativeList(struct NativeListView *view)
{
	free(view->titleOrder);
	if (view->columns)
		FreeLBColumnInfo(view->columns);
	if (ListBrowserBase)
		FreeListBrowserList(&view->rows);
	free(view->genreLabels);
	free(view->chipsetLabels);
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

/* Free the listed rows that no longer match and keep the others in place, as a rebuild would list them. */
static void narrowNativeList(struct NativeListView *view, struct Window *window)
{
	/* A kept row would stay highlighted. */
	setNativeAttribute(view->games, window, LISTBROWSER_Selected, ~0UL);
	BOOL detached = FALSE;
	for (struct Node *row = view->rows.lh_Head, *next; (next = row->ln_Succ); row = next)
	{
		char buffer[GAME_TITLE_CAPACITY];
		if (gameMatchesQuery(&view->state, gameListTitle(nativeRowData(row), buffer, sizeof(buffer))))
			continue;
		if (!detached)
			setNativeAttribute(view->games, window, LISTBROWSER_Labels, ~0UL);
		detached = TRUE;
		Remove(row);
		FreeListBrowserNode(row);
	}
	if (detached)
		attachNativeList(view, window, TRUE);
	else
		SetNativeAttrs(view->games, window, FixedTag(Top));
}

enum NativeListUpdate updateNativeList(struct NativeListView *view, struct Window *window,
	enum GameListEvent event, const char *search, const struct GameRecord *edited)
{
	struct GameListTransition change = changeGameList(&view->state, event, search, edited);
	if (!change.refresh)
		return NATIVE_LIST_UNCHANGED;
	/* An icon edit leaves every title and choice intact. A native sort, however, can change
	 * the order of ties on a rebuild. Only reuse rows already in the library's title order. */
	if (event == GAME_LIST_TOOLTYPES && view->titleOrdered && edited && nativeListSelection(view) == edited)
	{
		/* Reproduce a fresh attachment followed by reselecting the edited game. */
		LONG index = nativeAttribute(view->games, LISTBROWSER_Selected, ~0UL);
		SetNativeAttrs(view->games, window, ValueTag(LISTBROWSER_Selected, -1), FixedTag(Top));
		selectNativeRow(view->games, window, index);
		goto refreshed;
	}
	if (change.reloadChoices && !refreshChoices(view, window))
		return NATIVE_LIST_ERROR;
	if (change.narrows && view->titleOrdered)
	{
		narrowNativeList(view, window);
		goto refreshed;
	}

	view->titleOrdered = FALSE;
	setNativeAttribute(view->games, window, LISTBROWSER_Labels, ~0UL);
	FreeListBrowserList(&view->rows);
	/* Use the native sort when it needs to restore the forward Title arrow. */
	BOOL presorted = view->nativeTitleForward && view->sortDirection == LBMSORT_FORWARD &&
		(view->sortColumn == COL_NONE || view->sortColumn == COL_TITLE) &&
		view->groupIndex != LIBRARY_VIEW_RECENTLY_PLAYED;
	if (presorted && !view->titleOrder)
		view->titleOrder = orderGameTitles(liveGameLibrary.first, &view->titleOrderCount);
	presorted = presorted && view->titleOrder;
	const struct GameListFilters filters = {
		.genre = sessionChoiceValue(&view->choices.genres, view->choices.genres.selected),
		.chipset = sessionChoiceValue(&view->choices.chipsets, view->choices.chipsets.selected),
		.group = view->groupIndex,
		.order = presorted ? view->titleOrder : NULL, .orderCount = view->titleOrderCount
	};
	struct GameListRows built = visitGameList(&view->state, &filters, liveGameLibrary.first, change.reselect,
		addGameRow, &view->rows);
	if (!built.complete)
		return NATIVE_LIST_ERROR;
	attachNativeList(view, window, presorted);
	if (built.selected)
	{
		LONG index = rowIndexForData(&view->rows, built.selected);
		if (index >= 0)
			selectNativeRow(view->games, window, index);
	}
refreshed:
	return NATIVE_LIST_REFRESHED;
}

BOOL nativeListMovesFirst(const struct NativeListView *view, const struct GameRecord *game)
{
	struct Node *first = view->rows.lh_Head;
	return view->sortColumn == COL_RANK && (!first->ln_Succ || nativeRowData(first) != game);
}

BOOL removeNativeRow(struct NativeListView *view, struct Window *window, const struct GameRecord *game)
{
	/* Without a window this draws nothing. The refresh below, or the caller's new list, shows the change. */
	setNativeAttribute(view->games, NULL, LISTBROWSER_Selected, ~0UL);
	for (struct Node *row = view->rows.lh_Head; row->ln_Succ; row = row->ln_Succ)
		if (nativeRowData(row) == game)
		{
			/* Nonzero when the node was removed and freed. */
			if (!gadgetMethod(view->games, window, LBM_REMNODE, NULL, row))
				return FALSE;
			/* LBM_REMNODE can leave the removed row drawn. Draw the remaining rows at the same scroll. */
			RefreshGList((struct Gadget *)view->games, window, NULL, 1);
			return TRUE;
		}
	return FALSE;
}

static void sortByClickedColumn(struct NativeListView *view, struct Window *window)
{
	ULONG column = nativeAttribute(view->games, LISTBROWSER_RelColumn, COL_NONE);
	if (column >= COLUMN_COUNT)
		return;

	/* The first Title click asks for the forward order already attached. */
	if (column == COL_TITLE && view->sortColumn == COL_NONE && view->titleOrdered)
	{
		view->sortColumn = COL_TITLE;
		return;
	}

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
void selectNativeRow(Object *browser, struct Window *window, LONG index)
{
	SetNativeAttrs(browser, window,
		ValueTag(LISTBROWSER_Selected, index), ValueTag(LISTBROWSER_MakeVisible, index));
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
			for (LONG next = index + 1; (row = row->ln_Succ)->ln_Succ; next++)
				if (rowInitial(row) != initial)
				{
					index = next;
					break;
				}
		}
		else if (move == NATIVE_LIST_PREVIOUS_INITIAL)
		{
			/* The first row of the run before this one. */
			int initial = rowInitial(row);
			BOOL crossed = FALSE;
			for (LONG previous = index - 1; previous >= 0; previous--)
			{
				row = row->ln_Pred;
				int before = rowInitial(row);
				if (before != initial)
				{
					if (crossed)
						break;
					crossed = TRUE;
					initial = before;
				}
				if (crossed)
					index = previous;
			}
		}
	}
	selectNativeRow(view->games, window, index);
	return (ULONG)index != selected;
}
