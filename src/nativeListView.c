/* Game rows, filters, sorting and selection for the native ReAction window. */

#include <stdint.h>
#include <stdlib.h>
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
#include "textUtilities.h"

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
	struct List *rows = context;
	struct Node *row = AllocListBrowserNode(COLUMN_COUNT,
		LBNA_UserData, game,
		LBNA_Column, COL_TITLE,
		/* Only the per-game title fields outlive this callback. */
		LBNCA_CopyText, title != game->title && title != game->customTitle,
		LBNCA_Text, title,
		LBNA_Column, COL_YEAR,
		LBNCA_Integer, &game->year,
		LBNCA_RenderHook, game->year ? NULL : &zeroBlank,
		LBNA_Column, COL_PLAYERS,
		LBNCA_Integer, &game->players,
		LBNCA_RenderHook, game->players ? NULL : &zeroBlank,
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
	/* Edits and reloads can change titles and which records the order borrows. */
	free(view->titleOrder);
	view->titleOrder = NULL;
	view->titleOrderPending = TRUE;

	/* Chooser labels can borrow text from the model. Release them before replacing it. */
	setNativeAttribute(view->genreChooser, window, CHOOSER_Labels, ~0UL);
	setNativeAttribute(view->chipsets, window, CHOOSER_Labels, ~0UL);
	freeChooserLabels(&view->genreLabels);
	freeChooserLabels(&view->chipsetLabels);

	struct SessionChoices *choices = &view->choices;
	if (!refreshSessionChoices(choices, liveGameLibrary.first) || !prepareNativeListChoices(view))
		return FALSE;

	SetNativeAttrs(view->genreChooser, window,
		ValueTag(CHOOSER_Labels, &view->genreLabels), ValueTag(CHOOSER_Selected, choices->genres.selected));
	SetNativeAttrs(view->chipsets, window,
		ValueTag(CHOOSER_Labels, &view->chipsetLabels), ValueTag(CHOOSER_Selected, choices->chipsets.selected));
	return TRUE;
}

static void sortNativeList(struct NativeListView *view, struct Window *window)
{
	view->nativeTitleForward = FALSE;
	if (view->sortColumn == COL_RANK)
	{
		/* No column holds this order, so none shows a sort arrow. Attaching the rows again draws them. */
		SetNativeAttrs(view->games, window, ValueTag(LISTBROWSER_SortColumn, -1),
			ValueTag(LISTBROWSER_Labels, &view->rows));
		return;
	}
	ULONG column = view->sortColumn < COLUMN_COUNT ? view->sortColumn : COL_TITLE;
	view->nativeTitleForward = column == COL_TITLE && view->sortDirection == LBMSORT_FORWARD;
	DoGadgetMethod((struct Gadget *)view->games, window, NULL, LBM_SORT, NULL, column,
		view->sortDirection, column == COL_TITLE ? &titleCompare : NULL);
}

/* Each key points at the text already held by its detached node, including the
 * ListBrowser-owned copy of a formatted instance title. */
struct OpeningRow
{
	struct Node *node;
	const char *title;
	struct OpeningRow *next;
};

/* Forward LBM_SORT keeps equal display titles in input order. Merge the left side first on ties. */
static struct OpeningRow *sortOpeningRows(struct OpeningRow *rows, size_t count)
{
	if (count == 1)
	{
		rows->next = NULL;
		return rows;
	}
	size_t half = count / 2;
	struct OpeningRow *a = sortOpeningRows(rows, half);
	struct OpeningRow *b = sortOpeningRows(rows + half, count - half);
	struct OpeningRow *head, **tail = &head;
	while (a && b)
	{
		if (textOrder(a->title, b->title) <= 0)
		{
			*tail = a;
			a = a->next;
		}
		else
		{
			*tail = b;
			b = b->next;
		}
		tail = &(*tail)->next;
	}
	*tail = a ? a : b;
	return head;
}

/* Leave the original list intact for LBM_SORT if we cannot build the temporary index. */
static BOOL presortTitleRows(struct List *rows)
{
	size_t count = 0;
	for (struct Node *node = rows->lh_Head; node->ln_Succ; node = node->ln_Succ)
		count++;
	if (count < 2 || count > SIZE_MAX / sizeof(struct OpeningRow))
		return FALSE;
	struct OpeningRow *index = malloc(count * sizeof(*index));
	if (!index)
		return FALSE;

	struct OpeningRow *entry = index;
	for (struct Node *node = rows->lh_Head; node->ln_Succ; node = node->ln_Succ)
	{
		ULONG title = 0;
		GetListBrowserNodeAttrs(node, LBNA_Column, COL_TITLE, LBNCA_Text, &title, TAG_DONE);
		if (!title)
		{
			free(index);
			return FALSE;
		}
		entry->node = node;
		entry->title = (const char *)title;
		entry++;
	}
	entry = sortOpeningRows(index, count);
	NewList(rows);
	for (; entry; entry = entry->next)
		AddTail(rows, entry->node);
	free(index);
	return TRUE;
}

static void attachNativeList(struct NativeListView *view, struct Window *window, BOOL presorted)
{
	BOOL opening = view->opening;
	view->opening = FALSE;
	if (presorted || (opening && view->sortColumn == COL_NONE && presortTitleRows(&view->rows)))
	{
		/* The native Title arrow defaults to forward. Keep COL_NONE so the first
		 * header click still requests a forward sort. */
		view->nativeTitleForward = TRUE;
		SetNativeAttrs(view->games, window, ValueTag(LISTBROWSER_SortColumn, COL_TITLE),
			ValueTag(LISTBROWSER_Labels, &view->rows), ValueTag(LISTBROWSER_Selected, -1),
			FixedTag(Top));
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
	view->opening = TRUE;
	view->titleOrderPending = TRUE;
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
	BOOL genre = choice == NATIVE_CHOICE_GENRE;
	const struct List *labels = genre ? &view->genreLabels : &view->chipsetLabels;
	ULONG selected = genre ? view->choices.genres.selected : view->choices.chipsets.selected;
	ULONG text = 0;
	for (struct Node *label = labels->lh_Head; label->ln_Succ; label = label->ln_Succ)
		if (!selected--)
		{
			GetChooserNodeAttrs(label, CNA_Text, &text, TAG_DONE);
			break;
		}
	return text ? (const char *)text : "";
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

enum NativeListUpdate updateNativeList(struct NativeListView *view, struct Window *window,
	enum GameListEvent event, const char *search, const struct GameRecord *edited)
{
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
	/* Use the native sort when it needs to restore the forward Title arrow. */
	BOOL forwardTitle = (view->opening || view->nativeTitleForward) &&
		view->sortDirection == LBMSORT_FORWARD &&
		(view->sortColumn == COL_NONE || view->sortColumn == COL_TITLE) &&
		filters.group != LIBRARY_VIEW_RECENTLY_PLAYED;
	if (forwardTitle && view->titleOrderPending)
	{
		view->titleOrderPending = FALSE;
		view->titleOrder = savedTitleOrder(liveGameLibrary.first, &view->titleOrderCount);
		if (view->titleOrder)
			liveGameLibrary.verifiedTitleRankCount = view->titleOrderCount;
	}
	BOOL presorted = forwardTitle && view->titleOrder != NULL;
	struct GameListRows built = presorted
		? visitOrderedGameList(&view->state, &filters, view->titleOrder, view->titleOrderCount,
			change.reselect, addGameRow, &view->rows)
		: visitGameList(&view->state, &filters, liveGameLibrary.first, change.reselect, addGameRow, &view->rows);
	if (!built.complete)
		return NATIVE_LIST_ERROR;
	attachNativeList(view, window, presorted);
	if (built.selected)
	{
		LONG index = rowIndexForData(&view->rows, built.selected);
		if (index >= 0)
			selectNativeRow(view->games, window, index);
	}
	return NATIVE_LIST_REFRESHED;
}

BOOL nativeListMovesFirst(const struct NativeListView *view, const struct GameRecord *game)
{
	struct Node *first = view->rows.lh_Head;
	return view->sortColumn == COL_RANK && (!first->ln_Succ || nativeRowData(first) != game);
}

BOOL removeNativeRow(struct NativeListView *view, struct Window *window, const struct GameRecord *game)
{
	setNativeAttribute(view->games, window, LISTBROWSER_Selected, ~0UL);
	for (struct Node *row = view->rows.lh_Head; row->ln_Succ; row = row->ln_Succ)
		if (nativeRowData(row) == game)
		{
			/* Nonzero when the node was removed and freed. */
			if (!DoGadgetMethod((struct Gadget *)view->games, window, NULL, LBM_REMNODE, NULL, row))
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
	selectNativeRow(view->games, window, index);
	return (ULONG)index != selected;
}
