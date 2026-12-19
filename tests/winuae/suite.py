#!/usr/bin/env python3
"""Run a set of WinUAE smoke cases and report every result in one table."""
import argparse
from contextlib import contextmanager
import os
from pathlib import Path
import re
import signal
import sys
import time

import smoke


def workflow(name, *options):
    return ('--workflow', name, *options)


A1200 = {
    'core-suite': workflow('core-suite'),
    'search-suite': workflow('search-suite'),
    'sort': ('--sort',),
    'favourites': ('--favourites',),
    'play-history': ('--play-history',),
    'scan': ('--scan',),
    **{f'recover-{state}': ('--scan', '--recover-save', state) for state in ('drawer', 'staged', 'backup', 'promoted')},
    **{name: workflow(name) for name in (
        'settings', 'repositories', 'scan-repositories', 'scan-outcomes', 'game-edit', 'game-edit-instance-fr',
        'metadata-import', 'metadata-import-one', 'game-data-backup', 'game-data-backup-empty', 'game-data-restore',
        'location-removal', 'skipped-rows', 'hidden-genres', 'hidden-view', 'genre', 'chipset', 'choices-empty',
        'choices-assigned', 'choice-locales', 'locale', 'locale-de', 'title-storage', 'title-collision-real',
        'desktop', 'preview', 'joystick', 'joystick-autosense', 'real-repositories', 'real-icon', 'real-whdload')},
    'skipped-rows-save-on-exit': workflow('skipped-rows', '--save-stats-on-exit'),
    'launch-whdload': ('--launch', 'whdload'),
    'launch-whdload-save-on-exit': ('--launch', 'whdload', '--save-stats-on-exit'),
    'launch-workbench': ('--launch', 'workbench'),
    'search-launch-live': ('--launch', 'whdload', '--search-launch', 'live'),
    'search-launch-enter-save-on-exit': ('--launch', 'whdload', '--search-launch', 'enter', '--save-stats-on-exit'),
}
PACKAGED = {
    'packaged-startup': ('--packaged', '--workbench-start'),
    'packaged-launch-whdload': ('--packaged', '--launch', 'whdload'),
    'packaged-launch-workbench': ('--packaged', '--launch', 'workbench', '--workbench-start'),
}
A600 = {f'a600-{name}': options for name, options in {
    'core-suite': A1200['core-suite'],
    'game-edit': A1200['game-edit'],
    'launch-workbench': A1200['launch-workbench'],
    'search-launch-live': A1200['search-launch-live'],
    'search-launch-enter-save-on-exit': A1200['search-launch-enter-save-on-exit'],
    **PACKAGED,
}.items()}
CASES = {**A1200, **PACKAGED, 'packaged-locale': ('--packaged', *A1200['locale']), **A600}
SETS = {
    'quick': ('core-suite', 'search-suite', 'settings', 'repositories', 'scan-repositories', 'game-edit',
              'game-data-restore', 'launch-whdload'),
    'full': tuple(CASES),
}


def parse_suite(argv):
    parser = argparse.ArgumentParser(prog='suite.py', description=__doc__)
    parser.add_argument('cases', nargs='+', metavar='CASE', choices=(*SETS, *CASES),
                        help='quick, full, or case names: ' + ', '.join(CASES))
    parser.add_argument('--archive', type=Path, help='release archive for the packaged cases (default: build one)')
    parser.add_argument('--a600-baseline', type=Path, default=smoke.BASE / 'fast-a600',
                        help='68000 baseline directory for the a600 cases (default: %(default)s)')
    args = parser.parse_args(argv)
    names = dict.fromkeys(name for case in args.cases for name in SETS.get(case, (case,)))
    planned = {}
    for name in names:
        options = ['--native', *CASES[name]]
        if args.archive and '--packaged' in options:
            options += ['--archive', str(args.archive)]
        if name in A600:
            options += ['--native-baseline', str(args.a600_baseline)]
        planned[name] = smoke.parse_options(options)
        if name in A600 and planned[name].native_cpu != '68000':
            parser.error(f'--a600-baseline must be a 68000 profile: {args.a600_baseline}')
    return planned


@contextmanager
def output_to(path):
    """Send this process and its child processes to one log."""
    sys.stdout.flush()
    sys.stderr.flush()
    saved = os.dup(1), os.dup(2)
    try:
        with path.open('wb') as log:
            os.dup2(log.fileno(), 1)
            os.dup2(log.fileno(), 2)
        yield
    finally:
        sys.stdout.flush()
        sys.stderr.flush()
        for target, original in enumerate(saved, 1):
            os.dup2(original, target)
            os.close(original)


def run_case(args, log):
    started = time.monotonic()
    error = None
    with output_to(log):
        try:
            if smoke.winuae_is_running():
                raise RuntimeError('not run because WinUAE is already running')
            plans = smoke.plan_scenarios(args)
            smoke.check_prerequisites(args, plans)
            smoke.run_scenarios(args, plans)
        except Exception as exc:
            error = exc
            print(f'ERROR: {exc}')
    text = log.read_text(encoding='utf-8', errors='replace')
    runs = [Path(path) for path in re.findall(r'^Test artifacts: (.+)$', text, re.MULTILINE)]
    if error is not None:
        failure = re.search(r'^FAIL: (.+)$', text, re.MULTILINE)
        error = failure[1] if failure else str(error) or type(error).__name__
        if runs:
            (runs[-1] / smoke.KEEP_MARKER).touch()
    return time.monotonic() - started, ' '.join(path.name for path in runs), error


def main(argv=None):
    planned = parse_suite(argv)
    results = {}
    inputs = {path for args in planned.values() for path in smoke.run_inputs(args)}
    with smoke.retained_runs(inputs, minimum_runs=2 * len(planned)):
        work = smoke.new_run_directory('suite')
        print(f'Logs: {work}', flush=True)
        for index, (name, args) in enumerate(planned.items(), 1):
            print(f'[{index}/{len(planned)}] {name} ', end='', flush=True)
            seconds, runs, error = results[name] = run_case(args, work / f'{name}.log')
            print(f'{"FAIL" if error else "PASS"} {seconds:.0f}s', flush=True)
    width = max(map(len, results))
    lines = [f'{"FAIL" if error else "PASS"}  {name:{width}}  {seconds:4.0f}s  {runs}{f"  {error}" if error else ""}'
             for name, (seconds, runs, error) in results.items()]
    failed = sum(error is not None for _, _, error in results.values())
    total = sum(seconds for seconds, _, _ in results.values())
    lines.append(f'{len(results) - failed} passed, {failed} failed in {total / 60:.1f} min')
    summary = '\n'.join(lines) + '\n'
    (work / 'summary.txt').write_text(summary, encoding='utf-8')
    print('\n' + summary, end='')
    return 1 if failed else 0


if __name__ == '__main__':
    signal.signal(signal.SIGTERM, smoke.terminate)
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(130)
    except (OSError, RuntimeError) as exc:
        print(f'ERROR: {exc}', file=sys.stderr)
        sys.exit(1)
