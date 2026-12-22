/* Check the extracted launcher package and the disposable guest. */
#include "product-identity.h"
#include <stdio.h>
#include <string.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>
#define __NOLIBBASE__
#include <proto/locale.h>
#undef __NOLIBBASE__

struct Library *LocaleBase;
struct Library *IconBase;

static BOOL checkToolIcon(const char *path)
{
	struct DiskObject *icon = GetDiskObject(path);
	BOOL valid = icon && icon->do_Type == WBTOOL && !icon->do_DefaultTool &&
		(!icon->do_ToolTypes || !icon->do_ToolTypes[0]) &&
		(icon->do_Gadget.Flags & GFLG_GADGHIGHBITS) == GFLG_GADGHIMAGE &&
		icon->do_Gadget.GadgetRender && icon->do_Gadget.SelectRender;
	if (icon)
		FreeDiskObject(icon);
	if (!valid)
		printf("FAIL: %s has no Workbench tool icon with two images\n", path);
	return valid;
}

static BOOL languagePreferred(const char *name)
{
	LocaleBase = OpenLibrary("locale.library", 37);
	if (!LocaleBase)
		return FALSE;
	struct Locale *locale = OpenLocale(NULL);
	BOOL correct = locale && locale->loc_PrefLanguages[0] &&
		!strcmp(locale->loc_PrefLanguages[0], name);
	if (locale)
		CloseLocale(locale);
	CloseLibrary(LocaleBase);
	return correct;
}

int main(int argc, char **argv)
{
	IconBase = OpenLibrary("icon.library", 37);
	if (!IconBase)
		return RETURN_ERROR;
	BOOL valid = checkToolIcon("LauncherApp:" APP_FILE_STEM) &&
		checkToolIcon("LauncherApp:" APP_FILE_STEM ".000");
	CloseLibrary(IconBase);
	if (!valid)
		return RETURN_ERROR;
	puts("PASS: both builds have a Workbench tool icon with two images and no tooltypes");
	struct Library *mui = OpenLibrary("muimaster.library", 0);
	if (mui)
	{
		CloseLibrary(mui);
		puts("FAIL: muimaster.library can still be opened");
		return RETURN_ERROR;
	}
	const char *classes[] = { "LIBS:mui/NList.mcc", "LIBS:mui/NListview.mcc", "LIBS:mui/TextEditor.mcc" };
	for (unsigned i = 0; i < sizeof(classes) / sizeof(classes[0]); i++)
	{
		BPTR lock = Lock(classes[i], ACCESS_READ);
		if (lock)
		{
			UnLock(lock);
			printf("FAIL: %s is still installed\n", classes[i]);
			return RETURN_ERROR;
		}
	}
	puts("PASS: MUI and its custom classes are unavailable");
	if (argc == 2)
	{
		const char *name = strcmp(argv[1], "GERMAN") == 0 ? "deutsch" : "fran\347ais";
		if (!languagePreferred(name))
		{
			printf("FAIL: %s is not the system's preferred language\n", argv[1]);
			return RETURN_ERROR;
		}
		printf("PASS: the guest system prefers %s\n", argv[1]);
	}
	return RETURN_OK;
}
