"""Plan disposable WinUAE runs before staging any guest files."""

from __future__ import annotations

from argparse import Namespace
from dataclasses import dataclass, replace
from pathlib import Path

TESTS = Path(__file__).resolve().parent
FIXTURE = TESTS / 'fixtures/native-gameslist.csv'

SEARCH_CHECKS = ('live-search', 'enter-search')
CHOICE_LOCALES = {
    'choice-fr': ('french', False), 'choice-de': ('german', False),
    'choice-fr-reopen': ('french', True), 'choice-de-reopen': ('german', True),
    'choice-en-reopen': ('english', True),
}
ROW_FIXTURES = {
    'live-search': 'search', 'enter-search': 'search', 'hidden-view': 'native',
    'genre': 'genre', 'chipset': 'chipset',
    'choices-empty': 'choices-empty', 'choices-assigned': 'choices-assigned',
}
FIXTURES = {
    'sort': 'sort', 'favourites': 'favourites', 'play-history': 'play-history',
    'game-edit': 'game-edit', 'desktop': 'game-edit', 'game-information': 'game-edit',
    'metadata-import': 'metadata-import', 'metadata-import-one': 'metadata-import',
    'game-data-backup': 'game-data-backup', 'game-data-backup-empty': 'game-data-backup-empty',
    'game-data-restore': 'game-data-restore', 'location-removal': 'location-removal',
    'title-collision-real': 'native',
    'game-edit-title-instance': 'game-edit-instance',
    'hidden-genres': 'game-edit',
    'skipped-rows': 'skipped-rows', 'rejected-snapshot': 'game-edit',
    'real-icon': 'real-icon', 'real-whdload': 'real-icon', 'preview': 'preview',
    'joystick': 'joystick', 'joystick-autosense': 'joystick',
    **ROW_FIXTURES, 'search-suite': 'search', **dict.fromkeys(CHOICE_LOCALES, 'choice-locales'),
}


@dataclass(frozen=True)
class BuildInput:
    frontend: str
    target: str = ''
    archive: Path | None = None
    binary: Path | None = None


@dataclass(frozen=True)
class GuestPlan:
    name: str
    options: Namespace
    build: BuildInput
    driver: tuple[str, ...]
    verification: str
    fixture_from: int | None = None

    def with_fixture(self, fixture, records):
        key = 'storage_fixture' if getattr(self.options, 'storage', None) else 'fixture'
        return replace(self, options=Namespace(**{**vars(self.options), key: fixture, 'fixture_records': records}))


def plan_guest(options, **overrides):
    args = Namespace(**{**vars(options), **overrides})
    if not args.native:
        return GuestPlan('window-probe', args, BuildInput('probe'), ('window-probe',), 'probe')

    if args.launch:
        mode = ('packaged-launch' if args.packaged else 'native-launch', args.launch)
        if args.time_launch:
            mode = ('native-launch-real' if args.launch_library else mode[0], args.launch, 'timed')
        elif args.workbench_start:
            mode += ('workbench-start',)
    elif args.workflow:
        mode = (args.workflow,)
        if args.workflow in ('locale', 'locale-de'):
            if args.locale_fallback:
                mode += ('fallback',)
            if args.workbench_start:
                mode += ('workbench-start',)
        if getattr(args, 'storage', None) and args.workflow in (
                'game-edit', 'edit-reopen', 'real-repositories', 'skipped-rows', 'rejected-snapshot'):
            mode += (args.storage[0],)
        if args.workflow == 'skipped-rows' and args.save_stats_on_exit:
            mode += ('save-on-exit',)
    elif args.packaged:
        mode = ('package-empty-workbench' if args.workbench_start else 'package-empty',)
    else:
        mode = next(((name,) for name, enabled in (
            ('scan', args.scan), ('close', args.close_gadget), ('sort', args.sort),
            ('favourites', args.favourites), ('play-history', args.play_history), ('hidden', args.hidden),
        ) if enabled), ())
        if args.recover_save:
            mode += (args.storage[0] if args.storage else 'gameslist.csv',)

    cpu = getattr(args, 'native_cpu', None) or '68020'
    target = 'release-native' if args.packaged else f'native-{cpu}'
    build = BuildInput('native', target, args.archive if args.packaged else None)
    if args.time_launch:
        build = BuildInput('native', binary=args.launch_binary)
    name = args.workflow or args.launch or (mode[0] if mode else 'window')
    if args.fixture is None or name in FIXTURES:
        fixture_name = FIXTURES.get(name, 'native')
        args.fixture = TESTS / f'fixtures/{fixture_name}-gameslist.csv'
    verification = args.workflow if args.workflow in ('core-suite', 'search-suite') else 'app'
    driver = ('native-input', *mode) if verification == 'app' else ('native-input',)
    return GuestPlan(name, args, build, driver, verification)


def plan_scenarios(args):
    # Keep the retained Game Information entry point on the full editor path,
    # including the clear/reopen verification that exercises its saved data.
    if args.workflow in ('game-edit', 'game-information'):
        args = Namespace(**{**vars(args), 'workflow': 'game-edit'})
        return (plan_guest(args), replace(plan_guest(args, workflow='edit-reopen'), fixture_from=0))
    if args.workflow == 'game-edit-instance-fr':
        args = Namespace(**{**vars(args), 'workflow': 'game-edit-title-instance',
                            'test_catalog': 'french-editor', 'test_locale': 'french'})
        plan = plan_guest(args)
        options = Namespace(**{**vars(plan.options),
                               'fixture': TESTS / 'fixtures/game-edit-instance-gameslist.csv'})
        return (replace(plan, options=options),)
    if args.workflow == 'choice-locales':
        return (
            plan_guest(args, workflow='choice-fr'),
            replace(plan_guest(args, workflow='choice-de-reopen'), fixture_from=0),
            replace(plan_guest(args, workflow='choice-en-reopen'), fixture_from=0),
            plan_guest(args, workflow='choice-de'),
            replace(plan_guest(args, workflow='choice-fr-reopen'), fixture_from=3),
            replace(plan_guest(args, workflow='choice-en-reopen'), fixture_from=3),
        )
    return (plan_guest(args),)
