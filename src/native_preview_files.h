#ifndef NATIVE_PREVIEW_FILES_H
#define NATIVE_PREVIEW_FILES_H

#include <stddef.h>
#include <proto/dos.h>

#include "library_games.h"

struct NativePreview;
struct Window;

/* The caller can try the game icon if neither picture loads. */
static inline BOOL loadGamePictures(char path[GAME_PATH_CAPACITY], size_t drawerLength,
	struct NativePreview *preview, struct Window *window,
	BOOL (*loadPicture)(struct NativePreview *, struct Window *, const char *))
{
	if (AddPart(path, "preview.iff", GAME_PATH_CAPACITY) && loadPicture(preview, window, path))
		return TRUE;
	path[drawerLength] = '\0';
	return AddPart(path, "igame.iff", GAME_PATH_CAPACITY) && loadPicture(preview, window, path);
}

#endif
