/* Private messages between the instrumented GameLaunch and the input driver. */
#ifndef UI_PERF_WIRE_H
#define UI_PERF_WIRE_H

#include <exec/ports.h>

/* Retained probe binaries and drivers share this port name. */
#define UI_PERF_PORT "GameLaunch test UI performance"
#define UI_PERF_PATH "SYS:ScanBench/UiLibrary/"
enum { UI_PERF_MAX_ROWS = 3000, UI_STARTUP_MAX_ROWS = 5000 };
enum UiPerfCommand {
	UI_PERF_STATE, UI_PERF_ROWS, UI_PERF_BEGIN, UI_PERF_END, UI_PERF_LIST_BOX, UI_PERF_RESIZE,
	UI_PERF_ATTACHED_ROWS, UI_PERF_LAUNCH_PREVIEW, UI_PERF_LIVE_RECORDS
};
enum UiPerfRowCapture {
	UI_CAPTURE_STARTUP, UI_CAPTURE_FAVOURITES, UI_CAPTURE_SEARCH, UI_CAPTURE_RESTORED
};
enum UiPerfStage {
	UI_STARTUP, UI_SEARCH_1, UI_SEARCH_2, UI_GROUPS, UI_NAVIGATION, UI_FIRST_PREVIEW, UI_LAYOUT, UI_STAGES
};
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
	/* Compact windows show a Library chooser; wide windows show the top of the Library list. */
	UWORD compact;
	WORD groupX, groupY;
	/* UI_PERF_RESIZE asks for this outer size; a zero width asks for the window minimum. */
	WORD windowW, windowH;
	WORD listX, listY, listW, listH;
	ULONG listTop;
	char query[128];
	char pending[128];
	UWORD rows[UI_PERF_MAX_ROWS];
};

#endif
