#ifndef IGAME_REPOSITORIES_INPUT_H
#define IGAME_REPOSITORIES_INPUT_H

static const char repositoriesTitle[] = "Game Repositories";

static BOOL openRepositoriesEditor(struct IOStdReq *io, struct Screen *screen,
	struct WindowState *dialog)
{
	struct WindowState main;
	for (int retry = 0; !snapshot(screen, &main); retry++)
	{
		if (retry == 150)
		{
			puts("FAIL: iGame did not open for the repository editor test");
			return FALSE;
		}
		Delay(5);
	}
	if (!click(io, screen, main.left + main.width / 2, main.top + main.borderTop / 2))
		return FALSE;
	Delay(5);
	if (!pressMenuKey(io, 0x12)) /* Right Amiga+E */
		return FALSE;
	for (int retry = 0; retry < 75; retry++)
	{
		if (snapshotWindow(screen, dialog, repositoriesTitle))
		{
			Delay(8);
			return TRUE;
		}
		Delay(4);
	}
	puts("FAIL: the Game Repositories menu shortcut did not open its window");
	return FALSE;
}

static BOOL expectRepositoriesFile(const char *expected, const char *stage)
{
	FILE *file = fopen("IGAMETEST:repos.prefs", "rb");
	if (!file)
	{
		printf("FAIL: could not open repos.prefs after %s\n", stage);
		return FALSE;
	}
	char actual[64];
	size_t length = fread(actual, 1, sizeof(actual), file);
	BOOL read = !ferror(file);
	BOOL closed = fclose(file) == 0;
	if (!read || !closed || length != strlen(expected) || memcmp(actual, expected, length))
	{
		printf("FAIL: repos.prefs after %s had %lu bytes, expected '%s'\n",
			stage, (unsigned long)length, expected);
		return FALSE;
	}
	return TRUE;
}

static BOOL typeRepositoryPath(struct IOStdReq *io)
{
	/* repo, followed by Return. The app starts in IGAMETEST:. */
	static const UWORD keys[] = { 0x13, 0x12, 0x19, 0x18, 0x44 };
	for (size_t index = 0; index < sizeof(keys) / sizeof(keys[0]); index++)
	{
		if (!press(io, IECLASS_RAWKEY, keys[index], FALSE) ||
		    !press(io, IECLASS_RAWKEY, keys[index], TRUE))
			return FALSE;
	}
	return TRUE;
}

static BOOL editRepositoriesFixture(struct IOStdReq *io, struct Screen *screen, BOOL save)
{
	struct WindowState dialog;
	if (!openRepositoriesEditor(io, screen, &dialog))
		return FALSE;
	/* The baseline layout has a text row above its headerless list and three
	 * equally weighted buttons along the bottom. Reuse the measured borders. */
	WORD buttonY = dialog.top + dialog.height - dialog.borderBottom - 8;
	WORD firstRowY = dialog.top + dialog.borderTop + 30;
	WORD rowX = dialog.left + dialog.width / 3;
	WORD sampleX = dialog.left + dialog.width / 2;
	if (!movePointer(io, screen, sampleX, dialog.top + dialog.borderTop / 2))
		return FALSE;
	Delay(5);
	LONG background = ReadPixel(&screen->RastPort, sampleX, firstRowY);
	if (!click(io, screen, rowX, firstRowY) ||
	    !movePointer(io, screen, dialog.left + dialog.width / 6, buttonY))
		return FALSE;
	Delay(5);
	LONG highlight = ReadPixel(&screen->RastPort, sampleX, firstRowY);
	if (background < 0 || highlight < 0 || background == highlight)
	{
		puts("FAIL: the repository row did not stay highlighted before Remove");
		return FALSE;
	}
	if (!click(io, screen, dialog.left + dialog.width / 6, buttonY))
		return FALSE;
	Delay(5);
	if (!click(io, screen, dialog.left + dialog.width / 4, dialog.top + dialog.borderTop + 8) ||
	    !typeRepositoryPath(io))
		return FALSE;
	Delay(8);
	WORD finishX = dialog.left + (save ? dialog.width / 2 : dialog.width * 5 / 6);
	if (!click(io, screen, finishX, buttonY))
		return FALSE;
	for (int retry = 0; retry < 75; retry++)
	{
		if (!snapshotWindow(screen, &dialog, repositoriesTitle))
			return TRUE;
		Delay(4);
	}
	printf("FAIL: %s left the repository editor open at %d,%d (%dx%d, font height %d)\n",
		save ? "Save" : "Cancel", dialog.left, dialog.top, dialog.width, dialog.height, dialog.fontHeight);
	return FALSE;
}

static BOOL exerciseRepositories(struct IOStdReq *io, struct Screen *screen)
{
	if (!expectRepositoriesFile("OFFLINE:Archive\n", "startup") ||
	    !editRepositoriesFixture(io, screen, FALSE) ||
	    !expectRepositoriesFile("OFFLINE:Archive\n", "Cancel") ||
	    !editRepositoriesFixture(io, screen, TRUE) ||
	    !expectRepositoriesFile("IGAMETEST:repo\n", "Save"))
		return FALSE;
	puts("PASS: repository editor cancels changes and saves the resolved path after replacing the old one");

	struct WindowState main;
	if (!snapshot(screen, &main) ||
	    !click(io, screen, main.left + 5, main.top + main.borderTop / 2))
		return FALSE;
	for (int retry = 0; retry < 30; retry++)
	{
		if (!snapshot(screen, &main))
			return TRUE;
		Delay(4);
	}
	puts("FAIL: iGame stayed open after the repository editor test");
	return FALSE;
}

#endif
