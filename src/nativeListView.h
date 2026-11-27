#ifndef GAMELAUNCH_NATIVE_LIST_VIEW_H
#define GAMELAUNCH_NATIVE_LIST_VIEW_H

#include <stddef.h>

#include <exec/lists.h>
#include <intuition/classusr.h>

#include "gameList.h"
#include "sessionChoices.h"

struct ColumnInfo;
struct Window;

/*
 * The game list, its filters, sort order and selection. The window layout creates the
 * gadgets from columns, rows, genreRows, genreLabels, libraryRows and chipsetLabels and
 * stores them here.
 *
 * groupIndex and the selected choice values are the canonical filters. The wide layout shows them
 * in the library and genres ListBrowsers, and the compact layout in the group and
 * genreChooser choosers. The choice gadgets of the inactive layout are NULL. Showing a
 * layout pushes the canonical filters into its gadgets without rebuilding the rows.
 *
 * Functions that change the selection return TRUE when the window should show the newly
 * selected game. The caller owns presentation, such as the window title and preview.
 */
struct NativeListView
{
	Object *search, *games, *chipsets;
	Object *library, *genres;     /* Wide sidebar ListBrowsers. */
	Object *group, *genreChooser; /* Compact choosers. */
	struct ColumnInfo *columns;
	const char *libraryLabels[LIBRARY_VIEW_COUNT + 1];
	struct List rows, genreRows, genreLabels, libraryRows, chipsetLabels;
	char unsetGenreCaption[CHOICE_CAPTION_SIZE], allGenreCaption[CHOICE_CAPTION_SIZE];
	char allChipsetCaption[CHOICE_CAPTION_SIZE];
	ULONG sortColumn, sortDirection;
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

/* Initialize before any cleanup path can call freeNativeList. Set searchOnEnter from settings. */
void initNativeList(struct NativeListView *view, ULONG groupIndex);
/*
 * Allocate the column information and the static library rows before constructing the window.
 * Year and Players get fixed pixel widths, and Title takes the remaining width.
 */
BOOL allocateNativeListColumns(struct NativeListView *view, WORD yearWidth, WORD playersWidth);
/* Prepare and, once loaded, activate the incoming genre control before attaching it. */
BOOL prepareNativeListChoices(struct NativeListView *view, BOOL compact, BOOL libraryLoaded);
const char *nativeGenreLabel(const struct NativeListView *view, const char *value);
/* Push the canonical filters into the visible choice gadgets. No rows are rebuilt. */
void showNativeListChoices(struct NativeListView *view, struct Window *window);
/* After the window and its gadgets are disposed. */
void freeNativeList(struct NativeListView *view);

struct GameRecord *nativeListSelection(const struct NativeListView *view);
ULONG nativeListCount(const struct NativeListView *view);
enum NativeListUpdate { NATIVE_LIST_ERROR, NATIVE_LIST_UNCHANGED, NATIVE_LIST_REFRESHED };
enum NativeListUpdate updateNativeList(struct NativeListView *view, struct Window *window,
	enum GameListEvent event, const struct GameRecord *edited);
/* Read a user change from a choice gadget. Returns FALSE when the canonical filter is unchanged. */
BOOL chooseNativeListFilter(struct NativeListView *view, enum NativeListChoice choice);

enum NativeListClick clickNativeList(struct NativeListView *view, struct Window *window);
BOOL moveNativeList(struct NativeListView *view, struct Window *window, enum NativeListMove move);

#endif
