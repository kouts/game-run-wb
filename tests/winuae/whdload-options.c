/* Append local WHDLoad options to the disposable copy of the real game icon. */
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/icon.h>
#include <workbench/workbench.h>
#include <stdlib.h>
#include <string.h>

struct Library *IconBase;

static BOOL addTestOptions(struct DiskObject *icon, const char *path, BOOL fileLog)
{
	STRPTR *original = icon->do_ToolTypes;
	size_t count = 0;
	while (original[count])
		count++;
	STRPTR *options = calloc(count + 3, sizeof(*options));
	if (!options)
		return FALSE;
	memcpy(options, original, count * sizeof(*options));
	options[count++] = "TIMEOUT=200";
	if (fileLog)
		options[count] = "FILELOG";
	icon->do_ToolTypes = options;
	BOOL saved = PutDiskObject(path, icon);
	icon->do_ToolTypes = original;
	free(options);
	return saved;
}

int main(int argc, char **argv)
{
	const char *path = "GameLaunchTest:Sqrxz/Sqrxz";
	BOOL fileLog = argc != 2 || strcmp(argv[1], "NOFILELOG");
	IconBase = OpenLibrary("icon.library", 37);
	if (!IconBase)
		return RETURN_ERROR;
	struct DiskObject *icon = GetDiskObject(path);
	BOOL saved = icon && icon->do_ToolTypes && addTestOptions(icon, path, fileLog);
	if (icon)
		FreeDiskObject(icon);
	CloseLibrary(IconBase);
	return saved ? RETURN_OK : RETURN_ERROR;
}
