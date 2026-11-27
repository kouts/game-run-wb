/* Test-only WHDLoad stand-in, Workbench tool, and icon setup. */

#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>
#include <workbench/workbench.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "launch-clock.h"

struct Library *IconBase;
struct Device *TimerBase;

static BOOL markLaunchEntry(void)
{
	BOOL marked = FALSE;
	Forbid();
	struct LaunchClock *clock = (struct LaunchClock *)FindPort(LAUNCH_CLOCK_PORT);
	if (clock && !clock->frequency)
	{
		TimerBase = clock->timer;
		clock->frequency = ReadEClock(&clock->entry);
		marked = TRUE;
	}
	Permit();
	return marked;
}

static BOOL captureDispatchCsv(void)
{
	FILE *source = fopen("GameLaunchApp:gameslist.csv", "rb");
	if (!source)
		return FALSE;

	FILE *snapshot = fopen("GameLaunchTest:launch-dispatch.csv", "wb");
	BOOL copied = FALSE;
	if (snapshot)
	{
		char buffer[1024];
		size_t size;
		while ((size = fread(buffer, 1, sizeof(buffer), source)) > 0)
			if (fwrite(buffer, 1, size, snapshot) != size)
				break;
		copied = !size && !ferror(source) && !ferror(snapshot);
		if (fclose(snapshot))
			copied = FALSE;
	}
	if (fclose(source))
		copied = FALSE;
	return copied;
}

static BOOL putTestIcon(const char *path, ULONG type, STRPTR *toolTypes)
{
	struct DiskObject *icon = GetDefDiskObject(type);
	if (!icon)
		return FALSE;

	STRPTR *previous = icon->do_ToolTypes;
	icon->do_ToolTypes = toolTypes;
	BOOL saved = PutDiskObject(path, icon);
	icon->do_ToolTypes = previous;
	FreeDiskObject(icon);
	return saved;
}

static int setup(BOOL keepAppIcon)
{
	char image1[120], image2[120];
	memset(image1, 'A', sizeof(image1) - 1);
	memset(image2, 'B', sizeof(image2) - 1);
	memcpy(image1, "IM1=", 4);
	memcpy(image2, "IM2=", 4);
	image1[sizeof(image1) - 1] = '\0';
	image2[sizeof(image2) - 1] = '\0';

	STRPTR gameToolTypes[32] = {
		"SLAVE=Space Game.slave",
		"PRELOAD",
		"CUSTOM1=$a",
		"DATA=Data Folder",
		"(BUTTONWAIT)",
		"*** DON'T EDIT THE FOLLOWING LINES!! ***",
	};
	for (int i = 6; i < 30; i++)
		gameToolTypes[i] = i % 2 ? image1 : image2;
	STRPTR failureToolTypes[] = { "SLAVE=Failure Game.slave", NULL };
	STRPTR cancelToolTypes[] = { "SLAVE=Cancelled Game.slave", NULL };
	IconBase = OpenLibrary("icon.library", 37);
	if (!IconBase)
		return 10;
	BOOL saved =
		putTestIcon("GameLaunchTest:Launch Drawer/Matching Icon", WBPROJECT, gameToolTypes) &&
		putTestIcon("GameLaunchTest:Launch Drawer/Failure Icon", WBPROJECT, failureToolTypes) &&
		putTestIcon("GameLaunchTest:Launch Drawer/Cancel Icon", WBPROJECT, cancelToolTypes) &&
		putTestIcon("GameLaunchTest:Launch Drawer/Workbench Game", WBTOOL, NULL) &&
		(keepAppIcon || putTestIcon("GameLaunchTest:GameLaunch", WBTOOL, NULL));
	CloseLibrary(IconBase);
	return saved ? 0 : 10;
}

static int savedPlays(void)
{
	FILE *file = fopen("GameLaunchApp:gameslist.csv", "r");
	if (!file)
		return -1;

	char line[700];
	char *field = fgets(line, sizeof(line), file);
	fclose(file);
	for (int i = 0; field && i < 5; i++)
	{
		field = strchr(field, ';');
		if (field)
			field++;
	}
	return field ? atoi(field) : -1;
}

static int workbenchStart(void)
{
	FILE *file = fopen("GameLaunchTest:launch.log", "w");
	if (!file)
		return 10;
	BOOL written = fprintf(file, "Workbench startup\n%d\n", savedPlays()) > 0;
	return fclose(file) || !written ? 10 : 0;
}

static int whdloadStart(void)
{
	enum { SLAVE, PRELOAD, CUSTOM1, DATA, ARG_COUNT };
	LONG values[ARG_COUNT] = { 0 };
	struct RDArgs *args = ReadArgs("SLAVE/K/A,PRELOAD/S,CUSTOM1/K/N,DATA/K", values, NULL);
	if (!args)
		return 10;

	char drawer[256];
	BOOL located = GetCurrentDirName(drawer, sizeof(drawer));
	FILE *file = located ? fopen("GameLaunchTest:launch.log", "w") : NULL;
	const char *slave = (const char *)values[SLAVE];
	BOOL failed = !file || !strcmp(slave, "Failure Game.slave");
	if (file)
	{
		fprintf(file, "%s\n%s\n%d\n%ld\n%s\n%d\n", drawer, slave, values[PRELOAD] != 0,
			values[CUSTOM1] ? *(LONG *)values[CUSTOM1] : 0L,
			values[DATA] ? (const char *)values[DATA] : "", savedPlays());
		if (fclose(file))
			failed = TRUE;
	}
	BOOL cancelled = !strcmp(slave, "Cancelled Game.slave");
	FreeArgs(args);
	return failed ? RETURN_ERROR : (cancelled ? RETURN_WARN : RETURN_OK);
}

int main(int argc, char **argv)
{
	if (markLaunchEntry() && !captureDispatchCsv())
	{
		fputs("FAIL: could not capture the launch dispatch CSV\n", stderr);
		return RETURN_ERROR;
	}
	if (argc == 0)
		return workbenchStart();
	if (argc == 2)
	{
		if (!strcmp(argv[1], "SETUP"))
			return setup(FALSE);
		if (!strcmp(argv[1], "SETUP_KEEP_APP_ICON"))
			return setup(TRUE);
	}
	return whdloadStart();
}
