/* Disposable-guest OpenURL settings and local URL capture executable. */

#include <exec/libraries.h>
#include <exec/lists.h>
#include <exec/types.h>
#include <proto/exec.h>
#include <stdio.h>
#include <string.h>
#include <utility/tagitem.h>

#define OPENURL_PREFS_VERSION 4
#define OPENURL_TAGBASE 0x81480000UL
#define URL_GETPREFS_MODE (OPENURL_TAGBASE + 20)
#define URL_GETPREFS_MODE_INUSE 3
#define OPENURL_UNF_DISABLED (1UL << 1)

#define CAPTURE_PATH "GameLaunchTest:openurl-fixture \"%u\""
#define CAPTURE_PORT "GAMELAUNCH_TEST_CAPTURE"
#define CAPTURE_LOG "GameLaunchTest:openurl.log"

/* Only fields touched here; the library owns and allocates the complete nodes. */
struct URL_BrowserNodePrefix
{
	struct MinNode node;
	ULONG flags;
	char name[32];
	char path[256];
	char port[32];
};

struct URL_PrefsPrefix
{
	UBYTE version;
	struct MinList browserList;
};

/* OpenURL v7.18 A-vector offsets: GetPrefsA -0x48, FreePrefsA -0x4e, SetPrefsA -0x54. */
static struct URL_PrefsPrefix *getPrefsA(__reg("a6") struct Library *,
	__reg("a0") struct TagItem *) =
	"\tjsr\t-72(a6)";
static void freePrefsA(__reg("a6") struct Library *,
	__reg("a0") struct URL_PrefsPrefix *, __reg("a1") struct TagItem *) =
	"\tjsr\t-78(a6)";
static ULONG setPrefsA(__reg("a6") struct Library *,
	__reg("a0") struct URL_PrefsPrefix *, __reg("a1") struct TagItem *) =
	"\tjsr\t-84(a6)";

static struct URL_PrefsPrefix *getInUsePrefs(struct Library *base)
{
	struct TagItem tags[] = {
		{ URL_GETPREFS_MODE, URL_GETPREFS_MODE_INUSE },
		{ TAG_DONE, 0 }
	};
	return getPrefsA(base, tags);
}

static BOOL verifyCapturePrefs(struct URL_PrefsPrefix *prefs)
{
	struct MinNode *node;
	ULONG enabled = 0;
	BOOL captureFound = FALSE;

	if (!prefs || prefs->version != OPENURL_PREFS_VERSION)
		return FALSE;

	for (node = prefs->browserList.mlh_Head; node && node->mln_Succ; node = node->mln_Succ)
	{
		struct URL_BrowserNodePrefix *browser = (struct URL_BrowserNodePrefix *)node;
		if (!(browser->flags & OPENURL_UNF_DISABLED))
		{
			enabled++;
			if (!strcmp(browser->path, CAPTURE_PATH) && !strcmp(browser->port, CAPTURE_PORT))
				captureFound = TRUE;
		}
	}
	return enabled == 1 && captureFound;
}

static int configureCapture(void)
{
	struct Library *base = OpenLibrary("openurl.library", 7);
	struct URL_PrefsPrefix *prefs;
	struct URL_PrefsPrefix *check;
	struct MinNode *node;
	BOOL first = TRUE;
	ULONG result;
	int status = 10;

	if (!base)
	{
		puts("FAIL: SETUP could not open openurl.library 7 or later");
		return 10;
	}

	prefs = getInUsePrefs(base);
	if (!prefs || prefs->version != OPENURL_PREFS_VERSION)
	{
		puts("FAIL: SETUP could not read version 4 in-use OpenURL preferences");
		goto done;
	}

	for (node = prefs->browserList.mlh_Head; node && node->mln_Succ; node = node->mln_Succ)
	{
		struct URL_BrowserNodePrefix *browser = (struct URL_BrowserNodePrefix *)node;
		if (first)
		{
			if (strlen(CAPTURE_PATH) >= sizeof(browser->path) ||
				strlen(CAPTURE_PORT) >= sizeof(browser->port))
				goto done;
			strcpy(browser->path, CAPTURE_PATH);
			strcpy(browser->port, CAPTURE_PORT);
			browser->flags &= ~OPENURL_UNF_DISABLED;
			first = FALSE;
		}
		else
			browser->flags |= OPENURL_UNF_DISABLED;
	}
	if (first)
	{
		puts("FAIL: SETUP found no OpenURL browser entry to redirect");
		goto done;
	}

	/* Save only to ENV:; the runner's guest disk is disposable. */
	{
		struct TagItem tags[] = { { TAG_DONE, 0 } };
		result = setPrefsA(base, prefs, tags);
	}
	if (!result)
	{
		puts("FAIL: SETUP could not apply the OpenURL capture preferences");
		goto done;
	}

	check = getInUsePrefs(base);
	if (check)
	{
		if (verifyCapturePrefs(check))
			status = 0;
		else
			puts("FAIL: SETUP read back preferences without exactly one capture browser");
		struct TagItem tags[] = { { TAG_DONE, 0 } };
		freePrefsA(base, check, tags);
	}

done:
	if (prefs)
	{
		struct TagItem tags[] = { { TAG_DONE, 0 } };
		freePrefsA(base, prefs, tags);
	}
	CloseLibrary(base);
	return status;
}

static int captureURL(const char *url)
{
	FILE *file = fopen(CAPTURE_LOG, "a");
	int failed;
	if (!file)
		return 20;

	failed = fwrite(url, 1, strlen(url), file) != strlen(url) || fputc('\n', file) == EOF;
	if (fclose(file))
		failed = TRUE;
	return failed ? 20 : 0;
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "SETUP"))
		return configureCapture();
	if (argc == 2)
		return captureURL(argv[1]);
	return 10;
}
