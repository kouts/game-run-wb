#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include <dos/dostags.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>

#include "game_list.h"
#include "launch.h"
#include "repository.h"
#include "text_utilities.h"

enum { GAME = 1, LOADER, INPUT, OUTPUT, DRAWER, NIL_INPUT, CALLER_DRAWER };
static const char path[] = "Games:Fixture Drawer/Tool*\"name";
static const char slavePath[] = "Games:Fixture Drawer/Agony Demo.slave";
enum IconFixture { NO_MATCHING_ICON, MATCHING_ICON, INVALID_TOOLTYPE };
enum InputFixture { SHELL_INPUT, OPEN_NIL, NO_INPUT };
static enum IconFixture iconFixture;
static enum InputFixture inputFixture;
static BOOL missing, haveLoader, cannotResolvePath;
static LONG exitStatus;
static char command[128], events[16];
static unsigned int eventCount, locks, openIcons;
static BPTR currentDrawer;
static BOOL infoAllocated, nilOpen;
static struct FileInfoBlock drawerInfo;
static STRPTR wrongTools[] = { "SLAVE=Other.slave", "CUSTOM1=99", NULL };
static STRPTR gameTools[] = { "SLAVE=agony demo.slave", "IM1=image", "IM2=image",
	"(NOCACHE)", "PRELOAD", "CUSTOM1=$10", "CUSTOM2=Soft * audio", NULL };
static STRPTR invalidTools[] = { "SLAVE=Agony Demo.slave", "CUSTOM1=bad\nvalue", NULL };
static struct DiskObject wrongIcon = { .do_ToolTypes = wrongTools }, gameIcon;
struct Library { int marker; };
static struct Library icon;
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
	if (!strcmp(name, path) || !strcmp(name, slavePath))
	{
		if (missing)
			return 0;
		locks++;
		return GAME;
	}
	if (haveLoader && (!strcmp(name, "C:WBLoad") || !strcmp(name, "C:WBRun")))
	{
		locks++;
		return LOADER;
	}
	assert(!strcmp(name, "C:WBRun") || !strcmp(name, "C:WBLoad"));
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
	return !cannotResolvePath && copyText(out, path, size) < size;
}

BPTR Input(void) { return inputFixture == SHELL_INPUT ? INPUT : 0; }
BPTR Output(void) { return OUTPUT; }

BPTR Open(const char *name, LONG mode)
{
	assert(inputFixture != SHELL_INPUT && !nilOpen);
	assert(!strcmp(name, "NIL:") && mode == MODE_OLDFILE);
	nilOpen = inputFixture == OPEN_NIL;
	return nilOpen ? NIL_INPUT : 0;
}

BOOL Close(BPTR file)
{
	assert(file == NIL_INPUT && nilOpen);
	nilOpen = FALSE;
	return TRUE;
}

LONG SystemTagList(const char *text, const struct TagItem *tags)
{
	assert(inputFixture != NO_INPUT);
	assert(tags[0].ti_Tag == SYS_Input && tags[0].ti_Data == (nilOpen ? NIL_INPUT : INPUT));
	assert(tags[1].ti_Tag == SYS_Output && tags[1].ti_Data == OUTPUT);
	assert(tags[2].ti_Tag == TAG_DONE);
	assert(currentDrawer == (haveLoader ? CALLER_DRAWER : DRAWER));
	assert(copyText(command, text, sizeof(command)) < (int)sizeof(command));
	record('D');
	return exitStatus;
}

BOOL isSlaveFile(const char *name)
{
	assert(!strcmp(name, path) || !strcmp(name, slavePath));
	return !strcmp(name, slavePath);
}

const char *FilePart(const char *name)
{
	assert(!strcmp(name, slavePath));
	return strrchr(name, '/') + 1;
}

void *AllocDosObject(ULONG type, void *tags)
{
	assert(type == DOS_FIB && !tags && !infoAllocated);
	infoAllocated = TRUE;
	return &drawerInfo;
}

void FreeDosObject(ULONG type, void *data)
{
	assert(type == DOS_FIB && data == &drawerInfo && infoAllocated);
	infoAllocated = FALSE;
}

BOOL Examine(BPTR lock, struct FileInfoBlock *info)
{
	assert(lock == DRAWER && currentDrawer == DRAWER && info == &drawerInfo && infoAllocated);
	info->next = 0;
	return TRUE;
}

BOOL ExNext(BPTR lock, struct FileInfoBlock *info)
{
	static const char *const entries[] = { "ReadMe", "Other.info", "Play Agony.INFO" };
	assert(lock == DRAWER && info == &drawerInfo && infoAllocated);
	if (info->next == sizeof(entries) / sizeof(*entries))
		return FALSE;
	strcpy(info->fib_FileName, entries[info->next++]);
	info->fib_DirEntryType = ST_FILE;
	return TRUE;
}

struct DiskObject *GetDiskObject(const char *name)
{
	assert(currentDrawer == DRAWER);
	if (!strcmp(name, "Other"))
	{
		openIcons++;
		return &wrongIcon;
	}
	assert(!strcmp(name, "Play Agony"));
	if (iconFixture == NO_MATCHING_ICON)
		return NULL;
	gameIcon.do_ToolTypes = iconFixture == INVALID_TOOLTYPE ? invalidTools : gameTools;
	openIcons++;
	return &gameIcon;
}

void FreeDiskObject(struct DiskObject *icon)
{
	assert((icon == &wrongIcon || icon == &gameIcon) && openIcons > 0);
	openIcons--;
}

STRPTR FindToolType(STRPTR *values, const char *name)
{
	assert(!strcmp(name, "SLAVE"));
	for (; *values; values++)
		if (!strncmp(*values, "SLAVE=", 6))
			return *values + 6;
	return NULL;
}

BOOL MatchToolValue(const char *value, const char *name) { return equalTextIgnoringCase(value, name); }

static void saveStats(void *context)
{
	const struct GameRecord *game = context;
	assert(game->recentlyPlayed == 1 && game->playCount == 5);
	record('S');
}

static void setBusy(void *context, BOOL busy)
{
	const struct GameRecord *game = context;
	assert(game->recentlyPlayed == 1);
	record(busy ? 'B' : 'C');
}

static void checkLaunch(const char *gamePath, BOOL deferred, enum LaunchStatus status, const char *sequence,
	const char *expectedCommand, int startingPlayCount)
{
	struct GameRecord game = { .playCount = startingPlayCount };
	strcpy(game.path, gamePath);
	/* Two games already in play history. A counted launch ranks this one first, before any save. */
	struct GameRecord history[2] = { { .recentlyPlayed = 1, .hidden = 1 }, { .recentlyPlayed = 2 } };
	history[0].next = &history[1];
	history[1].next = &game;
	liveGameLibrary.first = history;
	const struct LaunchHooks hooks = { saveStats, setBusy, &game };
	command[0] = events[0] = '\0';
	eventCount = 0;
	currentDrawer = CALLER_DRAWER;
	const struct LaunchResult actual = dispatchGame(&game, deferred, &hooks);
	BOOL dispatched = status == LAUNCH_SUCCEEDED || status == LAUNCH_FAILED;
	assert(actual.status == status);
	assert(actual.saveOnExit == (deferred && dispatched));
	assert(game.recentlyPlayed == dispatched);
	assert(history[0].recentlyPlayed == 1 + dispatched && history[1].recentlyPlayed == 2 + dispatched);
	liveGameLibrary.first = NULL;
	/* A counted attempt makes an unplayed count of zero or less 1, and saturates at INT_MAX. */
	const int expected = !dispatched ? startingPlayCount : startingPlayCount <= 0 ? 1 :
		startingPlayCount < INT_MAX ? startingPlayCount + 1 : INT_MAX;
	assert(game.playCount == expected);
	/* Every counted attempt takes the game out of Unplayed; a preparation failure leaves it. */
	assert(gameInView(&game, LIBRARY_VIEW_UNPLAYED) == (startingPlayCount <= 0 && !dispatched));
	assert(!strcmp(events, sequence) && !strcmp(command, expectedCommand));
	assert(locks == 0 && currentDrawer == CALLER_DRAWER && openIcons == 0 && !infoAllocated && !nilOpen);
}

int main(void)
{
	missing = TRUE;
	checkLaunch(path, FALSE, LAUNCH_MISSING, "", "", 4);
	missing = FALSE;
	cannotResolvePath = TRUE;
	checkLaunch(path, FALSE, LAUNCH_UNAVAILABLE, "", "", 4);
	cannotResolvePath = FALSE;
	haveLoader = TRUE;
	checkLaunch(path, FALSE, LAUNCH_SUCCEEDED, "SBDC", "C:WBLoad \"Games:Fixture Drawer/Tool***\"name\"", 4);
	exitStatus = 10;
	haveLoader = FALSE;
	checkLaunch(path, TRUE, LAUNCH_FAILED, "BDC", "Run >NIL: \"Games:Fixture Drawer/Tool***\"name\"", INT_MAX);
	/* Only WHDLoad treats cancellation and slave exit statuses as a successful launch. */
	exitStatus = RETURN_WARN;
	checkLaunch(path, TRUE, LAUNCH_FAILED, "BDC", "Run >NIL: \"Games:Fixture Drawer/Tool***\"name\"", 4);
	exitStatus = 101;
	checkLaunch(path, TRUE, LAUNCH_FAILED, "BDC", "Run >NIL: \"Games:Fixture Drawer/Tool***\"name\"", 4);
	/* Supported unplayed counts below one: a counted attempt leaves Unplayed, a missing file does not. */
	checkLaunch(path, TRUE, LAUNCH_FAILED, "BDC", "Run >NIL: \"Games:Fixture Drawer/Tool***\"name\"", -1);
	checkLaunch(path, TRUE, LAUNCH_FAILED, "BDC", "Run >NIL: \"Games:Fixture Drawer/Tool***\"name\"", 0);
	missing = TRUE;
	checkLaunch(path, TRUE, LAUNCH_MISSING, "", "", -1);
	missing = FALSE;
	puts("PASS: missing launch, command quoting, stats timing and failed dispatch cleanup");

	IconBase = &icon;
	missing = TRUE;
	checkLaunch(slavePath, FALSE, LAUNCH_MISSING, "", "", 4);
	missing = FALSE;
	checkLaunch(slavePath, FALSE, LAUNCH_UNAVAILABLE, "", "", 4);
	iconFixture = INVALID_TOOLTYPE;
	checkLaunch(slavePath, FALSE, LAUNCH_UNAVAILABLE, "", "", 4);
	puts("PASS: a missing slave, unmatched icon or invalid options leaves play history alone");

	iconFixture = MATCHING_ICON;
	const char *whdCommand = "WHDLoad SLAVE=\"Agony Demo.slave\" PRELOAD CUSTOM1=16 CUSTOM2=\"Soft ** audio\"";
	exitStatus = RETURN_WARN;
	checkLaunch(slavePath, FALSE, LAUNCH_SUCCEEDED, "SBDC", whdCommand, 4);
	exitStatus = 101;
	checkLaunch(slavePath, TRUE, LAUNCH_SUCCEEDED, "BDC", whdCommand, 4);
	exitStatus = 100;
	checkLaunch(slavePath, FALSE, LAUNCH_FAILED, "SBDC", whdCommand, 4);
	exitStatus = 10;
	checkLaunch(slavePath, FALSE, LAUNCH_FAILED, "SBDC", whdCommand, 4);
	puts("PASS: WHDLoad matches the slave tooltype, builds the command and interprets exit codes");

	inputFixture = OPEN_NIL;
	exitStatus = 0;
	checkLaunch(slavePath, FALSE, LAUNCH_SUCCEEDED, "SBDC", whdCommand, 4);
	inputFixture = NO_INPUT;
	checkLaunch(slavePath, FALSE, LAUNCH_FAILED, "SBC", "", 4);
	puts("PASS: a launch without Shell input uses and closes NIL: or reports dispatch failure");
	return 0;
}
