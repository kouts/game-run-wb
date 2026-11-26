/* Test-only creation and inspection of the icons used by the game editors. */

#include <proto/exec.h>
#include <proto/icon.h>
#include <workbench/workbench.h>
#include <stdio.h>
#include <string.h>

struct Library *IconBase;

static const char oldIcon[] = "GameLaunchTest:edits/old";
static const char newIcon[] = "GameLaunchTest:edits/new";
static STRPTR pictureMarker = "*** DON'T EDIT THE FOLLOWING LINES!! ***";
static STRPTR pictureType = "IM1=AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA";

static BOOL writeTestIcon(const char *path, STRPTR *tooltypes)
{
	struct DiskObject *icon = GetDefDiskObject(WBPROJECT);
	if (!icon)
		return FALSE;
	STRPTR *initial = icon->do_ToolTypes;
	icon->do_ToolTypes = tooltypes;
	BOOL saved = PutDiskObject(path, icon);
	icon->do_ToolTypes = initial;
	FreeDiskObject(icon);
	return saved;
}

static BOOL createTestIcons(void)
{
	STRPTR original[] = { "PRELOAD", pictureMarker, pictureType, NULL };
	STRPTR target[] = { pictureMarker, pictureType, NULL };
	return writeTestIcon(oldIcon, original) && writeTestIcon(newIcon, target);
}

static BOOL expectTestIcon(const char *path, const char *value)
{
	struct DiskObject *icon = GetDiskObject(path);
	if (!icon)
	{
		printf("FAIL: could not read icon %s\n", path);
		return FALSE;
	}
	STRPTR *types = icon->do_ToolTypes;
	BOOL matched = types && types[0] && !strcmp(types[0], value) &&
		types[1] && !strcmp(types[1], pictureMarker) &&
		types[2] && !strcmp(types[2], pictureType) && !types[3];
	if (!matched)
	{
		printf("FAIL: unexpected tooltypes for icon %s\n", path);
		for (STRPTR *type = types; type && *type; type++)
			puts(*type);
	}
	FreeDiskObject(icon);
	return matched;
}

int main(int argc, char **argv)
{
	IconBase = OpenLibrary("icon.library", 37);
	if (!IconBase || argc != 2)
		return 10;
	BOOL success = FALSE;
	if (!strcmp(argv[1], "SETUP"))
		success = createTestIcons();
	else if (!strcmp(argv[1], "VERIFY"))
	{
		success = expectTestIcon(oldIcon, "PRELOAD") && expectTestIcon(newIcon, "CUSTOM1=7");
		if (success)
			puts("PASS: only the selected icon changed and its image tooltypes survived");
	}
	CloseLibrary(IconBase);
	return success ? 0 : 10;
}
