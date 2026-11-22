#ifndef IGAME_NATIVE_LIST_VIEW_H
#define IGAME_NATIVE_LIST_VIEW_H

#include <stddef.h>

#include <exec/lists.h>
#include <intuition/classusr.h>

#include "gameList.h"

struct ColumnInfo;
struct Window;

/*
 * The game list, its filters, sort order and selection. The window layout creates the
 * gadgets from columns, rows, genreRows and chipsetLabels and stores them here. The genres
 * and chipsets gadgets stay NULL while the side panel is hidden.
 *
 * Functions that change the selection return TRUE when the window should show the newly
 * selected game. The caller owns presentation, such as the window title and preview.
 */
struct NativeListView
{
	Object *search, *group, *games, *genres, *chipsets;
	struct ColumnInfo *columns;
	struct List rows, genreRows, chipsetLabels;
	ULONG sortColumn, sortDirection;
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

/* Initialize before any cleanup path can call freeNativeList. Set searchOnEnter from settings. */
void initNativeList(struct NativeListView *view);
/* Before the window: build the initial rows, side panel choices and columns. */
BOOL buildNativeList(struct NativeListView *view, ULONG group, BOOL sidePanel);
/* After the window is disposed. The genre and chipset models stay with the caller. */
void freeNativeList(struct NativeListView *view);

/* Once the window is open: apply the current order, which starts as the reference's title order. */
void sortNativeList(struct NativeListView *view, struct Window *window);

slavesList *nativeListSelection(const struct NativeListView *view);
enum NativeListUpdate { NATIVE_LIST_ERROR, NATIVE_LIST_UNCHANGED, NATIVE_LIST_REFRESHED };
enum NativeListUpdate updateNativeList(struct NativeListView *view, struct Window *window,
	enum GameListEvent event, const slavesList *edited);

enum NativeListClick clickNativeList(struct NativeListView *view, struct Window *window);
BOOL moveNativeList(struct NativeListView *view, struct Window *window, enum NativeListMove move);

#endif
