#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include <dos/dostags.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>

#include "gameLaunch.h"
#include "repository.h"
#include "strfuncs.h"

enum { GAME = 1, LOADER, INPUT, OUTPUT, DRAWER };
static const char path[] = "Games:Fixture Drawer/Tool*\"name";
static BOOL missing, haveLoader, cannotResolvePath;
static LONG exitStatus;
static char command[128], events[16];
static unsigned int eventCount, locks;
static BPTR currentDrawer;
struct Library { int marker; };
static struct Library dos;
struct Library *IconBase;

static void record(char event)
{
	assert(eventCount < sizeof(events) - 1);
	events[eventCount++] = event;
	events[eventCount] = '\0';
}

BPTR Lock(const char *name, LONG mode)
{
	assert(mode == SHARED_LOCK);
	if (!strcmp(name, path) && !missing)
	{
		locks++;
		return GAME;
	}
	if (haveLoader && (!strcmp(name, "C:WBLoad") || !strcmp(name, "C:WBRun")))
	{
		locks++;
		return LOADER;
	}
	assert(!strcmp(name, "C:WBRun") || !strcmp(name, "C:WBLoad") || !strcmp(name, path));
	return 0;
}

void UnLock(BPTR lock)
{
	assert(locks > 0 && lock != 0);
	locks--;
}

BPTR ParentDir(BPTR lock)
{
	assert(lock == GAME);
	locks++;
	return DRAWER;
}

BPTR CurrentDir(BPTR drawer)
{
	BPTR previous = currentDrawer;
	currentDrawer = drawer;
	return previous;
}

BOOL NameFromLock(BPTR lock, char *out, LONG size)
{
	assert(lock == GAME);
	return !cannotResolvePath && strlcpy(out, path, size) < size;
}

BPTR Input(void) { return INPUT; }
BPTR Output(void) { return OUTPUT; }
BPTR Open(const char *name, LONG mode) { assert(0); (void)name; (void)mode; return 0; }
BOOL Close(BPTR file) { assert(0); (void)file; return FALSE; }

struct Library *OpenLibrary(const char *name, ULONG version)
{
	assert(!strcmp(name, "dos.library") && version == 47);
	return &dos;
}

void CloseLibrary(struct Library *library) { assert(library == &dos); }

LONG SystemTagList(const char *text, const struct TagItem *tags)
{
	assert(tags[0].ti_Tag == SYS_Input && tags[0].ti_Data == INPUT);
	assert(tags[1].ti_Tag == SYS_Output && tags[1].ti_Data == OUTPUT);
	assert(tags[2].ti_Tag == TAG_DONE);
	assert(haveLoader ? currentDrawer == 0 : currentDrawer == DRAWER);
	assert(strlcpy(command, text, sizeof(command)) < (int)sizeof(command));
	record('D');
	return exitStatus;
}

BOOL Execute(const char *text, BPTR in, BPTR out)
{
	assert(0);
	(void)text;
	(void)in;
	(void)out;
	return FALSE;
}

BOOL isSlaveFile(const char *name) { assert(!strcmp(name, path)); return FALSE; }
BOOL isNumeric(const char *text) { assert(0); (void)text; return FALSE; }
const char *FilePart(const char *name) { assert(0); return name; }
void *AllocDosObject(ULONG type, void *tags) { assert(0); (void)type; return tags; }
void FreeDosObject(ULONG type, void *data) { assert(0); (void)type; (void)data; }
BOOL Examine(BPTR lock, struct FileInfoBlock *info) { assert(0); (void)lock; (void)info; return FALSE; }
BOOL ExNext(BPTR lock, struct FileInfoBlock *info) { assert(0); (void)lock; (void)info; return FALSE; }
struct DiskObject *GetDiskObject(const char *name) { assert(0); (void)name; return NULL; }
void FreeDiskObject(struct DiskObject *icon) { assert(0); (void)icon; }
STRPTR FindToolType(STRPTR *values, const char *name) { assert(0); (void)values; (void)name; return NULL; }
BOOL MatchToolValue(const char *value, const char *name) { assert(0); (void)value; (void)name; return FALSE; }

static void saveStats(void *context)
{
	const slavesList *game = context;
	assert(game->last_played == 1 && game->times_played == 5);
	record('S');
}

static void setBusy(void *context, BOOL busy)
{
	const slavesList *game = context;
	assert(game->last_played == 1);
	record(busy ? 'B' : 'C');
}

static void checkLaunch(BOOL deferred, enum GameLaunchStatus status, const char *sequence,
	const char *expectedCommand)
{
	slavesList game = { .times_played = deferred ? INT_MAX : 4 };
	strcpy(game.path, path);
	const struct GameLaunchHooks hooks = { saveStats, setBusy, &game };
	command[0] = events[0] = '\0';
	eventCount = 0;
	const struct GameLaunchResult actual = launchNativeGame(&game, deferred, &hooks);
	BOOL dispatched = status == GAME_LAUNCH_SUCCEEDED || status == GAME_LAUNCH_FAILED;
	assert(actual.status == status);
	assert(actual.saveOnExit == (deferred && dispatched));
	assert(game.last_played == dispatched);
	assert(game.times_played == (deferred ? INT_MAX : 4 + dispatched));
	assert(!strcmp(events, sequence) && !strcmp(command, expectedCommand));
	assert(locks == 0 && currentDrawer == 0);
}

int main(void)
{
	missing = TRUE;
	checkLaunch(FALSE, GAME_LAUNCH_MISSING, "", "");
	missing = FALSE;
	cannotResolvePath = TRUE;
	checkLaunch(FALSE, GAME_LAUNCH_UNAVAILABLE, "", "");
	cannotResolvePath = FALSE;
	haveLoader = TRUE;
	checkLaunch(FALSE, GAME_LAUNCH_SUCCEEDED, "SBDC", "C:WBLoad \"Games:Fixture Drawer/Tool***\"name\"");
	exitStatus = 10;
	haveLoader = FALSE;
	checkLaunch(TRUE, GAME_LAUNCH_FAILED, "BDC", "Run >NIL: \"Games:Fixture Drawer/Tool***\"name\"");
	puts("PASS: missing launch, command quoting, stats timing and failed dispatch cleanup");
	return 0;
}
