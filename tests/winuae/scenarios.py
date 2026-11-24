"""Plan disposable WinUAE runs before staging any guest files."""

from __future__ import annotations

from argparse import Namespace
from dataclasses import dataclass, replace
from pathlib import Path

TESTS = Path(__file__).resolve().parent
FIXTURE = TESTS / 'fixtures/native-gameslist.csv'
LEGACY_FIXTURE = TESTS / 'fixtures/legacy-v2.6.1/gameslist.csv'
MUI_REFERENCE = '83aff5ba5dc07d47e19200b43bc0789a7c19bf05'
CURRENT_MUI = 'e259a65b23a5b76d311b5e5b2ced53f18a113236'
PREVIOUS_RELEASE = '08454715cfca2df480677f739639b2158c2ea8a5'

SEARCH_CHECKS = ('live-search', 'enter-search')
ROW_FIXTURES = {
    'live-search': 'search', 'enter-search': 'search', 'hidden-view': 'native',
    'genre': 'genre', 'chipset': 'chipset',
}
FIXTURES = {
    'sort': 'sort', 'favourites': 'favourites', 'play-history': 'play-history',
    'game-edit': 'game-edit', 'desktop': 'game-edit', 'game-information': 'game-edit',
    'hidden-genres': 'game-edit',
    'skipped-rows': 'skipped-rows',
    'real-icon': 'real-icon', 'real-whdload': 'real-icon', 'preview': 'preview',
    'joystick': 'joystick', 'joystick-autosense': 'joystick',
    **ROW_FIXTURES, 'search-suite': 'search',
}


@dataclass(frozen=True)
class BuildInput:
    frontend: str
    target: str = ''
    binary: str = ''
    revision: str | None = None
    archive: Path | None = None


@dataclass(frozen=True)
class GuestPlan:
    name: str
    options: Namespace
    build: BuildInput
    driver: tuple[str, ...]
    verification: str
    reference_revision: str | None = None
    fixture_from: int | None = None

    def with_fixture(self, fixture):
        return replace(self, options=Namespace(**{**vars(self.options), 'fixture': fixture}))


def plan_guest(options, **overrides):
    args = Namespace(**{**vars(options), **overrides})
    packaged = args.packaged and args.native
    if args.launch:
        frontend = 'packaged' if packaged else (
            'reference' if args.reference_launch else ('mui' if args.mui else 'native'))
        mode = (f'{frontend}-launch', args.launch)
        if args.workbench_start:
            mode += ('workbench-start',)
    elif args.compare or args.workflow in ROW_FIXTURES:
        mode = (f'{"mui" if args.mui else "native"}-{args.compare or args.workflow}',)
    elif args.native and (args.previous_release or args.workflow == 'legacy-import'):
        mode = ('legacy-load',)
    elif packaged and not args.workflow:
        mode = ('package-empty-workbench' if args.workbench_start else 'package-empty',)
    elif args.workflow:
        mode = ('mui-edit-reopen' if args.workflow == 'edit-reopen' and args.mui else args.workflow,)
        if args.workflow == 'skipped-rows' and args.save_stats_on_exit:
            mode += ('save-on-exit',)
    else:
        mode = next(((name,) for name, enabled in (
            ('mui-scan', args.mui_scan), ('scan', args.scan), ('close', args.close_gadget),
            ('sort', args.sort), ('favourites', args.favourites), ('play-history', args.play_history),
            ('hidden', args.hidden),
        ) if enabled), ())

    if args.mui:
        revision = (PREVIOUS_RELEASE if args.previous_release or args.reference_launch
                    else MUI_REFERENCE if args.compare else CURRENT_MUI)
        build = BuildInput('mui', 'CPU=000', 'iGame.000', revision)
    elif args.native:
        build = BuildInput('native', 'release-native' if packaged else 'iGame.native',
                           'build/iGame', archive=args.archive if packaged else None)
    else:
        return GuestPlan('window-probe', args, BuildInput('probe'), ('window-probe',), 'probe')

    name = args.compare or args.workflow or args.launch or (mode[0] if mode else 'window')
    if name == 'legacy-import':
        args.fixture = LEGACY_FIXTURE
    elif args.fixture is None or name in FIXTURES:
        fixture_name = FIXTURES.get(name, 'native')
        args.fixture = TESTS / f'fixtures/{fixture_name}-gameslist.csv'
    verification = args.workflow if args.workflow in ('core-suite', 'search-suite') else 'app'
    driver = ('native-input', *mode) if verification == 'app' else ('native-input',)
    reference = (PREVIOUS_RELEASE if args.previous_release else MUI_REFERENCE if args.compare
                 else build.revision)
    return GuestPlan(name, args, build, driver, verification, reference)


def plan_scenarios(args):
    if args.compare:
        options = {'workflow': 'preview'} if args.compare == 'preview' else {}
        return (plan_guest(args, native=False, mui=True, **options),
                plan_guest(args, native=True, mui=False, **options))
    if args.previous_release:
        return (plan_guest(args, native=False, mui=True, mui_scan=True),
                replace(plan_guest(args, native=True, mui=False, mui_scan=False), fixture_from=0))
    if args.workflow == 'game-edit':
        plans = (plan_guest(args), replace(plan_guest(args, workflow='edit-reopen'), fixture_from=0))
        if args.check_mui_reopen:
            plans += (replace(plan_guest(args, native=False, mui=True, workflow='edit-reopen'), fixture_from=0),)
        return plans
    return (plan_guest(args),)
