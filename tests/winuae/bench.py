#!/usr/bin/env python3
"""Time first repository imports on disposable WinUAE IDE images."""

import argparse
from contextlib import contextmanager
import csv
import hashlib
import json
from pathlib import Path
import re
import shutil
from statistics import median
import sys
import tempfile

import smoke


PREFERENCES = (
    'hide_side_panel=0\nhide_screenshots=1\n'
    'save_stats_on_exit=0\ntitles_from_dirs=1\nno_smart_spaces=1\n'
    'use_metadata_title=0\nlast_scan_setup=0\n'
)
REPOSITORIES = 'BENCH:Games\n'
DEFAULT_MACHINE = 'a1200-68020'
TIMING = {
    'use_gui': 'no', 'ntsc': 'false', 'cpu_speed': 'real', 'cachesize': '0', 'cycle_exact': 'true',
    'cpu_cycle_exact': 'true', 'cpu_memory_cycle_exact': 'true',
}
A600 = dict(TIMING, cpu_model='68000', cpu_multiplier='2', cpu_compatible='true', blitter_cycle_exact='true',
            immediate_blits='false', chipset='ecs', chipset_compatible='A600', ide='a600/a1200', bogomem_size='0')
# Required profile settings. WinUAE counts chipmem_size in 512 KiB units and fastmem_size in MiB.
MACHINES = {
    DEFAULT_MACHINE: dict(TIMING, cpu_model='68020', cpu_multiplier='4', chipset='aga',
                          chipset_compatible='A1200', ide='a600/a1200'),
    'a600-68000': dict(A600, chipmem_size='4', fastmem_size='4'),
    'a600-68000-constrained': dict(A600, chipmem_size='2', fastmem_size='0'),
}
# A600 profiles may omit these settings. A present value must leave the stock CPU and memory unchanged.
NEUTRAL_TIMING = {'fpu_model': '0', 'cpu_throttle': '0.0', 'cpu_frequency': '0'}
A600_FORBIDDEN = ('addmem1', 'addmem2')
LINKED_CONFIGS = ('config_hardware_path', 'config_host_path', 'config_all_path')
EXTRA_MEMORY = re.compile(r'fastmem_size_k|(?:fastmem\d+|z3mem\d*|a3000mem|mbresmem|mem25bit|debugmem|'
                          r'megachipmem|gfxcard\d*|cpuboardmem\d)_size(?:_k)?')
RECORDED_SETTINGS = ('cpu_model', 'cpu_speed', 'cpu_multiplier', 'cachesize', 'cycle_exact', 'chipset',
                     'chipset_compatible', 'chipmem_size', 'fastmem_size', 'bogomem_size', 'z3mem_size',
                     'cpuboard_type')
STARTUP = b'''
IF EXISTS GameLaunchTest:run
  Execute GameLaunchTest:run
EndIF
'''
RUN_SCRIPT = '''FailAt 21
Version FULL >GameLaunchTest:versions.txt
Version scsi.device FULL >>GameLaunchTest:versions.txt
Info >GameLaunchTest:volumes.txt
Copy SYS:ScanBench/gamelaunch.prefs ENVARC:gamelaunch.prefs
C:Run >NIL: Execute GameLaunchTest:launch-app
GameLaunchTest:native-input scan-bench >GameLaunchTest:scan.log
IF WARN
  Echo FAIL >GameLaunchTest:result.txt
ELSE
  Copy SYS:ScanBench/gameslist.csv GameLaunchTest:saved.csv
  IF WARN
    Echo FAIL >GameLaunchTest:result.txt
  ELSE
    Echo PASS >GameLaunchTest:result.txt
  ENDIF
EndIF
'''
LAUNCH_APP = '''FailAt 21
Stack 65536
CD SYS:ScanBench
SYS:ScanBench/GameLaunch >GameLaunchTest:app.log
Echo "$RC" >GameLaunchTest:app-rc.txt
'''
GUEST_SCRIPTS = {'run': RUN_SCRIPT, 'launch-app': LAUNCH_APP, 'repos.prefs': REPOSITORIES}


def scan_preferences(use_metadata, smart_spaces=False):
    return (PREFERENCES.replace('use_metadata_title=0', f'use_metadata_title={int(use_metadata)}')
            .replace('no_smart_spaces=1', f'no_smart_spaces={int(not smart_spaces)}'))


def sha256(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            digest.update(block)
    return digest.hexdigest()


def profile_settings(template):
    settings = {}
    for line in template.splitlines():
        key, separator, value = line.partition('=')
        if separator:
            settings.setdefault(key.strip().lower(), []).append(value.strip())
    return settings


def verify_machine(template, machine):
    settings = profile_settings(template)
    for key in settings:
        if key.endswith('.utf8') or key == 'quickstart':
            raise ValueError(f'The {machine} benchmark profile must not set {key}')
    for key, value in MACHINES[machine].items():
        if settings.get(key) != [value]:
            raise ValueError(f'The {machine} benchmark profile must set {key}={value}')
    for key in LINKED_CONFIGS:
        if any(settings.get(key, ())):
            raise ValueError(f'The {machine} benchmark profile must not load {key}')
    expected_cpu = MACHINES[machine]['cpu_model']
    for key, values in settings.items():
        neutral = expected_cpu if key == 'cpu_type' else NEUTRAL_TIMING.get(key)
        forbidden = key == 'finegrain_cpu_speed'
        if machine != DEFAULT_MACHINE:
            if EXTRA_MEMORY.fullmatch(key):
                neutral = '0'
            elif key == 'cpuboard_type':
                neutral = 'none'
            forbidden = forbidden or key in A600_FORBIDDEN
        if forbidden or (neutral is not None and any(value != neutral for value in values)):
            raise ValueError(f'The {machine} benchmark profile must not set {key}={values[-1]}')


def machine_record(template, machine):
    settings = profile_settings(template)
    return {'name': machine, 'cpu': MACHINES[machine]['cpu_model'],
            'profile_settings': {key: settings[key][-1] for key in RECORDED_SETTINGS if key in settings}}


def add_machine_argument(parser):
    parser.add_argument('--machine', choices=MACHINES, default=DEFAULT_MACHINE,
                        help='machine the profile must describe (default: %(default)s)')


def check_binary_cpu(binary, machine):
    """Return the CPU target in GameLaunch's About text, if present, after checking the machine can run it."""
    targets = set(re.findall(rb'%s (680[0-9]0)\n%s: ', binary.read_bytes()))
    cpu = targets.pop().decode('ascii') if len(targets) == 1 else None
    if cpu and int(cpu) > int(MACHINES[machine]['cpu_model']):
        raise ValueError(f'{binary} is built for the {cpu} and cannot run on {machine}')
    return cpu


def verify_guest_memory(machine, chip_free, fast_free):
    """Check guest free-memory bounds and the presence or absence of Fast RAM."""
    required = MACHINES[machine]
    if 'chipmem_size' not in required:
        return
    chip = int(required['chipmem_size']) * 512 * 1024
    fast = int(required['fastmem_size']) * 1024 * 1024
    if not 0 < chip_free <= chip or not (0 < fast_free <= fast if fast else fast_free == 0):
        raise RuntimeError(f'Guest memory does not match {machine}: {chip_free} bytes Chip '
                           f'and {fast_free} bytes Fast were free')


def render_profile(template, disk, shared, machine=DEFAULT_MACHINE):
    replacements = {
        'hardfile2': ('@DISK@', disk),
        'uaehf0': ('@DISK@', disk.replace('\\', '\\\\')),
        'filesystem2': ('@CONTROL@', shared),
        'uaehf1': ('@CONTROL@', shared),
    }
    verify_machine(template, machine)
    if any(char in path for path in (disk, shared) for char in ',"\r\n'):
        raise ValueError('The Windows disk and control paths must fit unquoted WinUAE mount entries')
    seen = set()
    rendered = []
    for line in template.splitlines(keepends=True):
        key = line.partition('=')[0].strip().lower()
        if key in replacements:
            token, path = replacements[key]
            if key in seen or line.count(token) != 1:
                raise ValueError(f'Expected one {key} entry with {token}')
            if token == '@DISK@' and not re.search(r',0,0,0,512,0,,ide0_mainboard(?:,|\s*$)', line):
                raise ValueError(f'{key} must describe a full RDB disk on onboard IDE unit 0')
            if token == '@DISK@':
                # Old templates omit the device field. WinUAE still needs its colon before a UNC path.
                line = line.replace(',@DISK@', ',:@DISK@').replace(',"@DISK@"', ',:"@DISK@"')
            if token == '@CONTROL@':
                if line.count(':GameLaunchTest:@CONTROL@') != 1:
                    raise ValueError(f'{key} must describe the GameLaunchTest control directory')
            line = line.replace(token, path)
            seen.add(key)
        elif re.fullmatch(r'(?:hardfile|filesystem|uaehf)\d*', key):
            raise ValueError(f'Unexpected storage entry {key}')
        rendered.append(line)
    if seen != replacements.keys():
        raise ValueError(f'Missing profile entries {sorted(replacements.keys() - seen)}')
    return ''.join(rendered)


def startup_with_hook(data):
    marker = b'\nLoadWB\n'
    if data.count(marker) != 1 or STARTUP in data:
        raise RuntimeError('Expected an unmodified Startup-Sequence with one LoadWB line')
    return data.replace(marker, marker + STARTUP)


def install_startup(disk, startup):
    smoke.disk_tool(disk, 'open', 'part=0', '+', 'read', 'S/Startup-Sequence', str(startup))
    startup.write_bytes(startup_with_hook(startup.read_bytes()))
    smoke.disk_tool(disk, 'open', 'part=0', '+', 'rename', 'S/Startup-Sequence', 'S/ScanBench-Startup',
                    '+', 'write', str(startup), 'S/Startup-Sequence')


def prepare_image(source, disk, binary, shared, startup):
    shutil.copyfile(source, disk)
    install_startup(disk, startup)
    smoke.disk_tool(disk, 'open', 'part=0', '+', 'makedir', 'ScanBench', '+',
                    'write', str(binary), 'ScanBench/GameLaunch', '+',
                    'write', str(shared / 'repos.prefs'), 'ScanBench/repos.prefs', '+',
                    'write', str(shared / 'gamelaunch.prefs'), 'ScanBench/gamelaunch.prefs', '+',
                    'write', str(smoke.ROOT / 'assets/genres'), 'ScanBench/genres')


def wait_for_result(shared, guest, timeout, expect_app=False):
    marker = shared / 'result.txt'
    app_status = shared / 'app-rc.txt'

    def marker_ready():
        if marker.exists():
            status = marker.read_text(encoding='ascii').strip()
            if status == 'PASS':
                if not expect_app:
                    return True
                if app_status.is_file() and (code := app_status.read_text(encoding='ascii').strip()):
                    if code != '0':
                        raise RuntimeError(f'Launcher exited with status {code}. See {shared}')
                    return True
            if status == 'FAIL':
                raise RuntimeError(f'Guest benchmark failed. See {shared}')
        return False

    guest.wait(marker_ready, timeout, 0.25,
               early_exit=f'WinUAE exited before the guest benchmark completed. See {shared}',
               timeout_error=RuntimeError(f'Guest benchmark timed out. See {shared}'))


@contextmanager
def disposable_disk(disk, keep=False):
    """Yield the guest that may own disk, then delete disk unless kept or possibly in use."""
    guest = smoke.GuestProcess(disk.parent)
    try:
        yield guest
    finally:
        if guest.could_be_running:
            print(f'Kept {disk} because WinUAE shutdown could not be confirmed', file=sys.stderr)
        elif not keep:
            try:
                disk.unlink(missing_ok=True)
            except OSError as exc:
                print(f'WARNING: could not remove {disk}: {exc}', file=sys.stderr)


def boot_guest(template, disk, shared, config, timeout, expect_app=False, guest=None, machine=DEFAULT_MACHINE):
    profile = render_profile(template, smoke.windows_path(disk), smoke.windows_path(shared), machine)
    config.write_bytes(profile.encode('cp1252'))
    config_win = smoke.windows_path(config)
    if ' ' in config_win:
        raise RuntimeError('The Windows path to the benchmark workspace must be space-free')
    with guest or smoke.GuestProcess(config.parent) as guest:
        guest.start(config_win)
        wait_for_result(shared, guest, timeout, expect_app)


def memory_low_water(values, chip_before, fast_before, chip_after, fast_after):
    chip, fast, largest_chip, largest_fast, samples = map(int, values)
    if (samples < 2 or not 0 <= largest_chip <= chip <= min(chip_before, chip_after)
            or not 0 <= largest_fast <= fast <= min(fast_before, fast_after)):
        raise ValueError('Invalid observed memory low-water mark')
    return dict(chip_free_low=chip, fast_free_low=fast, largest_chip_low=largest_chip,
                largest_fast_low=largest_fast, samples=samples)


def scan_marker(log, *, require_memory=False):
    records = [line.split()[1:] for line in log.splitlines() if line.startswith('SCAN_MARKER ')]
    if len(records) != 1:
        raise ValueError('Expected one scan timing record')
    frequency, start_hi, start_lo, end_hi, end_lo, poll, chip0, fast0, chip1, fast1 = map(int, records[0])
    start, end = (start_hi << 32) | start_lo, (end_hi << 32) | end_lo
    if frequency <= 0 or end <= start or poll <= 0:
        raise ValueError('Invalid E-clock timing record')
    sample = dict(seconds=(end - start) / frequency, ticks=end - start, frequency=frequency,
                  poll_vblanks=poll, chip_before=chip0, fast_before=fast0, chip_after=chip1, fast_after=fast1)
    memory = [line.split()[1:] for line in log.splitlines() if line.startswith('SCAN_MEMORY ')]
    if len(memory) > 1 or (require_memory and not memory):
        raise ValueError('Expected one scan memory record')
    if memory:
        sample['memory_low_water'] = memory_low_water(memory[0], chip0, fast0, chip1, fast1)
        sample['memory_observed_until'] = 'first-shared-access-to-saved-list'
    return sample


def verify_csv(shared, expected_paths):
    saved = shared / 'saved.csv'
    digest = sha256(saved)
    if sha256(shared / 'at-marker.csv') != digest:
        raise ValueError('First shared access did not see the final CSV')
    with saved.open('rb') as stream:
        stream.seek(-1, 2)
        if stream.read(1) != b'\n':
            raise ValueError('Saved CSV ended in an incomplete row')
    with saved.open(newline='', encoding='latin-1') as stream:
        rows = list(csv.reader(stream, delimiter=';', strict=True))
    actual = {row[3] for row in rows if len(row) >= 9}
    if actual != expected_paths or len(rows) != len(expected_paths):
        missing, extra = sorted(expected_paths - actual), sorted(actual - expected_paths)
        raise ValueError(f'Expected {len(expected_paths)} rows, got {len(rows)}; '
                         f'first missing {missing[:3]}, first unexpected {extra[:3]}')
    return digest


def read_phases(path):
    if not path.is_file():
        return None
    frequency, *rows = (line.split() for line in path.read_text(encoding='ascii').splitlines())
    if frequency[0] != 'frequency' or int(frequency[1]) <= 0:
        raise ValueError('Invalid scan probe frequency')
    timings = {name: {'ticks': int(ticks), 'calls': int(calls)} for name, ticks, calls in rows}
    if timings['scan']['calls'] != 1 or timings['save']['calls'] != 1:
        raise ValueError('Expected exactly one scan and save in the phase probe')
    dos = ('lock', 'unlock', 'examine', 'exnext', 'name-from-lock', 'metadata-lock')
    if set(dos) <= timings.keys():
        dos += tuple(name for name in ('info', 'current-dir') if name in timings)
        timings['dos'] = {field: sum(timings[name][field] for name in dos)
                          for field in ('ticks', 'calls')}
    return dict(frequency=int(frequency[1]), timings=timings)


def verify_volumes(shared):
    volumes = (shared / 'volumes.txt').read_text(encoding='latin-1')
    if not any(line.rstrip().endswith(' BENCH') for line in volumes.splitlines()):
        raise RuntimeError(f'BENCH: was absent from the mounted disks. See {shared}')
    if 'validating' in volumes.lower():
        raise RuntimeError(f'Filesystem validation can affect guest timing. See {shared}')


def run_guest(args, template, driver, binary, expected_paths, destination, preferences):
    shared = destination / 'control'
    shared.mkdir(parents=True)
    disk = destination / 'guest.hdf'
    for name, script in GUEST_SCRIPTS.items():
        (shared / name).write_text(script, encoding='ascii')
    (shared / 'gamelaunch.prefs').write_text(preferences, encoding='ascii')
    shutil.copyfile(driver, shared / 'native-input')
    with disposable_disk(disk, args.keep_artifacts) as guest:
        prepare_image(args.image, disk, binary, shared, destination / 'startup-sequence')
        boot_guest(template, disk, shared, destination / 'bench.uae', args.timeout,
                   expect_app=True, guest=guest, machine=args.machine)
    verify_volumes(shared)
    sample = scan_marker((shared / 'scan.log').read_text(encoding='latin-1'), require_memory=True)
    verify_guest_memory(args.machine, sample['chip_before'], sample['fast_before'])
    sample['csv_sha256'] = verify_csv(shared, expected_paths)
    sample['binary_sha256'] = sha256(binary)
    sample['versions'] = (shared / 'versions.txt').read_text(encoding='latin-1').strip()
    phases = read_phases(shared / 'scan-phases.txt')
    if phases:
        sample['phases'] = phases
    return sample


def emulator_hash():
    path = smoke.run('wslpath', '-u', smoke.EXE, capture_output=True, text=True).stdout.strip()
    return sha256(Path(path))


def parse_binary(value):
    name, separator, filename = value.partition('=')
    if not separator or not name or any(char not in 'abcdefghijklmnopqrstuvwxyz0123456789-_' for char in name):
        raise argparse.ArgumentTypeError('Expected a build argument in the form name=/path/to/launcher')
    return name, Path(filename).resolve()


def guest_scripts_hash():
    scripts = {name: script.encode('ascii') for name, script in GUEST_SCRIPTS.items()}
    scripts['startup-hook'] = STARTUP
    digest = hashlib.sha256()
    for name, contents in sorted(scripts.items()):
        digest.update(name.encode('ascii') + b'\0' + contents + b'\0')
    return digest.hexdigest()


def completed_samples(report, inputs, builds, repetitions):
    for key, value in inputs.items():
        if report.get(key) != value:
            raise ValueError(f'Cannot resume with a different {key}')
    if report.get('build_sha256', builds) != builds:
        raise ValueError('Cannot resume with different app binaries')
    first_round = [sample['build'] for sample in report['samples'] if sample['repetition'] == 1]
    if report.get('build_order', first_round) != list(builds):
        raise ValueError('Cannot resume with a different build order')
    completed = set()
    for sample in report['samples']:
        build, repetition = sample['build'], sample['repetition']
        key = (repetition, build)
        if build not in builds or sample['binary_sha256'] != builds[build]:
            raise ValueError(f'Cannot resume with a different {build} binary')
        if key in completed or not 1 <= repetition <= repetitions:
            raise ValueError(f'Unexpected completed sample {key}')
        completed.add(key)
    return completed


def write_report(output, report):
    temporary = output / 'report.json.tmp'
    temporary.write_text(json.dumps(report, indent=2) + '\n', encoding='ascii')
    temporary.replace(output / 'report.json')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', type=Path, required=True, help='IDE profile with @DISK@ and @CONTROL@ mount paths')
    parser.add_argument('--image', type=Path, required=True, help='RDB image with boot partition 0 and BENCH:Games')
    parser.add_argument('--expected-paths', type=Path, required=True, help='expected guest paths, one per line')
    parser.add_argument('--build', action='append', type=parse_binary, required=True)
    add_machine_argument(parser)
    parser.add_argument('--probe', action='append', default=[], metavar='BUILD',
                        help='require phase timing records from this build')
    parser.add_argument('--use-metadata', action='store_true',
                        help='apply game metadata during scans')
    parser.add_argument('--smart-spaces', action='store_true',
                        help='apply smart spaces to directory titles during scans')
    parser.add_argument('--same-csv', nargs=2, metavar=('BASELINE', 'CANDIDATE'),
                        help='require byte-identical CSVs between two named builds')
    parser.add_argument('--resume', type=Path, metavar='RUN_DIRECTORY',
                        help='reuse completed samples and the original driver in this directory')
    parser.add_argument('--repeat', type=int, default=5)
    parser.add_argument('--timeout', type=int, default=1920)
    parser.add_argument('--keep-artifacts', action='store_true',
                        help='keep each disposable guest disk after WinUAE exits')
    args = parser.parse_args()
    builds = dict(args.build)
    if len(builds) != len(args.build) or args.repeat < 1 or args.timeout < 1:
        parser.error('Use distinct build names, a positive repeat count, and a positive timeout')
    if args.same_csv and (len(set(args.same_csv)) != 2 or not set(args.same_csv) <= builds.keys()):
        parser.error('--same-csv needs two distinct build names from --build')
    if not set(args.probe) <= builds.keys():
        parser.error('--probe needs a build name from --build')
    template = args.profile.read_bytes().decode('cp1252')
    render_profile(template, 'DUMMY', 'DUMMY', args.machine)
    build_cpus = {name: check_binary_cpu(path, args.machine) for name, path in builds.items()}
    expected_lines = args.expected_paths.read_text(encoding='latin-1').splitlines()
    expected = set(expected_lines)
    if not expected or len(expected) != len(expected_lines) or any(not path.startswith('BENCH:Games/') for path in expected):
        parser.error('The path manifest must describe a nonempty BENCH:Games tree')
    image_digest = sha256(args.image)
    preferences = scan_preferences(args.use_metadata, args.smart_spaces)
    inputs = {
        'profile_sha256': sha256(args.profile), 'image_sha256': image_digest,
        'expected_paths_sha256': sha256(args.expected_paths), 'emulator_sha256': emulator_hash(),
        'preferences': preferences.splitlines(), 'rows': len(expected),
        'guest_scripts_sha256': guest_scripts_hash(), 'machine': machine_record(template, args.machine),
        'scan_memory_schema': 1,
    }
    binaries = {name: sha256(path) for name, path in builds.items()}
    output = args.resume.resolve() if args.resume else Path(tempfile.mkdtemp(prefix='scan-bench-', dir=smoke.BASE))
    print(f'Benchmark artifacts: {output}', flush=True)
    with smoke.runner_lock():
        if smoke.winuae_is_running():
            raise RuntimeError('Another process owns WinUAE')
        driver = output / 'driver'
        if args.resume:
            report = json.loads((output / 'report.json').read_text(encoding='ascii'))
            completed = completed_samples(report, inputs, binaries, args.repeat)
            if report['driver_sha256'] != sha256(driver / 'native-input'):
                raise ValueError('Cannot resume with a different guest driver')
            if any(sample['build'] in args.probe and 'phases' not in sample for sample in report['samples']):
                raise ValueError('A completed probe sample lacks phase timings')
            print(f'Reusing {len(completed)} completed samples', flush=True)
        else:
            driver.mkdir()
            smoke.build_probe(driver, 'native-input')
            report = dict(inputs, samples=[], driver_sha256=sha256(driver / 'native-input'))
            completed = set()
        report['build_sha256'] = binaries
        report['build_cpus'] = build_cpus
        report['build_order'] = list(builds)
        report.pop('summary', None)
        write_report(output, report)
        for repetition in range(args.repeat):
            order = list(builds)
            shift = repetition % len(order)
            for name in order[shift:] + order[:shift]:
                if (repetition + 1, name) in completed:
                    continue
                label = f'{repetition + 1}-{name}'
                destination = output / label
                retry = 2
                while destination.exists():
                    destination = output / f'{label}-retry{retry}'
                    retry += 1
                sample = run_guest(args, template, driver / 'native-input', builds[name], expected,
                                   destination, preferences)
                if name in args.probe and 'phases' not in sample:
                    raise RuntimeError(f'{name} did not produce the required phase timings')
                if sample['binary_sha256'] != binaries[name]:
                    raise RuntimeError(f'{name} changed during the benchmark')
                sample.update(build=name, repetition=repetition + 1, artifact_directory=destination.name,
                              resumed=args.resume is not None)
                report['samples'].append(sample)
                write_report(output, report)
                print(f'{name} sample {repetition + 1} {sample["seconds"]:.3f}s', flush=True)
    if sha256(args.image) != image_digest:
        raise RuntimeError('The source IDE image changed during the benchmark')
    if args.same_csv:
        hashes = {sample['csv_sha256'] for sample in report['samples'] if sample['build'] in args.same_csv}
        if len(hashes) != 1:
            raise RuntimeError(f'{args.same_csv[0]} and {args.same_csv[1]} saved different CSVs')
    report['summary'] = {}
    for name in builds:
        samples = [sample for sample in report['samples'] if sample['build'] == name]
        if len({sample['csv_sha256'] for sample in samples}) != 1:
            raise RuntimeError(f'{name} produced different CSVs on the same input')
        values = [sample['seconds'] for sample in samples]
        summary = dict(median_seconds=median(values), min_seconds=min(values), max_seconds=max(values))
        report['summary'][name] = summary
        print(f'{name} median {summary["median_seconds"]:.3f}s, range {min(values):.3f}–{max(values):.3f}s')
    write_report(output, report)


if __name__ == '__main__':
    main()
