/* Launch the packaged tool through Workbench, using its installed icon. */
#include <dos/dos.h>
#include <proto/exec.h>
#include <proto/wb.h>

struct Library *WorkbenchBase;

int main(int argc, char **argv)
{
	if (argc != 2)
		return RETURN_ERROR;
	WorkbenchBase = OpenLibrary("workbench.library", 44);
	if (!WorkbenchBase)
		return RETURN_ERROR;
	BOOL opened = OpenWorkbenchObject(argv[1], TAG_DONE);
	CloseLibrary(WorkbenchBase);
	return opened ? RETURN_OK : RETURN_ERROR;
}
