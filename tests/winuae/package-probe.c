/* Run inside the disposable package-test guest before iGame starts. */
#include <stdio.h>
#include <string.h>
#include <proto/dos.h>
#include <proto/exec.h>
#define __NOLIBBASE__
#include <proto/locale.h>
#undef __NOLIBBASE__

struct Library *LocaleBase;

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
	puts("PASS: MUI and the iGame custom classes are unavailable");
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
