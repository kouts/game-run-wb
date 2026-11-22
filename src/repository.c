/* Shared repository scanning for the MUI and ReAction frontends. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <proto/dos.h>

#include "gameMetadata.h"
#include "repository.h"
#include "slavesList.h"
#include "strfuncs.h"

BOOL isSlaveFile(const char *path)
{
	const char *extension = strrchr(path, '.');
	return extension && strcasestr(extension, ".slave") == extension &&
		strlen(extension) == sizeof(".slave") - 1;
}

/* WHDLoad's name offset is big-endian and relative to the slave header. */
static BOOL readSlaveTitle(const char *path, char *title)
{
	enum { HEADER_OFFSET = 32, NAME_OFFSET = 36, VERSION_OFFSET = 12 };
	unsigned char header[NAME_OFFSET + 2];
	FILE *file = fopen(path, "rb");
	if (!file)
		return FALSE;

	BOOL success = FALSE;
	if (!fseek(file, HEADER_OFFSET, SEEK_SET) &&
	    fread(header, 1, sizeof(header), file) == sizeof(header) &&
	    !memcmp(header + 4, "WHDLOADS", 8) &&
	    ((header[VERSION_OFFSET] << 8) | header[VERSION_OFFSET + 1]) >= 10)
	{
		unsigned int offset = (header[NAME_OFFSET] << 8) | header[NAME_OFFSET + 1];
		if (offset >= sizeof(header) && !fseek(file, HEADER_OFFSET + offset, SEEK_SET))
		{
			size_t length = 0;
			int ch;
			while (length < MAX_SLAVE_TITLE_SIZE - 1 &&
			       (ch = fgetc(file)) != EOF && ch != '\0' && ch != '\n' && ch != '\r')
				title[length++] = ch;
			title[length] = '\0';
			success = length != 0;
		}
	}

	fclose(file);
	return success;
}

static void makeTitle(slavesList *game, char *drawerName, const igame_settings *settings)
{
	if (!settings->titles_from_dirs && readSlaveTitle(game->path, game->title))
		return;

	if (settings->no_smart_spaces || !drawerName[0])
		strlcpy(game->title, drawerName[0] ? drawerName : FilePart(game->path), sizeof(game->title));
	else
		add_spaces_to_string(drawerName, game->title, sizeof(game->title));
	game->title[sizeof(game->title) - 1] = '\0';
}

static BOOL makePath(char *result, const char *drawer, const char *name)
{
	return strlcpy(result, drawer, MAX_PATH_SIZE) < MAX_PATH_SIZE &&
		AddPart(result, name, MAX_PATH_SIZE);
}

static LONG registerGame(char *path, char *drawerName, const slavesList *metadata,
	const igame_settings *settings, BOOL refreshTitles)
{
	slavesList *game = slavesListSearchByPath(path, MAX_PATH_SIZE);
	if (game)
	{
		if (isSlaveFile(path))
		{
			if (metadata)
			{
				strlcpy(game->title, metadata->title, sizeof(game->title));
				if (!game->title[0])
					makeTitle(game, drawerName, settings);
				if (metadata->genre[0])
					strlcpy(game->genre, metadata->genre, sizeof(game->genre));
				if (metadata->chipset[0])
					strlcpy(game->chipset, metadata->chipset, sizeof(game->chipset));
			}
			else if (!settings->useIgameDataTitle && refreshTitles)
				makeTitle(game, drawerName, settings);
		}
		return 0;
	}

	game = calloc(1, sizeof(*game));
	if (!game)
		return ERROR_NO_FREE_STORE;

	if (metadata)
		*game = *metadata;
	strlcpy(game->path, path, sizeof(game->path));
	if (!game->title[0])
	{
		if (isSlaveFile(path))
			makeTitle(game, drawerName, settings);
		else
			strlcpy(game->title, FilePart(path), sizeof(game->title));
	}
	if (!game->genre[0])
		strlcpy(game->genre, "Unknown", sizeof(game->genre));
	game->exists = 1;
	if (isSlaveFile(path))
		slavesListCountInstancesByTitle(game);
	slavesListAddTail(game);
	return 0;
}

static LONG scanDrawer(BPTR lock, const igame_settings *settings, BOOL refreshTitles,
	void (*progress)(const char *))
{
	struct FileInfoBlock *info = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
	if (!info)
		return ERROR_NO_FREE_STORE;

	struct {
		char drawer[MAX_PATH_SIZE];
		char path[MAX_PATH_SIZE];
		char drawerName[MAX_SLAVE_TITLE_SIZE];
	} *names = malloc(sizeof(*names));
	if (!names)
	{
		FreeDosObject(DOS_FIB, info);
		return ERROR_NO_FREE_STORE;
	}

	LONG error = 0;
	slavesList *metadata = NULL;
	if (!Examine(lock, info) || !NameFromLock(lock, names->drawer, sizeof(names->drawer)))
		error = IoErr();
	else if (info->fib_DirEntryType <= 0)
		error = ERROR_OBJECT_WRONG_TYPE;

	if (!error)
	{
		strlcpy(names->drawerName, info->fib_FileName, sizeof(names->drawerName));
		if (settings->useIgameDataTitle && makePath(names->path, names->drawer, DEFAULT_IGAMEDATA_FILE))
		{
			BPTR metadataLock = Lock(names->path, SHARED_LOCK);
			if (metadataLock)
			{
				UnLock(metadataLock);
				metadata = calloc(1, sizeof(*metadata));
				if (!metadata)
					error = ERROR_NO_FREE_STORE;
				else
					readGameScanMetadata(names->path, metadata);
			}
		}
	}

	if (error)
		goto cleanup;

	if (progress)
		progress(names->drawer);
	while (ExNext(lock, info))
	{
		LONG entryError = 0;
		if (info->fib_DirEntryType == ST_USERDIR &&
		    strcmp(info->fib_FileName, "data") && strcmp(info->fib_FileName, "Data"))
		{
			if (!makePath(names->path, names->drawer, info->fib_FileName))
				entryError = ERROR_LINE_TOO_LONG;
			else
			{
				BPTR child = Lock(names->path, SHARED_LOCK);
				if (child)
				{
					entryError = scanDrawer(child, settings, refreshTitles, progress);
					UnLock(child);
				}
				else
					entryError = IoErr();
			}
		}
		else if (info->fib_DirEntryType < 0 && isSlaveFile(info->fib_FileName))
		{
			if (makePath(names->path, names->drawer, info->fib_FileName))
				entryError = registerGame(names->path, names->drawerName, metadata, settings, refreshTitles);
			else
				entryError = ERROR_LINE_TOO_LONG;
		}
		else if (metadata && metadata->path[0] && !strcmp(info->fib_FileName, DEFAULT_IGAMEDATA_FILE))
		{
			if (makePath(names->path, names->drawer, metadata->path))
			{
				BPTR executable = Lock(names->path, SHARED_LOCK);
				if (executable)
				{
					UnLock(executable);
					entryError = registerGame(names->path, names->drawerName, metadata, settings, refreshTitles);
				}
			}
		}
		if (entryError == ERROR_NO_FREE_STORE)
		{
			error = entryError;
			goto cleanup;
		}
		if (!error)
			error = entryError;
	}

	if (!error && IoErr() != ERROR_NO_MORE_ENTRIES)
		error = IoErr();
cleanup:
	free(metadata);
	free(names);
	FreeDosObject(DOS_FIB, info);
	return error;
}

LONG scanGameRepository(const char *path, const igame_settings *settings,
	BOOL refreshTitles, void (*progress)(const char *))
{
	BPTR lock = Lock(path, SHARED_LOCK);
	if (!lock)
		return IoErr();

	LONG error = scanDrawer(lock, settings, refreshTitles, progress);
	UnLock(lock);
	return error;
}

struct RepositoryScanResult scanRepositories(const repos_list *repositories, const char *drawer,
	igame_settings *settings, BOOL canSave)
{
	int setup = nativeScanSetup(settings);
	BOOL refreshTitles = settings->lastScanSetup != setup;
	LONG firstError = 0;
	if (repositories)
	{
		for (const repos_list *repo = repositories; repo; repo = repo->next)
		{
			LONG error = scanGameRepository(repo->repo, settings, refreshTitles, NULL);
			if (error == ERROR_NO_FREE_STORE)
			{
				firstError = error;
				break;
			}
			if (!firstError)
				firstError = error;
		}
	}
	else
		firstError = scanGameRepository(drawer, settings, refreshTitles, NULL);

	if (!firstError)
		settings->lastScanSetup = setup;
	return (struct RepositoryScanResult) {
		.error = firstError,
		.save = firstError == ERROR_NO_FREE_STORE ? REPOSITORY_SAVE_SKIP :
			(canSave ? REPOSITORY_SAVE_WRITE : REPOSITORY_SAVE_PROTECTED),
	};
}
