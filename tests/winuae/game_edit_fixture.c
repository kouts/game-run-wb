/* Test-only creation and inspection of the icons used by the game editors. */

#include <proto/exec.h>
#include <proto/icon.h>
#include <workbench/workbench.h>
#include <stdio.h>
#include <string.h>

struct Library *IconBase;

static const char oldIcon[] = "LauncherTest:edits/old";
static const char newIcon[] = "LauncherTest:edits/new";
static const char tiedIcon[] = "LauncherTest:edits/tied";
static const char extraTool[] = "LauncherTest:edits/extra";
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
	struct DiskObject *tool = GetDefDiskObject(WBTOOL);
	if (!tool)
		return FALSE;
	BOOL savedTool = PutDiskObject(extraTool, tool);
	FreeDiskObject(tool);
	return savedTool && writeTestIcon(oldIcon, original) && writeTestIcon(newIcon, target) &&
		writeTestIcon(tiedIcon, target);
}

static BOOL expectTestIcon(const char *path, const char *value, const char *second)
{
	struct DiskObject *icon = GetDiskObject(path);
	if (!icon)
	{
		printf("FAIL: could not read icon %s\n", path);
		return FALSE;
	}
	STRPTR *types = icon->do_ToolTypes;
	BOOL matched = types && types[0] && !strcmp(types[0], value);
	if (matched && second)
		matched = types[1] && !strcmp(types[1], second);
	int image = second ? 2 : 1;
	matched = matched && types[image] && !strcmp(types[image], pictureMarker) &&
		types[image + 1] && !strcmp(types[image + 1], pictureType) && !types[image + 2];
	if (!matched)
	{
		printf("FAIL: unexpected tooltypes for icon %s\n", path);
		for (STRPTR *type = types; type && *type; type++)
			puts(*type);
	}
	FreeDiskObject(icon);
	return matched;
}

static BOOL isNewIconsEntry(const char *entry)
{
	return !strncmp(entry, "*** DON'T EDIT", 14) ||
		strncmp(entry, "IM1=", 4) == 0 || strncmp(entry, "IM2=", 4) == 0;
}

static STRPTR *nextNewIconsEntry(STRPTR *entries)
{
	while (*entries && !isNewIconsEntry(*entries))
		entries++;
	return entries;
}

static BOOL expectSqrxzIcon(void)
{
	struct DiskObject *original = GetDiskObject("LauncherTest:Sqrxz-after-cancel");
	struct DiskObject *saved = GetDiskObject("LauncherTest:Sqrxz/Sqrxz");
	BOOL matched = original && saved && original->do_ToolTypes && saved->do_ToolTypes;
	unsigned count = 0;
	if (matched)
	{
		STRPTR *before = nextNewIconsEntry(original->do_ToolTypes);
		STRPTR *after = nextNewIconsEntry(saved->do_ToolTypes);
		BOOL firstImage = FALSE, secondImage = FALSE;
		while (*before && *after && !strcmp(*before, *after))
		{
			firstImage |= !strncmp(*before, "IM1=", 4);
			secondImage |= !strncmp(*before, "IM2=", 4);
			before = nextNewIconsEntry(before + 1);
			after = nextNewIconsEntry(after + 1);
			count++;
		}
		matched = firstImage && secondImage && !*before && !*after;
		const char *const editable[] = { "CUSTOM1=7", "IMAGE=foo", "SLAVE=Sqrxz.Slave", "PRELOAD" };
		for (size_t i = 0; matched && i < sizeof(editable) / sizeof(editable[0]); i++)
			matched = saved->do_ToolTypes[i] && !strcmp(saved->do_ToolTypes[i], editable[i]);
	}
	if (original)
		FreeDiskObject(original);
	if (saved)
		FreeDiskObject(saved);
	if (matched)
		printf("PASS: %u ordered NewIcons tooltypes and IMAGE=foo survived Save in order\n", count);
	else
		puts("FAIL: native icon readback changed the NewIcons payload or ordinary tooltypes");
	return matched;
}

int main(int argc, char **argv)
{
	IconBase = OpenLibrary("icon.library", 37);
	if (!IconBase)
		return 10;
	if (argc <= 1)
	{
		FILE *played = fopen("LauncherTest:edits/played.marker", "w");
		BOOL wrote = played && fputs("played\n", played) >= 0;
		if (played && fclose(played))
			wrote = FALSE;
		CloseLibrary(IconBase);
		return wrote ? 0 : 11;
	}
	if (argc != 2)
	{
		CloseLibrary(IconBase);
		return 10;
	}
	BOOL success = FALSE;
	if (!strcmp(argv[1], "SETUP"))
		success = createTestIcons();
	else if (!strcmp(argv[1], "VERIFY"))
	{
		success = expectTestIcon(oldIcon, "PRELOAD", NULL) && expectTestIcon(newIcon, "CUSTOM1=7", NULL);
		if (success)
			puts("PASS: only the selected icon changed and its image tooltypes survived");
	}
	else if (!strcmp(argv[1], "VERIFY-TIED"))
		success = expectTestIcon(tiedIcon, "CUSTOM2=8", NULL);
	else if (!strcmp(argv[1], "VERIFY-RECENT"))
		success = expectTestIcon(tiedIcon, "CUSTOM3=9", "CUSTOM2=8");
	else if (!strcmp(argv[1], "VERIFY-SQRXZ"))
		success = expectSqrxzIcon();
	CloseLibrary(IconBase);
	return success ? 0 : 10;
}
