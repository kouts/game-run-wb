/* Verify that AmigaOS can open a native Intuition window without MUI. */
#include <exec/types.h>
#include <intuition/intuition.h>
#include <intuition/intuitionbase.h>
#include <proto/dos.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <stdio.h>

struct IntuitionBase *IntuitionBase;

int main(void)
{
    struct Window *window;

    IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 47);
    if (!IntuitionBase) {
        puts("FAIL: intuition.library version 47 unavailable");
        return 10;
    }
    window = OpenWindowTags(NULL,
        WA_Title, (ULONG)"iGame automated window probe",
        WA_Width, 320,
        WA_Height, 100,
        WA_DragBar, TRUE,
        WA_Activate, TRUE,
        TAG_END);
    if (!window) {
        puts("FAIL: unable to open Intuition window");
        CloseLibrary((struct Library *)IntuitionBase);
        return 10;
    }
    Delay(50);
    CloseWindow(window);
    CloseLibrary((struct Library *)IntuitionBase);
    puts("PASS: opened and closed Intuition window without MUI");
    return 0;
}
