#!/usr/bin/env python3
"""Build a UI timing copy without changing the production Amiga sources."""

import argparse
from functools import partial
import re
import shutil

from build_scan_probe import replace_once
import probe_build
import smoke


def instrument(path, replacements):
    source = path.read_text()
    for before, after in replacements:
        source = replace_once(source, before, after)
    path.write_text(source)


def measure_layout_mode(source):
    """Time each applyLayoutMode call, including NEWSIZE events that keep the current layout."""
    definitions = list(re.finditer(r'^static (\w+) applyLayoutMode\(([^)]*)\)\n\{', source, re.M))
    if len(definitions) != 1:
        raise ValueError(f'Expected one applyLayoutMode definition, found {len(definitions)}')
    kind, parameters = definitions[0].groups()
    names = ', '.join(re.split(r'[\s*]+', parameter.strip())[-1] for parameter in parameters.split(','))
    call = f'applyMeasuredLayoutMode({names})'
    body = (f'\t{call};\n\tuiPerfRecord(UI_LAYOUT_MODE, started);\n' if kind == 'void' else
            f'\t{kind} result = {call};\n\tuiPerfRecord(UI_LAYOUT_MODE, started);\n\treturn result;\n')
    wrapper = (f'static {kind} applyMeasuredLayoutMode({parameters});\n\n'
               f'static {kind} applyLayoutMode({parameters})\n{{\n\tULONG started = uiPerfStamp();\n{body}}}\n\n'
               f'static {kind} applyMeasuredLayoutMode({parameters})\n{{')
    start, end = definitions[0].span()
    return source[:start] + wrapper + source[end:]


def instrument_app(path):
    wait = '\t\tif (Wait(windowSignal | SIGBREAKF_CTRL_C) & SIGBREAKF_CTRL_C)'
    movement = '\tif (moveNativeList(&ui->list, ui->window, move))'
    load = '\tenum SavedListLoadResult loadResult = loadSavedList(&session.savedList);'
    source = path.read_text()
    single_layout = 'static Object *newChoiceRow(' in source
    lookup = smoke.catalog_lookup_name(source)
    window_failure = (f'{lookup}(GLMSG_STARTUP_ERROR_WINDOW)' if 'nativeLocale.h' in source else
                      'GetMBString(MSG_NativeWindowFailed)')
    if 'static void reportStartupError(' in source:
        print_error = r'reportStartupError\('
    else:
        print_error = ('formatFile' if '#include "formatText.h"' in source else 'fprintf') + r'\(stderr, '
    errors = re.findall(
        rf'^\t\t{print_error}[^\n]+, {re.escape(window_failure)}\);\n'
        r'\t\tgoto cleanup;\n\t\}\n', source, re.M)
    if len(errors) != 1:
        raise RuntimeError('Cannot identify the native window error boundary')
    first_window = errors[0]
    legacy_sort = '\tsortNativeList(list, window);'
    run_start = legacy_sort if legacy_sort in source else '\tstruct NativeListView *list = &ui->list;'
    if single_layout:
        run_start = '\tstruct Window *window = ui->window;\n' + run_start
    ready = run_start
    if run_start == legacy_sort:
        ready = ('\tULONG sortStart = uiPerfStamp();\n' + legacy_sort +
                 '\n\tuiPerfRecord(UI_LIST_ATTACH_SORT, sortStart);')
    record = 'struct GameRecord' if '#include "libraryGames.h"' in source else 'slavesList'
    rethink = '\tDoMethod(ui->object, WM_RETHINK);' if single_layout else '\trethinkLayout(ui);'
    details_rethink = f'{rethink}\n\tconst {record} *game ='
    details_layout = ((details_rethink, '\tULONG detailsStart = uiPerfStamp();\n'
                       f'{rethink}\n\tuiPerfRecord(UI_PREVIEW_LAYOUT, detailsStart);\n'
                       f'\tconst {record} *game ='),) if details_rethink in source else ()
    resize = '\t\t\tif (eventClass == WMHI_NEWSIZE)\n\t\t\t{'
    resize_end = '\t\t\t\tcontinue;\n\t\t\t}\n\t\t\tif (eventClass == WMHI_RAWKEY)'
    resize_layout = (
        (resize, resize + '\n\t\t\t\tULONG resizeStarted = uiPerfStamp();'),
        (resize_end, '\t\t\t\tuiPerfRecord(UI_LAYOUT_MODE, resizeStarted);\n' + resize_end),
    ) if single_layout else ()
    instrument(path, (
        ('struct NativeSession\n', '#include "ui-perf-capture.h"\n\nstruct NativeSession\n'),
        ('\tint opened = 0;\n', '\tint opened = 0;\n\tif (!uiPerfOpen())\n\t\tgoto cleanup;\n'),
        ('\ncleanup:\n', '\ncleanup:\n\tuiPerfClose();\n'),
        (load, '\tULONG loadStart = uiPerfStamp();\n' + load +
         '\n\tuiPerfRecord(UI_CSV_LOAD, loadStart);'),
        (first_window, first_window + '\tuiPerfRecord(UI_WINDOW_OPEN, uiPerfStarted);\n'),
        (movement, '\tULONG moveStart = uiPerfStamp();\n'
         '\tBOOL moved = moveNativeList(&ui->list, ui->window, move);\n'
         '\tuiPerfRecord(UI_MOVE, moveStart);\n\tif (moved)'),
        *details_layout,
        *resize_layout,
        (run_start, ready + '\n\tuiPerfRecord(UI_STARTUP_READY, uiPerfStarted);\n'
         '\tif (!uiPerfEnd(UI_STARTUP))\n\t\treturn FALSE;\n'
         '\tULONG probeSignal = 1UL << uiPerfPort->mp_SigBit;'),
        (wait, '\t\tULONG signals = Wait(windowSignal | probeSignal | SIGBREAKF_CTRL_C);\n'
         '\t\tif (signals & SIGBREAKF_CTRL_C)'),
        ('\n\t}\n\ndone:\n\tif (statsChanged)',
         '\n\t\tif (signals & probeSignal)\n\t\t\tuiPerfCommands(ui);\n\t}\n\ndone:\n\tif (statsChanged)'),
    ))
    if not single_layout:
        path.write_text(measure_layout_mode(path.read_text()))


def instrument_list(path):
    source = path.read_text()
    head = 'liveGameLibrary.first' if 'liveGameLibrary.first' in source else 'getSlavesListHead()'
    startup_visit = (f'\tstruct GameListRows built = visitGameList(&view->state, &initial, {head},\n'
                     '\t\tNULL, addGameRow, &view->rows);')
    edit_choices = 'const slavesList *choiceGame =' in source
    full_arg = ', NULL' if edit_choices else ''
    edit_arg = ', choiceGame' if edit_choices else ''
    build_genres = f'buildGenreRows(&view->genreRows{full_arg})'
    build_chipsets = f'buildChipsetLabels(&view->chipsetLabels{full_arg})'
    refresh_genres = f'refreshGenres(view, window, change.keepGenre{edit_arg})'
    refresh_chipsets = f'refreshChipsets(view, window{edit_arg})'
    choices = ('\tif (!built.complete ||\n'
               f'\t    (sidePanel && (!{build_genres} || !{build_chipsets})))')
    if 'static BOOL refreshChoices(' in source:
        refresh_condition = 'refreshChoices(view, window)'
        if 'BOOL reloaded)' in source:
            refresh_condition = 'refreshChoices(view, window, event == GAME_LIST_RELOAD)'
        refresh_choices = f'\tif (change.reloadChoices && !{refresh_condition})\n\t\treturn NATIVE_LIST_ERROR;'
    else:
        refresh_condition = f'{refresh_genres} && {refresh_chipsets}'
        refresh_choices = ('\tif (change.reloadChoices &&\n'
                           f'\t    (!{refresh_genres} || !{refresh_chipsets}))\n'
                           '\t\treturn NATIVE_LIST_ERROR;')
    detach = ('\tSetGadgetAttrs((struct Gadget *)view->games, window, NULL,\n'
              '\t\tLISTBROWSER_Labels, ~0UL, TAG_DONE);\n\tFreeListBrowserList(&view->rows);')
    if 'setNativeAttribute(view->games, window, LISTBROWSER_Labels' in source:
        detach = ('\tsetNativeAttribute(view->games, window, LISTBROWSER_Labels, ~0UL);\n'
                  '\tFreeListBrowserList(&view->rows);')
    refresh_visit = (f'\tstruct GameListRows built = visitGameList(&view->state, &filters, {head},\n'
                     '\t\tchange.reselect, addGameRow, &view->rows);')
    attach = ('\tSetGadgetAttrs((struct Gadget *)view->games, window, NULL,\n'
              '\t\tLISTBROWSER_Labels, &view->rows, LISTBROWSER_Selected, -1, LISTBROWSER_Top, 0,\n'
              '\t\tTAG_DONE);\n\tsortNativeList(view, window);')
    if attach not in source:
        attach = attach.replace('window, NULL', 'NULL, NULL', 1)
    selection = ('\tSetGadgetAttrs((struct Gadget *)view->games, window, NULL,\n'
                 '\t\tLISTBROWSER_Selected, index, LISTBROWSER_MakeVisible, index, TAG_DONE);')
    if 'SetNativeAttrs(view->games, NULL,' in source:
        attach = ('\tSetNativeAttrs(view->games, NULL,\n'
                  '\t\tValueTag(LISTBROWSER_Labels, &view->rows), ValueTag(LISTBROWSER_Selected, -1),\n'
                  '\t\tFixedTag(Top));\n\tsortNativeList(view, window);')
        selection = ('\tSetNativeAttrs(browser, window,\n'
                     '\t\tValueTag(LISTBROWSER_Selected, index), ValueTag(LISTBROWSER_MakeVisible, index));')
    legacy_startup = (
        (startup_visit, '\tULONG started = uiPerfStamp();\n' + startup_visit +
         '\n\tuiPerfRecord(UI_LIST_VISIT, started);'),
        (choices, '\tBOOL ready = TRUE;\n\tif (built.complete && sidePanel)\n\t{\n'
         '\t\tstarted = uiPerfStamp();\n'
         f'\t\tready = {build_genres} && {build_chipsets};\n'
         '\t\tuiPerfRecord(UI_CHOICES, started);\n\t}\n\tif (!built.complete || !ready)'),
    ) if startup_visit in source else ()
    instrument(path, (
        ('#include "strfuncs.h"', '#include "strfuncs.h"\n#include "ui-perf-phases.h"'),
        ('\tstruct Node *row = AllocListBrowserNode(COLUMN_COUNT,',
         '\tuiPerfHit(UI_ROW_ALLOC);\n\tstruct Node *row = AllocListBrowserNode(COLUMN_COUNT,'),
        *legacy_startup,
        ('\t\treturn NATIVE_LIST_UNCHANGED;\n',
         '\t\treturn NATIVE_LIST_UNCHANGED;\n\tULONG totalStart = uiPerfStamp();\n'
         '\tULONG started;\n'),
        (refresh_choices, '\tif (change.reloadChoices)\n\t{\n\t\tstarted = uiPerfStamp();\n'
         f'\t\tBOOL ready = {refresh_condition};\n'
         '\t\tuiPerfRecord(UI_CHOICES, started);\n\t\tif (!ready)\n\t\t\treturn NATIVE_LIST_ERROR;\n\t}'),
        (detach, '\tstarted = uiPerfStamp();\n' + detach + '\n\tuiPerfRecord(UI_LIST_CLEAR, started);'),
        (refresh_visit, '\tstarted = uiPerfStamp();\n' + refresh_visit + '\n\tuiPerfRecord(UI_LIST_VISIT, started);'),
        (attach, '\tstarted = uiPerfStamp();\n' + attach + '\n\tuiPerfRecord(UI_LIST_ATTACH_SORT, started);'),
        ('\treturn NATIVE_LIST_REFRESHED;', '\tuiPerfRecord(UI_LIST_TOTAL, totalStart);\n\treturn NATIVE_LIST_REFRESHED;'),
        (selection, '\tULONG started = uiPerfStamp();\n' + selection + '\n\tuiPerfRecord(UI_LIST_SELECTION, started);'),
    ))


def instrument_preview(path):
    rethink = 'DoMethod(windowObject, WM_RETHINK);'
    source = path.read_text()
    legacy_layout = (
        (rethink, 'uiPerfRethink(windowObject);'),
        ('void configureNativePreview(', 'static void uiPerfRethink(Object *windowObject)\n'
         '{\n\tULONG started = uiPerfStamp();\n\t' + rethink +
         '\n\tuiPerfRecord(UI_PREVIEW_LAYOUT, started);\n}\n\nvoid configureNativePreview('),
    ) if rethink in source else ()
    fit_layout = '\tRethinkLayout((struct Gadget *)root, window, NULL, TRUE);'
    live_layout = ((fit_layout,
                    '\tULONG started = uiPerfStamp();\n' + fit_layout +
                    '\n\tuiPerfRecord(UI_PREVIEW_LAYOUT, started);'),) if fit_layout in source else ()
    cached = 'static void showFallbackPreview(' in source
    has_default = 'DEFAULT_SCREENSHOT_FILE' in source
    area_return = 'return FALSE;' if 'BOOL updateNativePreview(' in source else 'return;'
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
    if not has_default:
        wrapper = wrapper.replace('!strcmp(path, DEFAULT_SCREENSHOT_FILE)', 'FALSE')
    render = '\tstruct gpRender render = { GM_RENDER, NULL, window->RPort, GREDRAW_REDRAW };'
    redraw = '\tredrawNativePreviewGadget(preview->area, window);'
    render_hook = '\tif (preview->missingText)'
    if redraw not in source:
        redraw = '\tDoGadgetMethodA((struct Gadget *)preview->area, window, NULL, (Msg)&render);'
        render_hook = '\tconst struct NativePreview *preview = hook->h_Data;'
    # A cached fallback is shown without loading, so report what renderPreview will draw.
    shown = ((render, '\tuiPerfShowPicture(preview);\n' + render),
             ('void updateNativePreview(', '''static void uiPerfShowPicture(const struct NativePreview *preview)
{
	uiPerfPicture = preview->bitmap ? UI_GAME_PICTURE : preview->icon ? UI_ICON_PICTURE :
		preview->showFallback ? UI_DEFAULT_PICTURE : UI_NO_PICTURE;
}

void updateNativePreview(''')) if cached else ()
    icon_calls = source.count('preview->icon = GetDiskObject(')
    if icon_calls != 2:
        raise RuntimeError(f'Expected two preview icon loads, found {icon_calls}')
    path.write_text(source.replace('preview->icon = GetDiskObject(', 'preview->icon = loadMeasuredIcon('))
    loader = 'static void showFallbackPreview(' if cached else 'static void loadGamePreview('
    blit = ('\t\t\tBltBitMapRastPort(bitmap, 0, 0, render->gpr_RPort,\n'
            '\t\t\t\tbox->Left + (box->Width - width) / 2, box->Top, width, height, 0xc0);')
    # Observe the actual fallback draw after timing, including the box fit check.
    fallback_draw = (('\t\tif (width <= box->Width && height <= box->Height)\n' + blit,
                      '\t\tif (width <= box->Width && height <= box->Height)\n\t\t{\n' + blit +
                      '\n\t\t\tif (!uiPerfActive && bitmap == preview->fallbackBitmap)\n'
                      '\t\t\t\tuiPerfFallbackDrawn = TRUE;\n\t\t}'),) if cached else ()
    game_draw = ('\tif (preview->bitmap)\n'
                 '\t\tBltBitMapRastPort(preview->bitmap, 0, 0, render->gpr_RPort, left, top, width, height, 0xc0);')
    game_preview_draw = ((game_draw, game_draw.replace('\n\t\tBlt', '\n\t{\n\t\tBlt') +
                          '\n\t\tif (!uiPerfActive && uiPerfPicture == UI_GAME_PICTURE)\n'
                          '\t\t\tuiPerfGamePreviewDrawn = TRUE;\n\t}'),) if game_draw in source else ()
    instrument(path, (
        ('#include "strfuncs.h"', '#include "strfuncs.h"\n#include "ui-perf-phases.h"'),
        ('static void clearPreview(struct NativePreview *preview)\n{',
         'static void clearPreview(struct NativePreview *preview)\n{\n\tuiPerfPicture = UI_NO_PICTURE;'
         '\n\tuiPerfFallbackDrawn = FALSE;\n\tuiPerfGamePreviewDrawn = FALSE;'),
        (render_hook, '\tuiPerfHit(UI_RENDER);\n' + render_hook),
        *fallback_draw,
        *game_preview_draw,
        ('static BOOL loadPicture(', 'static BOOL loadMeasuredPicture('),
        ('\tObject *picture = NewDTObject(path,',
         ('\tuiPerfHit(!strcmp(path, DEFAULT_SCREENSHOT_FILE) ? UI_DEFAULT_DECODE : UI_GAME_DECODE);\n'
          if has_default else '\tuiPerfHit(UI_GAME_DECODE);\n') +
         '\tObject *picture = NewDTObject(path,'),
        (loader, wrapper + loader),
        *shown,
        (f'\tif (!preview->area)\n\t\t{area_return}\n',
         f'\tif (!preview->area)\n\t\t{area_return}\n\tULONG started = uiPerfStamp();\n'),
        (redraw, redraw + '\n\tuiPerfRecord(UI_PREVIEW, started);'),
        *legacy_layout,
        *live_layout,
    ))


CODEC_PHASES = (
    'read-codec', 'read-stdio', 'read-frame', 'read-decode', 'read-crc',
    'read-alloc', 'read-build', 'read-publish',
    'write-codec', 'write-pool', 'write-encode', 'write-crc', 'write-stdio', 'write-finish',
)
CODEC_SNAPSHOT = 'codec-phases-snapshot'
CODEC_REPORT = 'codec-phases.txt'

CODEC_HEADER = """\
#ifndef CODEC_PERF_H
#define CODEC_PERF_H
#include <devices/timer.h>
#include <proto/timer.h>

enum CodecPhase { %s, CODEC_PHASE_COUNT };
struct CodecCount { ULONG ticks, calls; };
extern struct CodecCount codecCounts[CODEC_PHASE_COUNT];
BOOL codecWriteSample(void);

static inline ULONG codecStamp(void)
{
	struct EClockVal now;
	ReadEClock(&now);
	return now.ev_lo;
}

static inline void codecRecord(enum CodecPhase phase, ULONG start)
{
	ULONG elapsed = codecStamp() - start;
	codecCounts[phase].ticks += elapsed;
	codecCounts[phase].calls++;
}
#endif
"""

# Each wrapper evaluates the original operation once, with the same arguments and return type.
CODEC_STDIO = {
    'fgets': ('char *', 'char *line, int size, FILE *file', 'line, size, file', 'READ_STDIO'),
    'fgetc': ('int ', 'FILE *file', 'file', 'READ_STDIO'),
    'fread': ('size_t ', 'void *data, size_t size, size_t count, FILE *file', 'data, size, count, file',
              'READ_STDIO'),
    'fwrite': ('size_t ', 'const void *data, size_t size, size_t count, FILE *file', 'data, size, count, file',
               'WRITE_STDIO'),
    'readStreamLine': ('char *', 'struct FileStream *file, char *line, int size', 'file, line, size', 'READ_STDIO'),
    'readStreamByte': ('int ', 'struct FileStream *file', 'file', 'READ_STDIO'),
    'writeStream': ('BOOL ', 'struct FileStream *file, const void *data, size_t length', 'file, data, length',
                    'WRITE_STDIO'),
}


def codec_io(path, **counts):
    source = path.read_text()
    helpers = ['#include <stdio.h>\n#include "codec-perf.h"\n']
    if 'readStreamLine' in counts:
        helpers.append('#include "fileStream.h"\n')
    for name, expected in counts.items():
        wrapper = 'codec_' + name
        source, found = re.subn(r'\b' + name + r'(?=\()', wrapper, source)
        if found != expected:
            raise ValueError(f'{path.name}: expected {expected} {name} boundaries, found {found}')
        kind, parameters, arguments, phase = CODEC_STDIO[name]
        helpers.append(f'static {kind}{wrapper}({parameters})\n{{\n'
                       f'\tULONG started = codecStamp();\n'
                       f'\t{kind}result = {name}({arguments});\n'
                       f'\tcodecRecord(CODEC_{phase}, started);\n\treturn result;\n}}\n')
    path.write_text('\n'.join(helpers) + '\n' + source)


def codec_span(before, through, phase, *, label=None):
    """Start immediately before the first statement and stop after the last one."""
    indent = re.match(r'\t*', before)[0]
    stamp = 'started' + (label or phase).title().replace('_', '')
    return ((before, f'{indent}ULONG {stamp} = codecStamp();\n{before}'),
            (through, f'{through}\n{indent}codecRecord(CODEC_{phase}, {stamp});'))


def instrument_codec_csv(path):
    source = path.read_text()
    compact = 'gameLibraryAppendCopy' in source
    if compact:
        build = (
            ('\t\tif (!gameLibraryAppendCopy(gameLibraryActive(), &record))',
             '\t\tULONG startedBuild = codecStamp();\n'
             '\t\tBOOL appended = gameLibraryAppendCopy(gameLibraryActive(), &record) != NULL;\n'
             '\t\tcodecRecord(CODEC_READ_BUILD, startedBuild);\n\t\tif (!appended)'),
            *codec_span('\t\tconst slavesList record = {', '\t\t};', 'READ_DECODE'),
        )
    else:
        if '#include "libraryGames.h"' in source:
            record, append = 'struct GameRecord', 'gameLibraryAppend(&liveGameLibrary, node)'
        else:
            record, append = 'slavesList', 'slavesListAddTail(node)'
        build = codec_span(f'\t\t{record} *node = calloc(1, sizeof(*node));',
                           f'\t\t{append};', 'READ_BUILD')
    instrument(path, (
        *codec_span('\tchar *line = malloc(CSV_LINE_SIZE);', '\tchar *line = malloc(CSV_LINE_SIZE);', 'READ_ALLOC'),
        *codec_span('\tfree(line);', '\tfree(line);', 'READ_ALLOC', label='free'),
        ('\t\tsize_t length = strlen(line);', '\t\tULONG startedFrame = codecStamp();\n'
         '\t\tsize_t length = strlen(line);'),
        ('\t\t\tint ch;', '\t\t\tcodecRecord(CODEC_READ_FRAME, startedFrame);\n\t\t\tint ch;'),
        ('\t\tif (!length)', '\t\tcodecRecord(CODEC_READ_FRAME, startedFrame);\n\t\tif (!length)'),
        *codec_span('\t\tchar *next = line;', '\t\t\tfields[i] = csv_field(&next);', 'READ_DECODE', label='fields'),
        *build,
        *codec_span('\t\tchar *p = line;', '\t\tsize_t length = p - line;', 'WRITE_ENCODE'),
    ))
    if 'readStreamLine(' in path.read_text():
        codec_io(path, readStreamLine=1, readStreamByte=1, writeStream=1)
    else:
        codec_io(path, fgets=1, fgetc=1, fwrite=1)
    return 'compact-csv' if compact else 'inline-csv'


def instrument_codec_tsv(path):
    instrument(path, (
        ('\tif (readHeader != headerBytes || memcmp(buffer, header, headerBytes) != 0)',
         '\tULONG startedHeader = codecStamp();\n'
         '\tBOOL validHeader = readHeader == headerBytes && memcmp(buffer, header, headerBytes) == 0;\n'
         '\tcodecRecord(CODEC_READ_FRAME, startedHeader);\n\tif (!validHeader)'),
        *codec_span("\t\t\tconst unsigned char *lf = memchr(line, '\\n', end - line);",
                    "\t\t\tconst unsigned char *lf = memchr(line, '\\n', end - line);", 'READ_FRAME'),
        *codec_span('\t\t\tslavesList row = {0};',
                    '\t\t\tsize_t textBytes = lf - line < ROW_BYTES ? decodeRow(line, lf, &row) : 0;',
                    'READ_DECODE'),
        *codec_span('\t\t\t\tbacking = gameLibraryAllocateBacking(&import, available);',
                    '\t\t\t\tbacking = gameLibraryAllocateBacking(&import, available);', 'READ_ALLOC'),
        ('\t\t\tif (!appendRow(&import, &row, backing, line, textBytes))',
         '\t\t\tULONG startedBuild = codecStamp();\n'
         '\t\t\tBOOL appended = appendRow(&import, &row, backing, line, textBytes);\n'
         '\t\t\tcodecRecord(CODEC_READ_BUILD, startedBuild);\n\t\t\tif (!appended)'),
        *codec_span('\t\tgameLibraryPublish(&import);', '\t\tgameLibraryPublish(&import);', 'READ_PUBLISH'),
        *codec_span('\t\tchar *out = appendNumber(line, row->instance);',
                    '\t\tsize_t bytes = out - line;', 'WRITE_ENCODE'),
    ))
    codec_io(path, fread=2, fwrite=2)
    return 'compact-tsv'


def instrument_codec_binary(path):
    # Keep CRC outside the stdio spans on both paths.
    cs = '\t*crc = updateChecksum(*crc, bytes, size);'
    instrument(path, (
        ('\tif (fread(bytes, 1, size, file) != size)\n\t\treturn FALSE;\n' + cs,
         '\tif (fread(bytes, 1, size, file) != size)\n\t\treturn FALSE;\n'
         '\tULONG started = codecStamp();\n' + cs + '\n\tcodecRecord(CODEC_READ_CRC, started);'),
        ('\tif (fwrite(bytes, 1, size, file) != size)\n\t\treturn FALSE;\n' + cs,
         '\tif (fwrite(bytes, 1, size, file) != size)\n\t\treturn FALSE;\n'
         '\tULONG started = codecStamp();\n' + cs + '\n\tcodecRecord(CODEC_WRITE_CRC, started);'),
        *codec_span('\t\tpool = libraryBinaryPool(import, poolBytes);',
                    '\t\tpool = libraryBinaryPool(import, poolBytes);', 'READ_ALLOC'),
        ('\t\tif (!readChunk(file, pool, poolBytes, &crc) || pool[poolBytes - 1])',
         '\t\tif (!readChunk(file, pool, poolBytes, &crc))\n\t\t\treturn EIO;\n'
         '\t\tULONG started = codecStamp();\n\t\tBOOL terminated = pool[poolBytes - 1] == 0;\n'
         '\t\tcodecRecord(CODEC_READ_FRAME, started);\n\t\tif (!terminated)'),
        ('\t\tif (!readChunk(file, bytes, sizeof(bytes), &crc) || !decodeRecord(bytes, pool, poolBytes, &record))',
         '\t\tif (!readChunk(file, bytes, sizeof(bytes), &crc))\n\t\t\treturn EIO;\n'
         '\t\tULONG started = codecStamp();\n\t\tBOOL decoded = decodeRecord(bytes, pool, poolBytes, &record);\n'
         '\t\tcodecRecord(CODEC_READ_DECODE, started);\n\t\tif (!decoded)'),
        ('\t\tif (!libraryBinaryAppend(import, &record))',
         '\t\tstarted = codecStamp();\n\t\tBOOL appended = libraryBinaryAppend(import, &record);\n'
         '\t\tcodecRecord(CODEC_READ_BUILD, started);\n\t\tif (!appended)'),
        ('\tif (fread(trailer, 1, sizeof(trailer), file) != sizeof(trailer) ||\n'
         '\t    getWord(trailer) != (crc ^ UINT32_MAX) || fgetc(file) != EOF || ferror(file))',
         '\tif (fread(trailer, 1, sizeof(trailer), file) != sizeof(trailer))\n\t\treturn EIO;\n'
         '\tULONG started = codecStamp();\n\tBOOL checksumMatches = getWord(trailer) == (crc ^ UINT32_MAX);\n'
         '\tcodecRecord(CODEC_READ_FRAME, started);\n'
         '\tif (!checksumMatches || fgetc(file) != EOF || ferror(file))'),
        ('\tif (!readChunk(file, header, sizeof(header), &crc) || memcmp(header, signature, sizeof(signature)))'
         '\n\t\treturn EIO;\n\n\tuint32_t count = getWord(header + 8);',
         '\tif (!readChunk(file, header, sizeof(header), &crc))\n\t\treturn EIO;\n'
         '\tULONG started = codecStamp();\n\tuint32_t count = getWord(header + 8);'),
        ('\tif (count > MAX_RECORDS || poolBytes > count * MAX_POOL_BYTES_PER_RECORD || (count && !poolBytes))',
         '\tBOOL validHeader = !memcmp(header, signature, sizeof(signature)) && count <= MAX_RECORDS &&\n'
         '\t\tpoolBytes <= count * MAX_POOL_BYTES_PER_RECORD && (!count || poolBytes);\n'
         '\tcodecRecord(CODEC_READ_FRAME, started);\n\tif (!validHeader)'),
        ('\telse\n\t\tlibraryBinaryPublish(&import);',
         '\telse\n\t{\n\t\tstarted = codecStamp();\n\t\tlibraryBinaryPublish(&import);\n'
         '\t\tcodecRecord(CODEC_READ_PUBLISH, started);\n\t}'),
        *codec_span('\t\tencodeRecord(bytes, pool, &record);',
                    '\t\tencodeRecord(bytes, pool, &record);', 'WRITE_ENCODE'),
        ('\tBOOL written = collectPool(&pool, &count) && writeSnapshot(file, &pool, count);',
         '\tULONG started = codecStamp();\n\tBOOL collected = collectPool(&pool, &count);\n'
         '\tcodecRecord(CODEC_WRITE_POOL, started);\n'
         '\tBOOL written = collected && writeSnapshot(file, &pool, count);'),
    ))
    codec_io(path, fread=2, fgetc=1, fwrite=2)
    return 'compact-binary'


def codec_sample(path):
    """Time one complete snapshot write outside the replacement lifecycle."""
    if 'openFileStream(' in path.read_text():
        return f'''\
BOOL codecWriteSample(void)
{{
	struct FileStream *file = openFileStream("SYS:ScanBench/{CODEC_SNAPSHOT}", FILE_STREAM_WRITE,
		SAVED_LIST_BUFFER_SIZE);
	if (!file)
		return FALSE;
	BOOL success = writeList(file, NULL);
	ULONG started = codecStamp();
	if (!closeFileStream(file))
		success = FALSE;
	codecRecord(CODEC_WRITE_FINISH, started);
	return success;
}}

'''
    return f'''\
BOOL codecWriteSample(void)
{{
	FILE *file = fopen("SYS:ScanBench/{CODEC_SNAPSHOT}", "wb");
	if (!file)
		return FALSE;
	BOOL success = writeList(file, NULL);
	ULONG started = codecStamp();
	if (success && (fflush(file) != 0 || ferror(file)))
		success = FALSE;
	if (fclose(file) != 0)
		success = FALSE;
	codecRecord(CODEC_WRITE_FINISH, started);
	return success;
}}

'''


def instrument_codec(work):
    src = work / 'src'
    if (src / 'libraryBinaryCodec.c').is_file():
        codec = instrument_codec_binary(src / 'libraryBinary.c')
    elif (src / 'libraryTsv.c').is_file():
        codec = instrument_codec_tsv(src / 'libraryTsv.c')
    else:
        codec = instrument_codec_csv(src / 'libraryCsv.c')
    phases = ', '.join('CODEC_' + phase.replace('-', '_').upper() for phase in CODEC_PHASES)
    (src / 'codec-perf.h').write_text(CODEC_HEADER % phases)
    instrument(src / 'savedListFile.c', (
        ('#include "libraryCodec.h"', '#include "libraryCodec.h"\n#include "codec-perf.h"'),
        *codec_span('\t\tint error = readLibraryRecords(file, &skippedRows);',
                    '\t\tint error = readLibraryRecords(file, &skippedRows);', 'READ_CODEC'),
        ('\treturn writeLibraryRecords(file);', '''\
	ULONG started = codecStamp();
	BOOL success = writeLibraryRecords(file);
	codecRecord(CODEC_WRITE_CODEC, started);
	return success;'''),
        ('static BOOL replaceSavedList(void)', codec_sample(src / 'savedListFile.c') + 'static BOOL replaceSavedList(void)'),
    ))
    labels = ', '.join(f'"{phase}"' for phase in CODEC_PHASES)
    instrument(src / 'ui-perf-capture.h', (
        ('static void uiPerfClose(void)', f'''\
#include "codec-perf.h"
struct CodecCount codecCounts[CODEC_PHASE_COUNT];

static BOOL codecFinish(void)
{{
	if (codecCounts[CODEC_READ_CODEC].calls && !codecWriteSample())
		return FALSE;
	FILE *out = fopen("LauncherTest:{CODEC_REPORT}", "w");
	if (!out)
		return FALSE;
	static const char *const phases[] = {{ {labels} }};
	fprintf(out, "codec-phases-v1 {codec} %lu\\n", uiPerfFrequency);
	for (ULONG i = 0; i < CODEC_PHASE_COUNT; i++)
		fprintf(out, "%s %lu %lu\\n", phases[i], codecCounts[i].ticks, codecCounts[i].calls);
	BOOL success = fflush(out) == 0 && !ferror(out);
	return fclose(out) == 0 && success;
}}

static void uiPerfClose(void)'''),
    ))
    instrument(smoke.native_main_source(work), (
        ('\ncleanup:\n\tuiPerfClose();', '\ncleanup:'),
        ('\tfreeNativeList(&ui.list);',
         '\tfreeNativeList(&ui.list);\n\tif (result == 0 && !codecFinish())\n\t\tresult = 10;\n\tuiPerfClose();'),
    ))


def instrument_sources(work, memory_sampling=True, codec_phases=False):
    for name in ('ui-perf-phases.h', 'ui-perf-capture.h', 'ui-perf-wire-input.h',
                 'benchmark-memory-input.h', 'benchmark-rows-capture.h'):
        shutil.copyfile(smoke.TESTS / name, work / 'src' / name)
    for name in ('library-record-dump.h', 'library-record-view.h'):
        shutil.copyfile(smoke.TESTS.parent / name, work / 'src' / name)
    app = smoke.native_main_source(work)
    if 'static Object *newChoiceRow(' in app.read_text():
        capture = work / 'src/ui-perf-capture.h'
        text = capture.read_text()
        capture.write_text(text.replace('(ui->list.group ? ui->list.group : ui->list.library)', 'ui->list.group'))
    if not memory_sampling:
        phases = work / 'src/ui-perf-phases.h'
        phases.write_text('#define UI_PERF_NO_MEMORY_SAMPLING\n' + phases.read_text())
    instrument_app(app)
    instrument_list(work / 'src/nativeListView.c')
    instrument_preview(work / 'src/nativePreview.c')
    if codec_phases:
        instrument_codec(work)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    probe_build.add_build_arguments(parser)
    parser.add_argument('--no-memory-sampling', action='store_true',
                        help='measure timing with only the endpoint free-memory reads')
    parser.add_argument('--codec-phases', action='store_true',
                        help='record detailed codec diagnostics and a scratch write on startup runs')
    args = parser.parse_args()
    probe_build.build(args, 'launcher-ui-probe-',
                      partial(instrument_sources, memory_sampling=not args.no_memory_sampling,
                              codec_phases=args.codec_phases))


if __name__ == '__main__':
    main()
