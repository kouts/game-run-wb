#ifndef IGAME_MUI_LIST_OBSERVER_H
#define IGAME_MUI_LIST_OBSERVER_H

/* Include after iGame's declarations, immediately before main. */
#include <stdio.h>
#include <string.h>
#include <libraries/mui.h>
#include <mui/NListview_mcc.h>
#include <clib/alib_protos.h>
#include <proto/intuition.h>

static void observeParityRect(FILE *out, Object *object)
{
    ULONG x = 0, y = 0, width = 0, height = 0;

    GetAttr(MUIA_LeftEdge, object, &x);
    GetAttr(MUIA_TopEdge, object, &y);
    GetAttr(MUIA_Width, object, &width);
    GetAttr(MUIA_Height, object, &height);
    fprintf(out, "%ld %ld %ld %ld\n", (long)x, (long)y,
            (long)width, (long)height);
}

static void observeParityList(void)
{
    static int rectsWritten = 0;
    char stage[128];
    FILE *file;
    ULONG genre = 0, chipset = 0, count = 0, i;

    if (!rectsWritten)
    {
        rectsWritten = 1;
        file = fopen("IGAMETEST:parity-rects.txt", "w");
        if (file)
        {
            observeParityRect(file, app->LV_GamesList);
            observeParityRect(file, app->CY_FilterList);
            observeParityRect(file, app->STR_Filter);
            observeParityRect(file, app->LV_GenresList);
            observeParityRect(file, app->CY_ChipsetList);
            fclose(file);
        }
    }

    file = fopen("IGAMETEST:parity-step.txt", "r");
    if (!file)
        return;
    if (!fgets(stage, sizeof(stage), file))
    {
        fclose(file);
        return;
    }
    fclose(file);
    stage[strcspn(stage, "\n")] = '\0';

    GetAttr(MUIA_List_Active, app->LV_GenresList, &genre);
    GetAttr(MUIA_Cycle_Active, app->CY_ChipsetList, &chipset);
    GetAttr(MUIA_NList_Entries, app->LV_GamesList, &count);
    file = fopen("IGAMETEST:parity-rows.tsv", "a");
    if (!file)
        return;
    fprintf(file, "%s\t%ld\t%lu\t%lu", stage, (long)genre,
            (unsigned long)chipset, (unsigned long)count);
    for (i = 0; i < count; i++)
    {
        const char *title = NULL;
        DoMethod(app->LV_GamesList, MUIM_NList_GetEntry, i, &title);
        fprintf(file, "\t%s", title ? title : "");
    }
    fputc('\n', file);
    fclose(file);
}

#endif
