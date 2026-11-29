#include "formatText.h"

/* Prepare the AmigaOS launcher command independently of the frontend. */

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <dos/dostags.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>
#include <workbench/workbench.h>

#include "gameLaunch.h"
#include "repository.h"
#include "strfuncs.h"

struct GameLaunch
{
	BPTR drawer;
	BOOL whdload;
	char command[2048];
};

enum LaunchPreparation { LAUNCH_READY, LAUNCH_MISSING, LAUNCH_UNAVAILABLE };

static BOOL appendQuoted(struct GameLaunch *launch, const char *value)
{
	char *end = launch->command + strlen(launch->command);
	const char *limit = launch->command + sizeof(launch->command) - 1;
	if (limit - end < 2)
		return FALSE;

	*end++ = '"';
	for (; *value; value++)
	{
		BOOL escape = *value == '"' || *value == '*';
		if ((unsigned char)*value < ' ' || limit - end < 2 + escape)
			return FALSE;
		if (escape)
			*end++ = '*';
		*end++ = *value;
	}
	*end++ = '"';
	*end = '\0';
	return TRUE;
}

static BOOL appendToolType(struct GameLaunch *launch, const char *toolType)
{
	/* NewIcons stores image data in IM tooltypes. */
	if (!strncmp(toolType, "IM", 2))
		return TRUE;

	const char *equals = strchr(toolType, '=');
	size_t keyLength = equals ? (size_t)(equals - toolType) : strlen(toolType);
	while (keyLength && (toolType[keyLength - 1] == ' ' || toolType[keyLength - 1] == '\t'))
		keyLength--;
	if (!keyLength || !isalpha((unsigned char)toolType[0]))
		return TRUE;
	for (size_t i = 0; i < keyLength; i++)
	{
		if (!isalnum((unsigned char)toolType[i]) && toolType[i] != '_')
			return TRUE;
	}

	if (keyLength == sizeof("SLAVE") - 1 && findTextIgnoringCase(toolType, "SLAVE") == toolType)
		return TRUE;

	char *end = launch->command + strlen(launch->command);
	size_t remaining = sizeof(launch->command) - (end - launch->command);
	if (remaining < keyLength + 3)
		return FALSE;
	*end++ = ' ';
	memcpy(end, toolType, keyLength);
	end += keyLength;
	*end = '\0';
	if (!equals)
		return TRUE;

	*end++ = '=';
	*end = '\0';
	const char *value = equals + 1;
	char number[16];
	if (*value == '$' && isxdigit((unsigned char)value[1]))
	{
		char *remainder;
		errno = 0;
		unsigned long hex = strtoul(value + 1, &remainder, 16);
		if (!*remainder && errno != ERANGE)
		{
			formatText(number, sizeof(number), "%lu", hex);
			value = number;
		}
	}

	if (!hasOnlyDecimalDigits(value))
		return appendQuoted(launch, value);
	int valueSpace = sizeof(launch->command) - (end - launch->command);
	return strlcpy(end, value, valueSpace) < valueSpace;
}

static BOOL matchingIconOptions(struct GameLaunch *launch, const char *slaveName)
{
	struct FileInfoBlock *info = AllocDosObject(DOS_FIB, NULL);
	if (!info)
		return FALSE;

	BOOL matched = FALSE;
	BOOL valid = FALSE;
	BPTR previous = CurrentDir(launch->drawer);
	if (Examine(launch->drawer, info))
	{
		while (ExNext(launch->drawer, info))
		{
			const char *extension = strrchr(info->fib_FileName, '.');
			if (info->fib_DirEntryType >= 0 || !extension ||
			    strlen(extension) != sizeof(".info") - 1 || findTextIgnoringCase(extension, ".info") != extension)
				continue;

			char iconName[sizeof(info->fib_FileName)];
			size_t length = extension - (const char *)info->fib_FileName;
			memcpy(iconName, info->fib_FileName, length);
			iconName[length] = '\0';
			struct DiskObject *icon = GetDiskObject(iconName);
			if (!icon)
				continue;
			STRPTR value = icon->do_ToolTypes ? FindToolType(icon->do_ToolTypes, "SLAVE") : NULL;
			matched = value && MatchToolValue(value, slaveName);
			if (matched)
			{
				valid = TRUE;
				for (STRPTR *option = icon->do_ToolTypes; *option && valid; option++)
					valid = appendToolType(launch, *option);
			}
			FreeDiskObject(icon);
			if (matched)
				break;
		}
	}
	CurrentDir(previous);
	FreeDosObject(DOS_FIB, info);
	return matched && valid;
}

static const char *workbenchCommand(void)
{
	const char *commands[] = { "C:WBLoad", "C:WBRun" };
	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++)
	{
		BPTR lock = Lock(commands[i], SHARED_LOCK);
		if (lock)
		{
			UnLock(lock);
			return commands[i];
		}
	}
	return NULL;
}

static enum LaunchPreparation prepareGameLaunch(const char *path, struct GameLaunch *launch)
{
	launch->drawer = 0;
	launch->whdload = isSlaveFile(path);
	BPTR file = Lock(path, SHARED_LOCK);
	if (!file)
		return LAUNCH_MISSING;

	BOOL ready;
	if (launch->whdload)
	{
		const char *name = FilePart(path);
		launch->drawer = ParentDir(file);
		strcpy(launch->command, "WHDLoad SLAVE=");
		ready = launch->drawer && IconBase && appendQuoted(launch, name) &&
			matchingIconOptions(launch, name);
	}
	else
	{
		const char *command = workbenchCommand();
		if (command)
		{
			formatText(launch->command, sizeof(launch->command), "%s ", command);
			ready = appendQuoted(launch, path);
		}
		else
		{
			char absolute[GAME_PATH_CAPACITY];
			launch->drawer = ParentDir(file);
			strcpy(launch->command, "Run >NIL: ");
			ready = launch->drawer && NameFromLock(file, absolute, sizeof(absolute)) &&
				appendQuoted(launch, absolute);
		}
	}
	UnLock(file);
	if (!ready && launch->drawer)
	{
		UnLock(launch->drawer);
		launch->drawer = 0;
	}
	return ready ? LAUNCH_READY : LAUNCH_UNAVAILABLE;
}

static BOOL runGameLaunch(struct GameLaunch *launch)
{
	BPTR previous = 0;
	if (launch->drawer)
		previous = CurrentDir(launch->drawer);

	/* V47 reports the command's exit code. Older DOS versions retain the legacy dispatch. */
	struct Library *modernDos = OpenLibrary("dos.library", 47);
	BOOL success;
	if (modernDos)
	{
		BPTR input = Input();
		BOOL closeInput = !input;
		if (!input)
			input = Open("NIL:", MODE_OLDFILE);
		struct TagItem tags[] = {
			{ SYS_Input, input },
			{ SYS_Output, Output() },
			{ TAG_DONE, 0 },
		};
		LONG status = input ? SystemTagList(launch->command, tags) : -1;
		if (input && closeInput)
			Close(input);
		/* WHDLoad Usage (https://whdload.de/docs/en/opt.html) defines cancellation
		   as 5 and slave termination as 100+TDREASON. Other nonzero statuses fail. */
		success = status == 0 || (launch->whdload && (status == RETURN_WARN || status > 100));
		CloseLibrary(modernDos);
	}
	else
		success = Execute(launch->command, 0, 0);
	if (launch->drawer)
	{
		CurrentDir(previous);
		UnLock(launch->drawer);
		launch->drawer = 0;
	}
	return success;
}

static void countGameLaunch(struct GameRecord *game)
{
	game->recentlyPlayed = 1;
	if (game->playCount < INT_MAX)
		game->playCount++;
}

struct GameLaunchResult launchNativeGame(struct GameRecord *game, BOOL saveOnExit,
	const struct GameLaunchHooks *hooks)
{
	struct GameLaunch launch;
	enum LaunchPreparation prepared = prepareGameLaunch(game->path, &launch);
	if (prepared != LAUNCH_READY)
		return (struct GameLaunchResult) {
			.status = prepared == LAUNCH_MISSING ? GAME_LAUNCH_MISSING : GAME_LAUNCH_UNAVAILABLE,
		};

	/* Match MUI by counting dispatched attempts, including a failed launcher. */
	countGameLaunch(game);
	if (!saveOnExit)
		hooks->saveStats(hooks->context);
	hooks->setBusy(hooks->context, TRUE);
	BOOL success = runGameLaunch(&launch);
	hooks->setBusy(hooks->context, FALSE);
	return (struct GameLaunchResult) {
		.status = success ? GAME_LAUNCH_SUCCEEDED : GAME_LAUNCH_FAILED,
		.saveOnExit = saveOnExit,
	};
}
