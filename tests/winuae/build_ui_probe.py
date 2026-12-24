#!/usr/bin/env python3
"""Build a UI timing copy without changing the production Amiga sources."""

import argparse
from functools import partial
import re
import shutil

from build_scan_probe import present, replace_once
import probe_build
import smoke


def instrument(path, replacements):
    source = path.read_text()
    for before, after in replacements:
        source = replace_once(source, before, after)
    path.write_text(source)


def instrument_app(path):
    wait = '\t\tif (Wait(windowSignal | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)'
    movement = '\tif (moveNativeList(&ui->list, ui->window, move))'
    load = '\tenum SavedListLoadResult loadResult = loadSavedList(&session.savedList);'
    source = path.read_text()
    errors = re.findall(
        r'^\t\treportStartup(?:Error\([^\n]+, catalogMessage\(GLMSG_STARTUP_ERROR_WINDOW\)|'
        r'Failure\(GLMSG_STARTUP_ERROR_WINDOW)\);\n'
        r'\t\tgoto cleanup;\n\t\}\n', source, re.M)
    if len(errors) != 1:
        raise RuntimeError('Cannot identify the native window error boundary')
    first_window = errors[0]
    run_start = '\tstruct Window *window = ui->window;\n\tstruct NativeListView *list = &ui->list;'
    rethink = present(source, '\tsendMessage(ui->object, (Msg)&(ULONG){ WM_RETHINK });', '\tDoMethod(ui->object, WM_RETHINK);')
    selected = '\n\tconst struct GameRecord *game ='
    resize = '\t\t\tif (eventClass == WMHI_NEWSIZE)\n\t\t\t{'
    resize_end = '\t\t\t\tcontinue;\n\t\t\t}\n\t\t\tif (eventClass == WMHI_RAWKEY)'
    instrument(path, (
        ('struct NativeSession\n', '#include "ui_perf_capture.h"\n\nstruct NativeSession\n'),
        ('\tint opened = 0;\n', '\tint opened = 0;\n\tif (!uiPerfOpen())\n\t\tgoto cleanup;\n'),
        ('\ncleanup:\n', '\ncleanup:\n\tuiPerfClose();\n'),
        (load, '\tULONG loadStart = uiPerfStamp();\n' + load +
         '\n\tuiPerfRecord(UI_CSV_LOAD, loadStart);'),
        (first_window, first_window + '\tuiPerfRecord(UI_WINDOW_OPEN, uiPerfStarted);\n'),
        (movement, '\tULONG moveStart = uiPerfStamp();\n'
         '\tBOOL moved = moveNativeList(&ui->list, ui->window, move);\n'
         '\tuiPerfRecord(UI_MOVE, moveStart);\n\tif (moved)'),
        (rethink + selected, '\tULONG detailsStart = uiPerfStamp();\n' + rethink +
         '\n\tuiPerfRecord(UI_PREVIEW_LAYOUT, detailsStart);' + selected),
        (resize, resize + '\n\t\t\t\tULONG resizeStarted = uiPerfStamp();'),
        (resize_end, '\t\t\t\tuiPerfRecord(UI_LAYOUT_MODE, resizeStarted);\n' + resize_end),
        (run_start, run_start + '\n\tuiPerfRecord(UI_STARTUP_READY, uiPerfStarted);\n'
         '\tif (!uiPerfEnd(UI_STARTUP))\n\t\treturn FALSE;\n'
         '\tULONG probeSignal = 1UL << uiPerfPort->mp_SigBit;'),
        (wait, '\t\tULONG signals = Wait(windowSignal | probeSignal | SIGBREAKF_CTRL_C);\n'
         '\t\tif (signals & SIGBREAKF_CTRL_C)'),
        ('\n\t}\n\ndone:\n',
         '\n\t\tif (signals & probeSignal)\n\t\t\tuiPerfCommands(ui);\n\t}\n\ndone:\n'),
    ))


def instrument_list(path):
    source = path.read_text()
    refresh_visit = ('\tstruct GameListRows built = visitGameList(&view->state, &filters, liveGameLibrary.first,\n'
                     '\t\tchange.reselect, addGameRow, &view->rows);')
    detach = ('\tsetNativeAttribute(view->games, window, LISTBROWSER_Labels, ~0UL);\n'
              '\tFreeListBrowserList(&view->rows);')
    attach = ('\tSetGadgetAttrs((struct Gadget *)view->games, NULL, NULL,\n'
              '\t\tLISTBROWSER_Labels, &view->rows, LISTBROWSER_Selected, -1, LISTBROWSER_Top, 0,\n'
              '\t\tTAG_DONE);\n\tsortNativeList(view, window);')
    selection = ('\tSetGadgetAttrs((struct Gadget *)view->games, window, NULL,\n'
                 '\t\tLISTBROWSER_Selected, index, LISTBROWSER_MakeVisible, index, TAG_DONE);')
    # Revisions from 3ca67a9 set these attributes through the shared tag helper.
    if 'SetNativeAttrs(view->games, NULL,' in source:
        attach = ('\tSetNativeAttrs(view->games, NULL,\n'
                  '\t\tValueTag(LISTBROWSER_Labels, &view->rows), ValueTag(LISTBROWSER_Selected, -1),\n'
                  '\t\tFixedTag(Top));\n\tsortNativeList(view, window);')
        selection = ('\tSetNativeAttrs(browser, window,\n'
                     '\t\tValueTag(LISTBROWSER_Selected, index), ValueTag(LISTBROWSER_MakeVisible, index));')
    if 'attachNativeList(view, window);' in source:
        attach = '\tattachNativeList(view, window);'
    if 'attachNativeList(view, window, presorted);' in source:
        attach = '\tattachNativeList(view, window, presorted);'
        start = source.index(detach) + len(detach) + 1
        end = source.index('\n\tif (!built.complete)', start)
        refresh_visit = source[start:end]
    header = present(source, '#include "library_games.h"', '#include "libraryGames.h"')
    instrument(path, (
        (header, header + '\n#include "ui_perf_phases.h"'),
        ('\tstruct Node *row = AllocListBrowserNode(COLUMN_COUNT,',
         '\tuiPerfHit(UI_ROW_ALLOC);\n\tstruct Node *row = AllocListBrowserNode(COLUMN_COUNT,'),
        ('\t\treturn NATIVE_LIST_UNCHANGED;\n',
         '\t\treturn NATIVE_LIST_UNCHANGED;\n\tULONG totalStart = uiPerfStamp();\n'
         '\tULONG started;\n'),
        ('\tif (change.reloadChoices && !refreshChoices(view, window))\n\t\treturn NATIVE_LIST_ERROR;',
         '\tif (change.reloadChoices)\n\t{\n\t\tstarted = uiPerfStamp();\n'
         '\t\tBOOL ready = refreshChoices(view, window);\n'
         '\t\tuiPerfRecord(UI_CHOICES, started);\n\t\tif (!ready)\n\t\t\treturn NATIVE_LIST_ERROR;\n\t}'),
        (detach, '\tstarted = uiPerfStamp();\n' + detach + '\n\tuiPerfRecord(UI_LIST_CLEAR, started);'),
        (refresh_visit, '\tstarted = uiPerfStamp();\n' + refresh_visit + '\n\tuiPerfRecord(UI_LIST_VISIT, started);'),
        (attach, '\tstarted = uiPerfStamp();\n' + attach + '\n\tuiPerfRecord(UI_LIST_ATTACH_SORT, started);'),
        ('\treturn NATIVE_LIST_REFRESHED;', '\tuiPerfRecord(UI_LIST_TOTAL, totalStart);\n\treturn NATIVE_LIST_REFRESHED;'),
        (selection, '\tULONG started = uiPerfStamp();\n' + selection + '\n\tuiPerfRecord(UI_LIST_SELECTION, started);'),
    ))


def instrument_preview(path):
    source = path.read_text()
    wrapper = '''static BOOL loadPicture(struct NativePreview *preview, struct Window *window, const char *path)
{
	ULONG started = uiPerfStamp();
	BOOL loaded = loadMeasuredPicture(preview, window, path);
	uiPerfRecord(UI_GAME_LOAD, started);
	if (loaded)
		uiPerfPicture = UI_GAME_PICTURE;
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
    redraw = '\tredrawNativePreviewGadget(preview->area, window);'
    # From the domain flush to the end of the layout, so any erase and redraw of the page count. Older
    # revisions always laid out the root and read no box afterwards.
    fit_start = '\tFlushLayoutDomainCache((struct Gadget *)root);'
    root_layout = '\tRethinkLayout((struct Gadget *)root, window, NULL, TRUE);\n'
    fit_end = present(source, '\tbox = (const struct IBox *)nativeAttribute(preview->area, SPACE_AreaBox, 0);\n\t}',
                      root_layout)
    fit_record = '\tuiPerfRecord(UI_PREVIEW_LAYOUT, started);\n'
    game_draw = ('\tif (preview->bitmap)\n'
                 '\t\tBltBitMapRastPort(preview->bitmap, 0, 0, render->gpr_RPort, left, top, width, height, 0xc0);')
    icon_calls = source.count('preview->icon = GetDiskObject(')
    if icon_calls != 2:
        raise RuntimeError(f'Expected two preview icon loads, found {icon_calls}')
    path.write_text(source.replace('preview->icon = GetDiskObject(', 'preview->icon = loadMeasuredIcon('))
    header = present(source, '#include "native_preview.h"', '#include "nativePreview.h"')
    instrument(path, (
        (header, header + '\n#include "ui_perf_phases.h"'),
        ('static void clearPreview(struct NativePreview *preview)\n{',
         'static void clearPreview(struct NativePreview *preview)\n{\n\tuiPerfPicture = UI_NO_PICTURE;'
         '\n\tuiPerfGamePreviewDrawn = FALSE;'),
        ('\tif (preview->missingText)', '\tuiPerfHit(UI_RENDER);\n\tif (preview->missingText)'),
        (game_draw, game_draw.replace('\n\t\tBlt', '\n\t{\n\t\tBlt') +
         '\n\t\tif (!uiPerfActive && uiPerfPicture == UI_GAME_PICTURE)\n'
         '\t\t\tuiPerfGamePreviewDrawn = TRUE;\n\t}'),
        ('static BOOL loadPicture(', 'static BOOL loadMeasuredPicture('),
        ('\tObject *picture = NewDTObject(path,',
         '\tuiPerfHit(UI_GAME_DECODE);\n\tObject *picture = NewDTObject(path,'),
        ('static void loadGamePreview(', wrapper + 'static void loadGamePreview('),
        ('\tif (!preview->area)\n\t\treturn;\n',
         '\tif (!preview->area)\n\t\treturn;\n\tULONG started = uiPerfStamp();\n'),
        (redraw, redraw + '\n\tuiPerfRecord(UI_PREVIEW, started);'),
        (fit_start, '\tULONG started = uiPerfStamp();\n\t' + fit_start),
        (fit_end, fit_end + fit_record if fit_end == root_layout else fit_record + '\t' + fit_end),
    ))


def instrument_sources(work, memory_sampling=True):
    for name in ('ui_perf_phases.h', 'ui_perf_capture.h', 'ui_perf_wire_input.h',
                 'benchmark_memory_input.h', 'benchmark_rows_capture.h'):
        shutil.copyfile(smoke.TESTS / name, work / 'src' / name)
    shutil.copyfile(smoke.TESTS.parent / 'library_record_view.h', work / 'src/library_record_view.h')
    if not memory_sampling:
        phases = work / 'src/ui_perf_phases.h'
        phases.write_text('#define UI_PERF_NO_MEMORY_SAMPLING\n' + phases.read_text())
    instrument_app(smoke.native_main_source(work))
    instrument_list(smoke.probe_source_path(work, 'native_list_view.c', 'nativeListView.c'))
    instrument_preview(smoke.probe_source_path(work, 'native_preview.c', 'nativePreview.c'))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    probe_build.add_build_arguments(parser)
    parser.add_argument('--no-memory-sampling', action='store_true',
                        help='measure timing with only the endpoint free-memory reads')
    args = parser.parse_args()
    probe_build.build(args, 'launcher-ui-probe-',
                      partial(instrument_sources, memory_sampling=not args.no_memory_sampling))


if __name__ == '__main__':
    main()
