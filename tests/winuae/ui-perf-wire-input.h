/* Private messages between the instrumented iGame and the input driver. */
#ifndef IGAME_UI_PERF_WIRE_H
#define IGAME_UI_PERF_WIRE_H

#include <exec/ports.h>

#define UI_PERF_PORT "iGame 68K test UI performance"
#define UI_PERF_PATH "SYS:ScanBench/UiGames/"
enum { UI_PERF_MAX_ROWS = 3000 };
enum UiPerfCommand { UI_PERF_STATE, UI_PERF_ROWS, UI_PERF_BEGIN, UI_PERF_END, UI_PERF_LIST_BOX };
enum UiPerfStage { UI_STARTUP, UI_SEARCH_1, UI_SEARCH_2, UI_GROUPS, UI_NAVIGATION, UI_STAGES };
enum UiPerfPicture { UI_NO_PICTURE, UI_DEFAULT_PICTURE, UI_GAME_PICTURE, UI_ICON_PICTURE };

struct UiPerfMessage
{
	struct Message message;
	ULONG command, stage;
	BOOL ok;
	ULONG rowCount, group;
	LONG selectedIndex;
	UWORD selectedId, picture;
	WORD searchX, searchY;
	WORD groupX, groupY;
	WORD listX, listY, listW, listH;
	ULONG listTop;
	char query[128];
	UWORD rows[UI_PERF_MAX_ROWS];
};

#endif
