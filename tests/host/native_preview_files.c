#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "native_preview_files.h"
#include "native_preview_size.h"

static const char drawer[] = "Games:Agony/";
static const char custom[] = "Games:Agony/preview.iff";
static const char pack[] = "Games:Agony/igame.iff";

struct NativePreview
{
	const char *available[2];
	const char *loaded;
};

BOOL AddPart(char *path, const char *name, LONG capacity)
{
	const size_t length = strlen(path);
	const size_t nameLength = strlen(name);
	if (length + nameLength >= (size_t)capacity)
		return FALSE;
	assert(length && path[length - 1] == '/');
	memcpy(path + length, name, nameLength + 1);
	return TRUE;
}

static BOOL loadPicture(struct NativePreview *preview, struct Window *window, const char *path)
{
	(void)window;
	for (size_t i = 0; i < sizeof(preview->available) / sizeof(*preview->available); i++)
	{
		const char *file = preview->available[i];
		if (file && !strcmp(path, file))
		{
			preview->loaded = file;
			return TRUE;
		}
	}
	return FALSE;
}

static void checkPicture(const char *directory, const char *first, const char *second, const char *expected)
{
	char path[GAME_PATH_CAPACITY];
	strcpy(path, directory);
	struct NativePreview preview = { .available = { first, second } };
	assert(loadGamePictures(path, strlen(directory), &preview, NULL, loadPicture) == (expected != NULL));
	assert(preview.loaded == expected);
}

int main(void)
{
	/* Opening and compact client sizes, including an axis limited by the list. */
	assert(nativePreviewExtent(559, 420) == 223);
	assert(nativePreviewExtent(337, 200) == 134);
	assert(nativePreviewExtent(235, 110) == 94);
	assert(nativePreviewExtent(200, 75) == 75);
	assert(nativePreviewExtent(200, 0) == 1);
	assert(nativePreviewExtent(32767, 32000) == 13106);

	checkPicture(drawer, custom, pack, custom);
	checkPicture(drawer, pack, NULL, pack);
	checkPicture(drawer, NULL, NULL, NULL);

	char longDrawer[GAME_PATH_CAPACITY - sizeof("igame.iff") + 1];
	memset(longDrawer, 'A', sizeof(longDrawer) - 2);
	longDrawer[sizeof(longDrawer) - 2] = '/';
	longDrawer[sizeof(longDrawer) - 1] = '\0';
	char longPack[GAME_PATH_CAPACITY];
	assert(snprintf(longPack, sizeof(longPack), "%sigame.iff", longDrawer) == GAME_PATH_CAPACITY - 1);
	checkPicture(longDrawer, longPack, NULL, longPack);

	puts("PASS: automatic bounds, custom preview priority, iGame fallback, no picture, and bounded paths");
	return 0;
}
