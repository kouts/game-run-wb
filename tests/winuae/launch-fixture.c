/* Test-only WHDLoad stand-in, Workbench tool, and icon setup. */

#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>
#include <workbench/workbench.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "product-identity.h"
#include "launch-clock.h"
#include "saved-list-input.h"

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

static BOOL dispatchLibraryName(char name[SAVED_LIST_NAME_LIMIT + 2])
{
	BPTR config = Open("LauncherTest:launch-library-name", MODE_OLDFILE);
	if (!config)
	{
		if (IoErr() != ERROR_OBJECT_NOT_FOUND)
			return FALSE;
		strcpy(name, CSV_LIST_NAME);
		return TRUE;
	}

	LONG length = Read(config, name, SAVED_LIST_NAME_LIMIT + 2);
	char extra;
	BOOL complete = length > 0 && Read(config, &extra, 1) == 0;
	if (!Close(config) || !complete || length < 2 || length > SAVED_LIST_NAME_LIMIT + 1 ||
	    name[length - 1] != '\n' || memchr(name, '\0', length))
		return FALSE;
	name[length - 1] = '\0';
	return savedListNameValid(name) && strcmp(name, CSV_LIST_NAME);
}

static BOOL captureDispatchLibrary(const char *name, BOOL encoded)
{
	char path[sizeof("LauncherApp:") + SAVED_LIST_NAME_LIMIT] = "LauncherApp:";
	strcat(path, name);
	FILE *source = fopen(path, "rb");
	if (!source)
		return FALSE;

	FILE *snapshot = fopen(encoded ? "LauncherTest:launch-dispatch.raw" : "LauncherTest:launch-dispatch.csv", "wb");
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

static int dispatchFailure(const char *message)
{
	fputs(message, stderr);
	FILE *log = fopen("LauncherTest:launch-dispatch-error.txt", "w");
	if (log)
	{
		fputs(message, log);
		fclose(log);
	}
	return RETURN_ERROR;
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
#ifdef SMOKE_LAUNCH_IMAGE_TOOLTYPE
	gameToolTypes[30] = "IMAGE=foo";
#endif
	STRPTR failureToolTypes[] = { "SLAVE=Failure Game.slave", NULL };
	STRPTR cancelToolTypes[] = { "SLAVE=Cancelled Game.slave", NULL };
	IconBase = OpenLibrary("icon.library", 37);
	if (!IconBase)
		return 10;
	BOOL saved =
		putTestIcon("LauncherTest:Launch Drawer/Matching Icon", WBPROJECT, gameToolTypes) &&
		putTestIcon("LauncherTest:Launch Drawer/Failure Icon", WBPROJECT, failureToolTypes) &&
		putTestIcon("LauncherTest:Launch Drawer/Cancel Icon", WBPROJECT, cancelToolTypes) &&
		putTestIcon("LauncherTest:Launch Drawer/Workbench Game", WBTOOL, NULL) &&
		(keepAppIcon || putTestIcon("LauncherTest:" APP_FILE_STEM, WBTOOL, NULL));
	CloseLibrary(IconBase);
	return saved ? 0 : 10;
}

static int savedPlays(void)
{
	FILE *file = fopen("LauncherApp:gameslist.csv", "r");
	if (!file)
		return -1;

	char line[700];
	char *field = fgets(line, sizeof(line), file);
	/* A legacy fixture gains the repository header when the launcher saves it. */
	if (field && (!strcmp(field, "@locations\n") || !strcmp(field, "@locations\r\n")))
	{
		do {
			field = fgets(line, sizeof(line), file);
		} while (field && strcmp(field, "@\n") && strcmp(field, "@\r\n"));
		if (field)
			field = fgets(line, sizeof(line), file);
	}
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
	FILE *file = fopen("LauncherTest:launch.log", "w");
	if (!file)
		return 10;
	BOOL written = fprintf(file, "Workbench startup\n%d\n", savedPlays()) > 0;
	return fclose(file) || !written ? 10 : 0;
}

static int whdloadStart(BOOL encoded)
{
	enum { SLAVE, PRELOAD, CUSTOM1, DATA,
#ifdef SMOKE_LAUNCH_IMAGE_TOOLTYPE
		IMAGE,
#endif
		ARG_COUNT };
	LONG values[ARG_COUNT] = { 0 };
#ifdef SMOKE_LAUNCH_IMAGE_TOOLTYPE
	const char *argumentTemplate = "SLAVE/K/A,PRELOAD/S,CUSTOM1/K/N,DATA/K,IMAGE/K";
#else
	const char *argumentTemplate = "SLAVE/K/A,PRELOAD/S,CUSTOM1/K/N,DATA/K";
#endif
	struct RDArgs *args = ReadArgs(argumentTemplate, values, NULL);
	if (!args)
		return 10;

	char drawer[256];
	BOOL located = GetCurrentDirName(drawer, sizeof(drawer));
	FILE *file = located ? fopen("LauncherTest:launch.log", "w") : NULL;
	const char *slave = (const char *)values[SLAVE];
	BOOL failed = !file || !strcmp(slave, "Failure Game.slave");
	if (file)
	{
		if (fprintf(file, "%s\n%s\n%d\n%ld\n%s\n", drawer, slave, values[PRELOAD] != 0,
			values[CUSTOM1] ? *(LONG *)values[CUSTOM1] : 0L,
			values[DATA] ? (const char *)values[DATA] : "") < 0)
			failed = TRUE;
#ifdef SMOKE_LAUNCH_IMAGE_TOOLTYPE
		if (fprintf(file, "%s\n", values[IMAGE] ? (const char *)values[IMAGE] : "") < 0)
			failed = TRUE;
#endif
		if (!encoded && fprintf(file, "%d\n", savedPlays()) < 0)
			failed = TRUE;
		if (fclose(file))
			failed = TRUE;
	}
	BOOL cancelled = !strcmp(slave, "Cancelled Game.slave");
	FreeArgs(args);
	return failed ? RETURN_ERROR : (cancelled ? RETURN_WARN : RETURN_OK);
}

int main(int argc, char **argv)
{
	BOOL encoded = FALSE;
	if (markLaunchEntry())
	{
		char name[SAVED_LIST_NAME_LIMIT + 2];
		if (!dispatchLibraryName(name))
			return dispatchFailure("Could not read the launch dispatch library configuration\n");
		encoded = strcmp(name, CSV_LIST_NAME) != 0;
		if (!captureDispatchLibrary(name, encoded))
			return dispatchFailure("Could not capture the launch dispatch library\n");
		return whdloadStart(encoded);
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
	return whdloadStart(FALSE);
}
