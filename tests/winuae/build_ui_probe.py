#!/usr/bin/env python3
"""Build a UI timing copy without changing the production Amiga sources."""

import argparse
from pathlib import Path
import shutil
import tempfile

import smoke
from build_scan_probe import replace_once


def instrument(path, replacements):
    source = path.read_text()
    for before, after in replacements:
        source = replace_once(source, before, after)
    path.write_text(source)


def instrument_app(path):
    wait = '\t\tif (Wait(windowSignal | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)'
    movement = '\tif (moveNativeList(&ui->list, ui->window, move))'
    load = '\tenum SavedListLoadResult loadResult = loadSavedList(&session.savedList);'
    first_window = '\t\tfprintf(stderr, "iGame: %s\\n", GetMBString(MSG_NativeWindowFailed));\n'
    first_window += '\t\tgoto cleanup;\n\t}\n'
    legacy_sort = '\tsortNativeList(list, window);'
    source = path.read_text()
    run_start = legacy_sort if legacy_sort in source else '\tstruct NativeListView *list = &ui->list;'
    ready = run_start
    if run_start == legacy_sort:
        ready = ('\tULONG sortStart = uiPerfStamp();\n' + legacy_sort +
                 '\n\tuiPerfRecord(UI_LIST_ATTACH_SORT, sortStart);')
    instrument(path, (
        ('struct NativeSession\n', '#include "ui-perf-capture.h"\n\nstruct NativeSession\n'),
        ('\tint opened = 0;\n', '\tint opened = 0;\n\tif (!uiPerfOpen())\n\t\tgoto cleanup;\n'),
        ('cleanup:\n\tif (ui.object)', 'cleanup:\n\tuiPerfClose();\n\tif (ui.object)'),
        (load, '\tULONG loadStart = uiPerfStamp();\n' + load +
         '\n\tuiPerfRecord(UI_CSV_LOAD, loadStart);'),
        (first_window, first_window + '\tuiPerfRecord(UI_WINDOW_OPEN, uiPerfStarted);\n'),
        (movement, '\tULONG moveStart = uiPerfStamp();\n'
         '\tBOOL moved = moveNativeList(&ui->list, ui->window, move);\n'
         '\tuiPerfRecord(UI_MOVE, moveStart);\n\tif (moved)'),
        (run_start, ready + '\n\tuiPerfRecord(UI_STARTUP_READY, uiPerfStarted);\n'
         '\tif (!uiPerfEnd(UI_STARTUP))\n\t\treturn FALSE;\n'
         '\tULONG probeSignal = 1UL << uiPerfPort->mp_SigBit;'),
        (wait, '\t\tULONG signals = Wait(windowSignal | probeSignal | SIGBREAKF_CTRL_C);\n'
         '\t\tif (signals & SIGBREAKF_CTRL_C)'),
        ('\n\t}\n\ndone:\n\tif (statsChanged)',
         '\n\t\tif (signals & probeSignal)\n\t\t\tuiPerfCommands(ui);\n\t}\n\ndone:\n\tif (statsChanged)'),
    ))


def instrument_list(path):
    startup_visit = ('\tstruct GameListRows built = visitGameList(&view->state, &initial, getSlavesListHead(),\n'
                     '\t\tNULL, addGameRow, &view->rows);')
    edit_choices = 'const slavesList *choiceGame =' in path.read_text()
    full_arg = ', NULL' if edit_choices else ''
    edit_arg = ', choiceGame' if edit_choices else ''
    build_genres = f'buildGenreRows(&view->genreRows{full_arg})'
    build_chipsets = f'buildChipsetLabels(&view->chipsetLabels{full_arg})'
    refresh_genres = f'refreshGenres(view, window, change.keepGenre{edit_arg})'
    refresh_chipsets = f'refreshChipsets(view, window{edit_arg})'
    choices = ('\tif (!built.complete ||\n'
               f'\t    (sidePanel && (!{build_genres} || !{build_chipsets})))')
    refresh_choices = ('\tif (change.reloadChoices &&\n'
                       f'\t    (!{refresh_genres} || !{refresh_chipsets}))\n'
                       '\t\treturn NATIVE_LIST_ERROR;')
    detach = ('\tSetGadgetAttrs((struct Gadget *)view->games, window, NULL,\n'
              '\t\tLISTBROWSER_Labels, ~0UL, TAG_DONE);\n\tFreeListBrowserList(&view->rows);')
    refresh_visit = ('\tstruct GameListRows built = visitGameList(&view->state, &filters, getSlavesListHead(),\n'
                     '\t\tchange.reselect, addGameRow, &view->rows);')
    attach = ('\tSetGadgetAttrs((struct Gadget *)view->games, window, NULL,\n'
              '\t\tLISTBROWSER_Labels, &view->rows, LISTBROWSER_Selected, -1, LISTBROWSER_Top, 0,\n'
              '\t\tTAG_DONE);\n\tsortNativeList(view, window);')
    if attach not in path.read_text():
        attach = attach.replace('window, NULL', 'NULL, NULL', 1)
    selection = ('\tSetGadgetAttrs((struct Gadget *)view->games, window, NULL,\n'
                 '\t\tLISTBROWSER_Selected, index, LISTBROWSER_MakeVisible, index, TAG_DONE);')
    legacy_startup = (
        (startup_visit, '\tULONG started = uiPerfStamp();\n' + startup_visit +
         '\n\tuiPerfRecord(UI_LIST_VISIT, started);'),
        (choices, '\tBOOL ready = TRUE;\n\tif (built.complete && sidePanel)\n\t{\n'
         '\t\tstarted = uiPerfStamp();\n'
         f'\t\tready = {build_genres} && {build_chipsets};\n'
         '\t\tuiPerfRecord(UI_CHOICES, started);\n\t}\n\tif (!built.complete || !ready)'),
    ) if startup_visit in path.read_text() else ()
    instrument(path, (
        ('#include "strfuncs.h"', '#include "strfuncs.h"\n#include "ui-perf-phases.h"'),
        ('\tstruct Node *row = AllocListBrowserNode(COLUMN_COUNT,',
         '\tuiPerfHit(UI_ROW_ALLOC);\n\tstruct Node *row = AllocListBrowserNode(COLUMN_COUNT,'),
        *legacy_startup,
        ('\t\treturn NATIVE_LIST_UNCHANGED;\n\tif (event',
         '\t\treturn NATIVE_LIST_UNCHANGED;\n\tULONG totalStart = uiPerfStamp();\n'
         '\tULONG started;\n\tif (event'),
        (refresh_choices, '\tif (change.reloadChoices)\n\t{\n\t\tstarted = uiPerfStamp();\n'
         f'\t\tBOOL ready = {refresh_genres} && {refresh_chipsets};\n'
         '\t\tuiPerfRecord(UI_CHOICES, started);\n\t\tif (!ready)\n\t\t\treturn NATIVE_LIST_ERROR;\n\t}'),
        (detach, '\tstarted = uiPerfStamp();\n' + detach + '\n\tuiPerfRecord(UI_LIST_CLEAR, started);'),
        (refresh_visit, '\tstarted = uiPerfStamp();\n' + refresh_visit + '\n\tuiPerfRecord(UI_LIST_VISIT, started);'),
        (attach, '\tstarted = uiPerfStamp();\n' + attach + '\n\tuiPerfRecord(UI_LIST_ATTACH_SORT, started);'),
        ('\treturn NATIVE_LIST_REFRESHED;', '\tuiPerfRecord(UI_LIST_TOTAL, totalStart);\n\treturn NATIVE_LIST_REFRESHED;'),
        (selection, '\tULONG started = uiPerfStamp();\n' + selection + '\n\tuiPerfRecord(UI_LIST_SELECTION, started);'),
    ))


def instrument_preview(path):
    rethink = 'DoMethod(windowObject, WM_RETHINK);'
    wrapper = '''static BOOL loadPicture(struct NativePreview *preview, struct Window *window, const char *path)
{
	BOOL fallback = !strcmp(path, DEFAULT_SCREENSHOT_FILE);
	ULONG started = uiPerfStamp();
	BOOL loaded = loadMeasuredPicture(preview, window, path);
	uiPerfRecord(fallback ? UI_DEFAULT_LOAD : UI_GAME_LOAD, started);
	if (loaded)
		uiPerfPicture = fallback ? UI_DEFAULT_PICTURE : UI_GAME_PICTURE;
	return loaded;
}

static struct DiskObject *loadMeasuredIcon(const char *path)
{
	ULONG started = uiPerfStamp();
	struct DiskObject *icon = GetDiskObject(path);
	uiPerfRecord(UI_ICON_ATTEMPT, started);
	if (icon)
		uiPerfPicture = UI_ICON_PICTURE;
	return icon;
}

'''
    instrument(path, (
        ('#include "strfuncs.h"', '#include "strfuncs.h"\n#include "ui-perf-phases.h"'),
        ('static void clearPreview(struct NativePreview *preview)\n{',
         'static void clearPreview(struct NativePreview *preview)\n{\n\tuiPerfPicture = UI_NO_PICTURE;'),
        ('\tconst struct NativePreview *preview = hook->h_Data;',
         '\tuiPerfHit(UI_RENDER);\n\tconst struct NativePreview *preview = hook->h_Data;'),
        ('static BOOL loadPicture(', 'static BOOL loadMeasuredPicture('),
        ('\tObject *picture = NewDTObject(path,',
         '\tuiPerfHit(!strcmp(path, DEFAULT_SCREENSHOT_FILE) ? UI_DEFAULT_DECODE : UI_GAME_DECODE);\n'
         '\tObject *picture = NewDTObject(path,'),
        ('static void loadGamePreview(', wrapper + 'static void loadGamePreview('),
        ('\t\t\tpreview->icon = GetDiskObject(path);', '\t\t\tpreview->icon = loadMeasuredIcon(path);'),
        ('\t\t\tpreview->icon = GetDiskObject(game->path);', '\t\t\tpreview->icon = loadMeasuredIcon(game->path);'),
        ('\tif (!preview->area)\n\t\treturn;\n',
         '\tif (!preview->area)\n\t\treturn;\n\tULONG started = uiPerfStamp();\n'),
        ('\tDoGadgetMethodA((struct Gadget *)preview->area, window, NULL, (Msg)&render);',
         '\tDoGadgetMethodA((struct Gadget *)preview->area, window, NULL, (Msg)&render);\n'
         '\tuiPerfRecord(UI_PREVIEW, started);'),
        (rethink, 'uiPerfRethink(windowObject);'),
        ('void configureNativePreview(', 'static void uiPerfRethink(Object *windowObject)\n'
         '{\n\tULONG started = uiPerfStamp();\n\t' + rethink +
         '\n\tuiPerfRecord(UI_PREVIEW_LAYOUT, started);\n}\n\nvoid configureNativePreview('),
    ))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='igame-ui-probe-') as directory:
        work = Path(directory)
        for name in ('src', 'assets'):
            shutil.copytree(smoke.ROOT / name, work / name)
        shutil.copyfile(smoke.ROOT / 'Makefile.docker', work / 'Makefile.docker')
        for name in ('ui-perf-phases.h', 'ui-perf-capture.h', 'ui-perf-wire-input.h'):
            shutil.copyfile(smoke.TESTS / name, work / 'src' / name)
        instrument_app(work / 'src/iGameNative.c')
        instrument_list(work / 'src/nativeListView.c')
        instrument_preview(work / 'src/nativePreview.c')
        smoke.run(str(smoke.VBCC), str(work), 'make', '-f', 'Makefile.docker', 'iGame.native')
        shutil.copyfile(work / 'build/iGame', args.output)


if __name__ == '__main__':
    main()
