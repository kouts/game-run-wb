#ifndef NATIVE_LIST_VIEW_H
#define NATIVE_LIST_VIEW_H

#include <stddef.h>

#include <exec/lists.h>
#include <intuition/classusr.h>

#include "game_list.h"
#include "session_choices.h"

struct ColumnInfo;
struct Window;

/*
 * The game list, its filters, sort order and selection. The window layout creates the
 * gadgets from columns, game rows and chooser labels and stores them here.
 * groupIndex and the selected choice values are the canonical filters.
 *
 * Functions that change the selection return TRUE when the window should show the newly
 * selected game. The caller owns presentation, such as the window title and preview.
 */
struct NativeListView
{
	Object *search, *games, *group, *genreChooser, *chipsets;
	struct ColumnInfo *columns;
	const char *libraryLabels[LIBRARY_VIEW_COUNT + 1];
	struct List rows;
	/* The view owns both arrays. Entries borrow catalog text, session values or the captions below. */
	const char **genreLabels, **chipsetLabels;
	char unsetGenreCaption[CHOICE_CAPTION_SIZE], allGenreCaption[CHOICE_CAPTION_SIZE];
	char unsetChipsetCaption[CHOICE_CAPTION_SIZE], allChipsetCaption[CHOICE_CAPTION_SIZE];
	/* The gadget's sort arrow points forward on Title, as it does before the first sort. */
	BOOL nativeTitleForward;
	/* The attached rows are complete and follow titleOrder. A native sort can order equal titles differently. */
	BOOL titleOrdered;
	/* Borrows the library records until an edit or reload changes the order. */
	struct GameRecord **titleOrder;
	size_t titleOrderCount;
	ULONG sortColumn, sortDirection;
	/* The library's sort while Recently Played shows its own order or a temporary header sort. */
	ULONG librarySortColumn, librarySortDirection;
	ULONG groupIndex;
	struct SessionChoices choices;
	struct GameListState state;
};

enum NativeListMove
{
	NATIVE_LIST_UP,
	NATIVE_LIST_DOWN,
	NATIVE_LIST_NEXT_INITIAL,
	NATIVE_LIST_PREVIOUS_INITIAL
};

enum NativeListClick
{
	NATIVE_LIST_SORTED,
	NATIVE_LIST_SELECTED,
	NATIVE_LIST_DOUBLE_CLICKED
};

enum NativeListChoice { NATIVE_CHOICE_GROUP, NATIVE_CHOICE_GENRE, NATIVE_CHOICE_CHIPSET };

/* Start with a zeroed view. Initialize the lists before any cleanup path can call
 * freeNativeList. The startup settings supply groupIndex and searchOnEnter. */
void initNativeList(struct NativeListView *view);
/*
 * Allocate the column information and the library chooser labels before constructing the window.
 * Year and Players get fixed pixel widths, and Title takes the remaining width.
 */
BOOL allocateNativeListColumns(struct NativeListView *view, WORD yearWidth, WORD playersWidth);
/* Prepare labels for both filters before constructing the choosers or after a reload. */
BOOL prepareNativeListChoices(struct NativeListView *view);
size_t nativeChooserLabelCount(Object *chooser);
/* After the window and its gadgets are disposed. */
void freeNativeList(struct NativeListView *view);

struct GameRecord *nativeListSelection(const struct NativeListView *view);
ULONG nativeListCount(const struct NativeListView *view);
enum NativeListUpdate { NATIVE_LIST_ERROR, NATIVE_LIST_UNCHANGED, NATIVE_LIST_REFRESHED };
/* search is the Search text to apply, read from the field or a snapshot taken before a key. */
enum NativeListUpdate updateNativeList(struct NativeListView *view, struct Window *window,
	enum GameListEvent event, const char *search, const struct GameRecord *edited);
/* Choose a view without refreshing. Recently Played starts newest first on each entry, and leaving it
 * restores the library's sort order. */
void setNativeListGroup(struct NativeListView *view, ULONG group);
/* Whether Recently Played lists its own order and game is not yet in the first row. A temporary header
 * sort does not depend on the order of play. */
BOOL nativeListMovesFirst(const struct NativeListView *view, const struct GameRecord *game);
/* Take a game's row out of the list in place, keeping the rows around it in view. No row stays selected.
 * FALSE when the row was not found or listbrowser.gadget could not remove it. */
BOOL removeNativeRow(struct NativeListView *view, struct Window *window, const struct GameRecord *game);
/* The caption a chooser shows for its selected choice, including any collision marker. */
const char *nativeChoiceCaption(const struct NativeListView *view, enum NativeListChoice choice);
/* Read a user change from a choice gadget. Returns FALSE when the canonical filter is unchanged. */
BOOL chooseNativeListFilter(struct NativeListView *view, enum NativeListChoice choice);

enum NativeListClick clickNativeList(struct NativeListView *view, struct Window *window);
/* Select and show the row the move reaches. FALSE when the selection stayed, as at either end. */
BOOL moveNativeList(struct NativeListView *view, struct Window *window, enum NativeListMove move);
void selectNativeRow(Object *browser, struct Window *window, LONG index);

#endif
