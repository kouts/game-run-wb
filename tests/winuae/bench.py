#!/usr/bin/env python3
"""Time first repository imports and controlled rescans on disposable WinUAE IDE images."""

import argparse
from contextlib import contextmanager
import hashlib
import json
from pathlib import Path
import re
import shutil
from statistics import median
import sys

from benchmark_rows import (CSV_LIST, attached_rows, build_csv_record_tool, dump_records, normalized_snapshot,
                            record_rows, saved_list_name, snapshot_name, verify_attached_rows, verify_csv_framing,
                            visible_saved_row)
import smoke


PREFERENCES = 'hide_side_panel=0\nsave_stats_on_exit=0\n'
# Encoded candidate builds predate the current settings and read these retired scan keys.
STORAGE_PREFERENCES = (
    'hide_side_panel=0\nhide_screenshots=1\n'
    'save_stats_on_exit=0\ntitles_from_dirs=1\nno_smart_spaces=1\nlast_scan_setup=0\n'
)
SCAN_LOCATION = 'BENCH:Games'
DEFAULT_MACHINE = 'a1200-68020'
PAL_ECLOCK = 709379
PAL_VBLANK_HZ = 50
SCAN_READY_PROTOCOL = b'launcher/scan-bench-v3'
SCAN_DISPATCH_SECONDS = 5
SCAN_DEADLINE_SECONDS = 1800
SCAN_OBSERVATION_MAX_SECONDS = 1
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
STARTUP = b'\nIF EXISTS LauncherTest:run\n  Execute LauncherTest:run\nEndIF\n'
RUN_SCRIPT = f'''FailAt 21
Version FULL >LauncherTest:versions.txt
Version scsi.device FULL >>LauncherTest:versions.txt
Info >LauncherTest:volumes.txt
Copy SYS:ScanBench/{smoke.PREFERENCES_FILE} ENVARC:{smoke.PREFERENCES_FILE}
C:Run >NIL: Execute LauncherTest:launch-app
LauncherTest:native-input scan-bench >LauncherTest:scan.log
IF WARN
  Echo FAIL >LauncherTest:result.txt
ELSE
  Copy SYS:ScanBench/gameslist.csv LauncherTest:saved.csv
  IF WARN
    Echo FAIL >LauncherTest:result.txt
  ELSE
    Echo PASS >LauncherTest:result.txt
  ENDIF
EndIF
'''
LAUNCH_APP = '''FailAt 21
Stack 65536
CD SYS:ScanBench
SYS:ScanBench/launcher >LauncherTest:app.log
Echo "$RC" >LauncherTest:app-rc.txt
'''
GUEST_SCRIPTS = {'run': RUN_SCRIPT, 'launch-app': LAUNCH_APP}


def scan_guest_scripts(rows, *, rescan, sample_memory, filename=CSV_LIST):
    filename = saved_list_name(filename)
    mode = 'rescan' if rescan else 'ready'
    arm = 'memory' if sample_memory else 'timing'
    driver = 'native-input scan-bench'
    invocation = driver if rows is None else f'{driver} {mode} {rows} {arm}'
    if filename != CSV_LIST:
        invocation += f' {filename}'
    run = RUN_SCRIPT.replace(f'SYS:ScanBench/{CSV_LIST}', f'SYS:ScanBench/{filename}').replace(driver, invocation)
    run = run.replace('LauncherTest:saved.csv', 'LauncherTest:' + snapshot_name('saved', filename))
    scripts = dict(GUEST_SCRIPTS, run=run)
    if filename == CSV_LIST:
        # The saved list's location header holds the scan location. A rescan starts with it resolved.
        scripts['starting-locations'] = location_header(rescan)
    else:
        # Encoded candidate builds predate the location header and read the retired location file.
        scripts['repos.prefs'] = SCAN_LOCATION + '\n'
    if rows is not None:
        scripts['scan-ready-mode'] = 'enabled\n'
    return scripts


def location_header(resolved):
    return f'@locations\nP{SCAN_LOCATION}\nD{SCAN_LOCATION if resolved else ""}\n@\n'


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
    """Return the CPU target in launcher's About text, if present, after checking the machine can run it."""
    targets = set(re.findall(rb'%s (680[0-9]0)\n%s: ', binary.read_bytes()))
    cpu = targets.pop().decode('ascii') if len(targets) == 1 else None
    if cpu and int(cpu) > int(MACHINES[machine]['cpu_model']):
        raise ValueError(f'{binary} is built for the {cpu} and cannot run on {machine}')
    return cpu


def scan_memory_limits(template, machine):
    required = MACHINES[machine]
    if 'chipmem_size' in required:
        return int(required['chipmem_size']) * 512 * 1024, int(required['fastmem_size']) * 1024 * 1024

    settings = profile_settings(template)
    chip = int(settings.get('chipmem_size', ['4'])[-1]) * 512 * 1024
    # A1200 profiles can add Fast in several banks. Count configured capacity,
    # including board memory, even when the selected CPU cannot see every bank.
    fast = 0
    for key, values in settings.items():
        if key == 'fastmem_size' or EXTRA_MEMORY.fullmatch(key):
            fast += int(values[-1]) * (1024 if key.endswith('_k') else 1024 * 1024)
    if any(settings.get(key, ['0'])[-1] != '0' for key in ('addmem1', 'addmem2', 'bogomem_size')):
        return chip, None  # Other expansion types can contribute Fast memory.
    return chip, fast if 'fastmem_size' in settings or fast else None


def verify_guest_memory(machine, chip_free, fast_free, *, endpoint=False, limits=None):
    """Check bounds and require configured memory to be present before work begins."""
    required = MACHINES[machine]
    if limits is None:
        if 'chipmem_size' not in required:
            return
        limits = scan_memory_limits('', machine)
    chip, fast = limits
    chip_min = 0 if endpoint else 1
    fast_min = 1 if not endpoint and fast and machine != DEFAULT_MACHINE else 0
    if not chip_min <= chip_free <= chip or fast_free < fast_min or (fast is not None and fast_free > fast):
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
                if line.count(':LauncherTest:@CONTROL@') != 1:
                    raise ValueError(f'{key} must describe the LauncherTest control directory')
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


def copy_image(source, disk, expected_digest):
    shutil.copyfile(source, disk)
    if expected_digest is not None and sha256(disk) != expected_digest:
        raise RuntimeError('The copied IDE image does not match the recorded source digest')


def prepare_image(source, disk, binary, shared, startup, *, image_digest=None, filename=CSV_LIST):
    copy_image(source, disk, image_digest)
    install_startup(disk, startup)
    commands = ['makedir', 'ScanBench', '+', 'write', str(binary), 'ScanBench/launcher']
    if (shared / 'repos.prefs').is_file():
        commands += ['+', 'write', str(shared / 'repos.prefs'), 'ScanBench/repos.prefs']
    commands += ['+', 'write', str(shared / smoke.PREFERENCES_FILE), f'ScanBench/{smoke.PREFERENCES_FILE}',
                 '+', 'write', str(smoke.ROOT / 'assets/genres'), 'ScanBench/genres']
    smoke.disk_tool(disk, 'open', 'part=0', '+', *commands)
    fixture = shared / snapshot_name('starting-gameslist', filename)
    if (shared / 'starting-locations').is_file():
        header = (shared / 'starting-locations').read_bytes()
        snapshot = shared / 'starting-snapshot.csv'
        snapshot.write_bytes(header + (fixture.read_bytes() if fixture.is_file() else b''))
        fixture = snapshot
    if fixture.is_file():
        smoke.disk_tool(disk, 'open', 'part=0', '+', 'write', str(fixture), f'ScanBench/{filename}')


def wait_for_result(shared, guest, timeout, expect_app=False):
    marker = shared / 'result.txt'
    app_status = shared / 'app-rc.txt'

    def marker_ready():
        code = app_status.read_text(encoding='ascii').strip() if expect_app and app_status.is_file() else ''
        if code and code != '0':
            raise RuntimeError(f'Launcher exited with status {code}. See {shared}')
        if marker.exists():
            status = marker.read_text(encoding='ascii').strip()
            if status == 'PASS' and (not expect_app or code == '0'):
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


def log_records(log, label):
    return [line.split()[1:] for line in log.splitlines() if line.startswith(label + ' ')]


def clock_ticks(high, low):
    if not 0 <= high <= 0xffffffff or not 0 <= low <= 0xffffffff:
        raise ValueError('Invalid E-clock counter')
    return (high << 32) | low


def scan_marker(log, *, require_memory=False, ready_rows=None, startup_rows=0, sample_memory=True):
    records = log_records(log, 'SCAN_MARKER')
    if len(records) != 1:
        raise ValueError('Expected one scan timing record')
    frequency, start_hi, start_lo, end_hi, end_lo, poll, chip0, fast0, chip1, fast1 = map(int, records[0])
    start, end = clock_ticks(start_hi, start_lo), clock_ticks(end_hi, end_lo)
    if frequency <= 0 or end <= start or poll <= 0:
        raise ValueError('Invalid E-clock timing record')
    sample = dict(seconds=(end - start) / frequency, ticks=end - start, frequency=frequency,
                  poll_vblanks=poll, chip_before=chip0, fast_before=fast0, chip_after=chip1, fast_after=fast1)
    ready = log_records(log, 'SCAN_READY')
    started = log_records(log, 'SCAN_STARTED')
    committed = log_records(log, 'SCAN_SAVE_COMMITTED')
    observed = log_records(log, 'SCAN_OBSERVED')
    checkpoints = [(chip0, fast0), (chip1, fast1)]
    observations = {}
    if ready_rows is not None:
        deadline = start + SCAN_DEADLINE_SECONDS * frequency
        if frequency != PAL_ECLOCK or poll != 3 or end > deadline:
            raise ValueError('Invalid PAL scan timing')
        if len(started) != 1 or len(started[0]) != 2:
            raise ValueError('Expected one scan dispatch record')
        dispatch = clock_ticks(*map(int, started[0]))
        if not start <= dispatch <= min(end, start + SCAN_DISPATCH_SECONDS * frequency):
            raise ValueError('Scan dispatch was outside its deadline')
        if len(ready) != 1:
            raise ValueError('Expected one scan-ready timing record')
        hi, lo, initial, rows = map(int, ready[0])
        finished = clock_ticks(hi, lo)
        if not dispatch < finished <= deadline or (initial, rows) != (startup_rows, ready_rows):
            raise ValueError('Invalid scan-ready time or visible row count')
        if len(committed) != 1 or len(committed[0]) != 2:
            raise ValueError('Expected one scan save-committed record')
        committed_at = clock_ticks(*map(int, committed[0]))
        if not dispatch < committed_at < finished or committed_at > end:
            raise ValueError('Scan save commitment was outside its timing boundaries')
        sample['dispatch'] = dict(ticks=dispatch - start, seconds=(dispatch - start) / frequency)
        sample['save_committed'] = dict(ticks=committed_at - start, seconds=(committed_at - start) / frequency)
        sample['list_ready'] = dict(seconds=(finished - start) / frequency, ticks=finished - start,
                                    startup_rows=initial, rows=rows)
        if sample_memory:
            markers = {'before': start, 'saved': end, 'ready': finished}
            for point, *values in observed:
                hi, lo, chip, fast, largest_chip, largest_fast = map(int, values)
                if (point not in markers or point in observations or
                        not (0 <= largest_chip <= chip and 0 <= largest_fast <= fast)):
                    raise ValueError('Invalid scan memory observation')
                at = clock_ticks(hi, lo)
                offset = at - markers[point]
                delay = -offset if point == 'before' else offset
                if not 0 <= delay <= frequency * SCAN_OBSERVATION_MAX_SECONDS:
                    raise ValueError(f'Scan memory observation {point} was outside its offset bound')
                observations[point] = dict(eclock_ticks=at, offset_ticks=offset, offset_seconds=offset / frequency,
                                           chip_free=chip, fast_free=fast,
                                           largest_chip=largest_chip, largest_fast=largest_fast)
            if observations.keys() != markers.keys():
                raise ValueError('Expected pre-scan, saved and list-ready memory observations')
            before, saved, list_ready = (observations[point] for point in ('before', 'saved', 'ready'))
            if ((before['chip_free'], before['fast_free']) != (chip0, fast0) or
                    (saved['chip_free'], saved['fast_free']) != (chip1, fast1)):
                raise ValueError('Scan memory observations disagree with timing records')
            checkpoints.append((list_ready['chip_free'], list_ready['fast_free']))
            sample['memory_observations'] = observations
    elif ready or started or committed or observed:
        raise ValueError('Unexpected extended scan timing record')

    memory = log_records(log, 'SCAN_MEMORY')
    if len(memory) > 1 or ((require_memory or observations) and not memory):
        raise ValueError('Expected one scan memory record')
    if not sample_memory:
        if memory or observed or chip1 or fast1:
            raise ValueError('Timing-only sample contains timed memory observations')
        del sample['chip_after'], sample['fast_after']
    if memory:
        min_chip, min_fast = map(min, zip(*checkpoints))
        low = memory_low_water(memory[0], min_chip, min_fast, min_chip, min_fast)
        if observations:
            # Three dedicated samples plus at most one additional sample per poll.
            elapsed = max(point['eclock_ticks'] for point in observations.values()) - start
            poll_ticks_scaled = frequency * poll
            polls = (elapsed * PAL_VBLANK_HZ + poll_ticks_scaled - 1) // poll_ticks_scaled
            if not len(observations) <= low['samples'] <= len(observations) + polls:
                raise ValueError('Invalid extended scan memory sample count')
        if any(low['largest_chip_low'] > point['largest_chip'] or low['largest_fast_low'] > point['largest_fast']
               for point in sample.get('memory_observations', {}).values()):
            raise ValueError('Invalid observed largest-block low-water mark')
        sample['memory_low_water'] = low
        sample['memory_observed_until'] = ('both-checkpoints-observed' if ready
                                           else 'first-shared-access-to-saved-list')
    return sample


def verify_scan_rows(rows, expected_paths, *, start_fixture=False):
    if start_fixture and not all(map(visible_saved_row, rows)):
        raise ValueError('The rescan fixture must contain visible saved-list records')
    paths = {row[3].decode('latin-1') for row in rows}
    if paths != expected_paths or len(rows) != len(expected_paths):
        missing, extra = sorted(expected_paths - paths), sorted(paths - expected_paths)
        raise ValueError(f'Expected {len(expected_paths)} rows, got {len(rows)}; '
                         f'first missing {missing[:3]}, first unexpected {extra[:3]}')


def verify_scan_snapshots(shared, expected_paths, tool, *, filename=CSV_LIST, expected_csv_digest=None,
                          expected_records_digest=None):
    saved = shared / snapshot_name('saved', filename)
    marker = shared / snapshot_name('at-marker', filename)
    digest = sha256(saved)
    if sha256(marker) != digest:
        raise ValueError('First shared access did not see the final saved list')
    if filename == CSV_LIST:
        header = location_header(True).encode('ascii')
        contents = saved.read_bytes()
        if not contents.startswith(header):
            raise ValueError('The saved CSV does not start with the resolved scan location')
        if expected_csv_digest is not None and hashlib.sha256(contents[len(header):]).hexdigest() != expected_csv_digest:
            raise ValueError('The first-access and final CSVs differ from --expected-csv')
        verify_csv_framing(saved)
    rows, records_digest = normalized_snapshot(tool, saved)
    _, marker_records_digest = normalized_snapshot(tool, marker)
    if marker_records_digest != records_digest:
        raise ValueError('First shared access did not decode to the final saved records')
    if expected_records_digest is not None and records_digest != expected_records_digest:
        raise ValueError('Decoded scan records differ from --expected-csv')
    verify_scan_rows(rows, expected_paths)
    hashes = dict(saved_list_sha256=digest, records_sha256=records_digest)
    if filename == CSV_LIST:
        hashes['csv_sha256'] = digest
    return rows, hashes


def read_phases(path):
    if not path.is_file():
        return None
    records = [line.split() for line in path.read_text(encoding='ascii').splitlines()]
    if not records or len(records[0]) != 2 or records[0][0] != 'frequency' or int(records[0][1]) <= 0:
        raise ValueError('Invalid scan probe frequency')
    frequency, *rows = records
    timings = {name: {'ticks': int(ticks), 'calls': int(calls)} for name, ticks, calls in rows}
    if len(timings) != len(rows) or any(min(phase.values()) < 0 for phase in timings.values()):
        raise ValueError('Invalid scan phase timings')
    if timings.get('scan', {}).get('calls') != 1:
        raise ValueError('Expected exactly one scan in the phase probe')
    save = timings.get('save', {})
    if save.get('calls') not in (0, 1) or bool(save['ticks']) != bool(save['calls']):
        raise ValueError('Invalid save timings in the phase probe')
    dos = ('lock', 'unlock', 'examine', 'exnext', 'name-from-lock')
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


def read_scan_sample(shared, machine, expected_paths, *, ready, rescan, sample_memory,
                     tool, filename=CSV_LIST, limits=None, expected_csv_digest=None, expected_records_digest=None):
    log = (shared / 'scan.log').read_text(encoding='latin-1')
    sample = scan_marker(log, require_memory=sample_memory, ready_rows=len(expected_paths) if ready else None,
                         startup_rows=len(expected_paths) if rescan else 0, sample_memory=sample_memory)
    verify_guest_memory(machine, sample['chip_before'], sample['fast_before'], limits=limits)
    if sample_memory:
        verify_guest_memory(machine, sample['chip_after'], sample['fast_after'], endpoint=True, limits=limits)
    for point in sample.get('memory_observations', {}).values():
        verify_guest_memory(machine, point['chip_free'], point['fast_free'], endpoint=True, limits=limits)
    phases = read_phases(shared / 'scan-phases.txt')
    if ready:
        if log_records(log, 'SCAN_FOCUS') != [['7']]:
            raise ValueError('Expected one active, requester-free scan focus acknowledgment')
        if not phases or phases['frequency'] != sample['frequency']:
            raise ValueError('Missing or mismatched scan probe E-clock frequency')
        scan_ticks, save_ticks = (phases['timings'][name]['ticks'] for name in ('scan', 'save'))
        dispatch_ticks = sample['dispatch']['ticks']
        keys = log_records(log, 'SCAN_RESCAN_FILE')
        if rescan and keys:
            if len(keys) != 1 or len(keys[0]) != 2 or not all(int(key) > 0 for key in keys[0]):
                raise ValueError('Invalid OFS/FFS rescan file keys')
            sample['saved_list_replaced'] = keys[0][0] != keys[0][1]
        if (scan_ticks <= 0 or (save_ticks <= 0 and sample.get('saved_list_replaced') is not False) or
                scan_ticks + save_ticks > sample['save_committed']['ticks'] - dispatch_ticks):
            raise ValueError('Invalid scan and save spans within save-committed timing')
        if log_records(log, 'SCAN_ROWS') != [[str(len(expected_paths)), '-1']]:
            raise ValueError('Expected verification of refreshed rows with empty selection')
    if phases:
        sample['phases'] = phases
    rows, hashes = verify_scan_snapshots(shared, expected_paths, tool, filename=filename,
                                        expected_csv_digest=expected_csv_digest,
                                        expected_records_digest=expected_records_digest)
    sample.update(hashes)
    if ready:
        capture = shared / 'scan-rows.bin'
        verify_attached_rows(capture, attached_rows(rows))
        sample['attached_rows'] = dict(rows=len(expected_paths), selected_index=-1, sha256=sha256(capture))
    return sample


def run_guest(args, template, driver, binary, expected_paths, destination, preferences, scripts,
              fixture, fixture_digest, fixture_records_digest, expected_csv_digest, expected_records_digest, limits, *,
              image_digest, filename, tool):
    shared = destination / 'control'
    shared.mkdir(parents=True)
    disk = destination / 'guest.hdf'
    for name, script in scripts.items():
        (shared / name).write_text(script, encoding='ascii')
    if fixture:
        staged = shared / snapshot_name('starting-gameslist', filename)
        shutil.copyfile(fixture, staged)
        if sha256(staged) != fixture_digest:
            raise ValueError('The rescan fixture changed during the benchmark')
        _, staged_records_digest = normalized_snapshot(tool, staged)
        if staged_records_digest != fixture_records_digest:
            raise ValueError(f'{staged}: staged rescan fixture does not decode to the CSV reference records')
    (shared / smoke.PREFERENCES_FILE).write_text(preferences, encoding='ascii')
    shutil.copyfile(driver, shared / 'native-input')
    with disposable_disk(disk, args.keep_artifacts) as guest:
        prepare_image(args.image, disk, binary, shared, destination / 'startup-sequence', image_digest=image_digest,
                      filename=filename)
        boot_guest(template, disk, shared, destination / 'bench.uae', args.timeout,
                   expect_app=True, guest=guest, machine=args.machine)
    verify_volumes(shared)
    sample = read_scan_sample(shared, args.machine, expected_paths, ready=args.ready,
                              rescan=fixture is not None, sample_memory=not args.no_memory_sampling,
                              limits=limits, expected_csv_digest=expected_csv_digest,
                              expected_records_digest=expected_records_digest, tool=tool, filename=filename)
    sample['binary_sha256'] = sha256(binary)
    sample['versions'] = (shared / 'versions.txt').read_text(encoding='latin-1').strip()
    return sample


def emulator_hash():
    path = smoke.run('wslpath', '-u', smoke.EXE, capture_output=True, text=True).stdout.strip()
    return sha256(Path(path))


def parse_binary(value):
    name, separator, filename = value.partition('=')
    if not separator or not name or any(char not in 'abcdefghijklmnopqrstuvwxyz0123456789-_' for char in name):
        raise argparse.ArgumentTypeError('Expected a build argument in the form name=/path/to/launcher')
    return name, Path(filename).resolve()


def guest_scripts_hash(guest_scripts=GUEST_SCRIPTS):
    scripts = {name: script.encode('ascii') for name, script in guest_scripts.items()}
    scripts['startup-hook'] = STARTUP
    digest = hashlib.sha256()
    for name, contents in sorted(scripts.items()):
        digest.update(name.encode('ascii') + b'\0' + contents + b'\0')
    return digest.hexdigest()


def check_compared_samples(samples, pair, field):
    if pair is None:
        return
    hashes = {sample.get(field) for sample in samples if sample['build'] in pair}
    if len(hashes) > 1 or None in hashes:
        raise ValueError(f'{pair[0]} and {pair[1]} have different or missing {field}')


def completed_samples(report, inputs, builds, repetitions):
    for key, value in inputs.items():
        if report.get(key) != value:
            raise ValueError(f'Cannot resume with a different {key}')
    if report.get('build_sha256', builds) != builds:
        raise ValueError('Cannot resume with different app binaries')
    if report.get('expected_csv_sha256') != inputs.get('expected_csv_sha256'):
        raise ValueError('Cannot resume with a different expected CSV')
    first_round = [sample['build'] for sample in report['samples'] if sample['repetition'] == 1]
    if report.get('build_order', first_round) != list(builds):
        raise ValueError('Cannot resume with a different build order')
    completed = set()
    expected_records = inputs.get('expected_records_sha256')
    for sample in report['samples']:
        build, repetition = sample['build'], sample['repetition']
        key = (repetition, build)
        if build not in builds or sample['binary_sha256'] != builds[build]:
            raise ValueError(f'Cannot resume with a different {build} binary')
        if key in completed or not 1 <= repetition <= repetitions:
            raise ValueError(f'Unexpected completed sample {key}')
        if expected_records and sample.get('records_sha256') != expected_records:
            raise ValueError(f'Completed sample {key} differs from --expected-csv')
        completed.add(key)
    check_compared_samples(report['samples'], inputs.get('same_csv'), 'csv_sha256')
    check_compared_samples(report['samples'], inputs.get('same_records'), 'records_sha256')
    return completed


def write_report(output, report):
    temporary = output / 'report.json.tmp'
    temporary.write_text(json.dumps(report, indent=2) + '\n', encoding='ascii')
    temporary.replace(output / 'report.json')


def main():
    parser = argparse.ArgumentParser(
        description=__doc__,
        epilog='CSV builds need --ready. Encoded --storage builds can omit it to time scan submission '
               'to the first readable saved list. With --ready, '
               'wait for a successful save before polling and verify native menu dispatch, '
               'the refreshed list, and empty selection. Memory sampling '
               'continues until the driver has observed both checkpoints. Rescan stages its input '
               'on an AmigaDOS OFS/FFS boot partition and times the first readable replacement. '
               'Run the same workload and probes with --no-memory-sampling to measure sampling overhead.',
    )
    parser.add_argument('--profile', type=Path, required=True, help='IDE profile with @DISK@ and @CONTROL@ mount paths')
    parser.add_argument('--image', type=Path, required=True, help='RDB image with boot partition 0 and BENCH:Games')
    parser.add_argument('--expected-paths', type=Path, required=True, help='expected guest paths, one per line')
    parser.add_argument('--expected-csv', type=Path, metavar='CSV',
                        help='require these decoded records for all builds and, for CSV builds, these exact rows '
                             'after the location header')
    parser.add_argument('--build', action='append', type=parse_binary, required=True)
    add_machine_argument(parser)
    parser.add_argument('--probe', action='append', default=[], metavar='BUILD',
                        help='require phase timing records from this build')
    parser.add_argument('--ready', action='store_true',
                        help='require current scan probes and also measure through a successful visible list refresh')
    parser.add_argument('--rescan-fixture', type=Path, metavar='CSV',
                        help='start with rows without a location header matching --expected-paths (implies --ready)')
    parser.add_argument('--no-memory-sampling', action='store_true',
                        help='disable timed memory sampling while retaining the pre-scan check (implies --ready)')
    parser.add_argument('--same-csv', nargs=2, metavar=('BASELINE', 'CANDIDATE'),
                        help='require byte-identical CSVs between two named builds')
    parser.add_argument('--same-records', nargs=2, metavar=('BASELINE', 'CANDIDATE'),
                        help='require identical decoded records between two named builds')
    parser.add_argument('--record-tool', type=Path, help='host CSV library-records executable (built by default)')
    parser.add_argument('--storage', action='append', nargs=3, default=[], metavar=('BUILD', 'FILENAME', 'TOOL'),
                        help='use this saved-list filename and host record tool for a candidate build')
    parser.add_argument('--storage-fixture', action='append', nargs=2, default=[], metavar=('BUILD', 'FILE'),
                        help='use this encoded equivalent of --rescan-fixture for a candidate build')
    parser.add_argument('--resume', type=Path, metavar='RUN_DIRECTORY',
                        help='reuse completed samples and the original driver in this directory')
    parser.add_argument('--repeat', type=int, default=5)
    parser.add_argument('--timeout', type=int, default=1920)
    parser.add_argument('--keep-artifacts', action='store_true',
                        help='keep each disposable guest disk after WinUAE exits')
    args = parser.parse_args()
    args.ready = args.ready or args.rescan_fixture is not None or args.no_memory_sampling
    builds = dict(args.build)
    if len(builds) != len(args.build) or args.repeat < 1 or args.timeout < 1:
        parser.error('Use distinct build names, a positive repeat count, and a positive timeout')
    for option, names in (('--same-csv', args.same_csv), ('--same-records', args.same_records)):
        if names and (len(set(names)) != 2 or not set(names) <= builds.keys()):
            parser.error(f'{option} needs two distinct build names from --build')
    candidate_storage = {}
    for name, filename, tool in args.storage:
        if name not in builds or name in candidate_storage:
            parser.error('--storage needs a distinct build name from --build')
        try:
            filename = saved_list_name(filename)
        except ValueError as error:
            parser.error(str(error))
        if filename == CSV_LIST:
            parser.error('--storage needs a filename distinct from the CSV control')
        candidate_storage[name] = (filename, Path(tool))
    if args.same_csv and any(name in candidate_storage for name in args.same_csv):
        parser.error('--same-csv compares CSV builds')
    if not args.ready and builds.keys() - candidate_storage.keys():
        # Without the probe's save signal, the driver could read the staged location header as the result.
        parser.error('CSV builds start from a saved location header and need --ready with current scan probes')
    matched_storage = bool(candidate_storage and builds.keys() - candidate_storage.keys())
    if candidate_storage and args.ready:
        if not args.expected_csv or not args.expected_csv.is_file():
            parser.error('An encoded --ready scan requires --expected-csv with the known final records')
        if matched_storage and sum(name in candidate_storage for name in (args.same_records or ())) != 1:
            parser.error('An encoded --ready comparison requires --same-records with one CSV and one encoded build')
    candidate_fixtures = {name: Path(path) for name, path in args.storage_fixture}
    if len(candidate_fixtures) != len(args.storage_fixture) or (
        candidate_fixtures.keys() != (candidate_storage.keys() if args.rescan_fixture else set())
    ):
        parser.error('A rescan needs --rescan-fixture and one --storage-fixture per candidate build')
    if not set(args.probe) <= builds.keys():
        parser.error('--probe needs a build name from --build')
    template = args.profile.read_bytes().decode('cp1252')
    render_profile(template, 'DUMMY', 'DUMMY', args.machine)
    build_cpus = {name: check_binary_cpu(path, args.machine) for name, path in builds.items()}
    if args.ready:
        for name, path in builds.items():
            if not build_cpus[name] or SCAN_READY_PROTOCOL + b'\0' not in path.read_bytes():
                parser.error(f'{name} needs a current scan probe with an identifiable CPU target')
    expected_lines = args.expected_paths.read_text(encoding='latin-1').removesuffix('\n').split('\n')
    expected = set(expected_lines)
    if not expected or len(expected) != len(expected_lines) or any(not path.startswith('BENCH:Games/') for path in expected):
        parser.error('The path manifest must describe a nonempty BENCH:Games tree')
    inputs = (args.profile, args.image, args.expected_paths, args.expected_csv, args.rescan_fixture,
              args.record_tool, args.resume, *builds.values(), *(tool for _, tool in candidate_storage.values()),
              *candidate_fixtures.values())
    with smoke.retained_runs(inputs):
        run_benchmark(args, builds, candidate_storage, candidate_fixtures, template, build_cpus, expected)


def run_benchmark(args, builds, candidate_storage, candidate_fixtures, template, build_cpus, expected):
    output = args.resume.resolve() if args.resume else smoke.new_run_directory(
        'scan-bench', keep=args.keep_artifacts)
    print(f'Benchmark artifacts: {output}', flush=True)
    csv_tool = args.record_tool or output / 'library-records'
    if not args.record_tool and not args.resume:
        build_csv_record_tool(csv_tool)
    control_fixture_digest = None
    fixture_dump = None
    fixture_records_digest = None
    if args.rescan_fixture:
        control_fixture_digest = sha256(args.rescan_fixture)
        verify_csv_framing(args.rescan_fixture, allow_blank=True)
        with args.rescan_fixture.open('rb') as fixture:
            if fixture.readline().rstrip(b'\r\n') == b'@locations':
                raise ValueError('--rescan-fixture requires a row-only CSV without a location header')
        fixture_dump = dump_records(csv_tool, args.rescan_fixture)
        verify_scan_rows(record_rows(fixture_dump), expected, start_fixture=True)
        fixture_records_digest = hashlib.sha256(fixture_dump).hexdigest()
    expected_csv_digest = None
    expected_records_digest = None
    if args.expected_csv:
        expected_csv_digest = sha256(args.expected_csv)
        verify_csv_framing(args.expected_csv)
        with args.expected_csv.open('rb') as reference:
            if reference.readline().rstrip(b'\r\n') == b'@locations':
                raise ValueError('--expected-csv requires a row-only CSV without a location header')
        reference = dump_records(csv_tool, args.expected_csv)
        verify_scan_rows(record_rows(reference), expected)
        expected_records_digest = hashlib.sha256(reference).hexdigest()
        if sha256(args.expected_csv) != expected_csv_digest:
            raise ValueError('The expected CSV changed during validation')
    image_digest = sha256(args.image)
    limits = scan_memory_limits(template, args.machine)
    preferences = PREFERENCES
    storage = {name: candidate_storage.get(name, (CSV_LIST, csv_tool)) for name in builds}
    fixtures = {name: candidate_fixtures.get(name, args.rescan_fixture) for name in builds}
    fixture_digests = {name: sha256(candidate_fixtures[name]) if name in candidate_fixtures else control_fixture_digest
                       for name in builds}
    if args.rescan_fixture and sha256(args.rescan_fixture) != control_fixture_digest:
        raise ValueError('The rescan CSV reference changed during validation')
    for name, path in candidate_fixtures.items():
        if dump_records(storage[name][1], path) != fixture_dump:
            raise ValueError(f'{name} rescan fixture does not decode to the CSV reference records')
    scripts = {name: scan_guest_scripts(len(expected) if args.ready else None,
                                       rescan=args.rescan_fixture is not None,
                                       sample_memory=not args.no_memory_sampling, filename=filename)
               for name, (filename, _) in storage.items()}
    storage_inputs = {name: dict(filename=filename, record_tool_sha256=sha256(tool),
                                 start_fixture_sha256=fixture_digests[name],
                                 guest_scripts_sha256=guest_scripts_hash(scripts[name]))
                      for name, (filename, tool) in storage.items()}
    for name in candidate_storage:
        storage_inputs[name]['preferences'] = STORAGE_PREFERENCES.splitlines()
    inputs = {
        'profile_sha256': sha256(args.profile), 'image_sha256': image_digest,
        'expected_paths_sha256': sha256(args.expected_paths), 'emulator_sha256': emulator_hash(),
        'preferences': preferences.splitlines(), 'rows': len(expected),
        'machine': machine_record(template, args.machine),
        'image_copy_verified': True, 'scan_memory_schema': 4 if args.ready else 1,
        'same_csv': args.same_csv, 'same_records': args.same_records,
        'record_tool_sha256': sha256(csv_tool), 'build_storage': storage_inputs,
    }
    if not candidate_storage:
        inputs['guest_scripts_sha256'] = guest_scripts_hash(scripts[next(iter(builds))])
    elif not args.ready:
        inputs['storage_qualification'] = 'diagnostic'
    if expected_csv_digest is not None:
        inputs.update(expected_csv_sha256=expected_csv_digest, expected_records_sha256=expected_records_digest)
    if args.rescan_fixture:
        inputs['start_fixture_records_sha256'] = fixture_records_digest
    if args.ready:
        inputs.update(workload='rescan' if args.rescan_fixture else 'initial-scan',
                      start_fixture_sha256=control_fixture_digest,
                      memory_sampling=not args.no_memory_sampling,
                      timing_start='scan-command-submission',
                      saved_list_timing_end='first-shared-access-after-successful-save',
                      list_timing_end='probe-after-successful-visible-list-refresh')
        if not candidate_storage:
            inputs['csv_timing_end'] = inputs['saved_list_timing_end']
    binaries = {name: sha256(path) for name, path in builds.items()}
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
    interrupted = report.pop('active_sample', None)
    if interrupted:
        report.setdefault('incomplete_samples', []).append(interrupted)
    reserved = {sample['artifact_directory'] for sample in
                report['samples'] + report.get('incomplete_samples', [])}
    report['status'] = 'incomplete'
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
            while destination.exists() or destination.name in reserved:
                destination = output / f'{label}-retry{retry}'
                retry += 1
            destination.mkdir()
            reserved.add(destination.name)
            report['active_sample'] = dict(build=name, repetition=repetition + 1,
                                           artifact_directory=destination.name)
            write_report(output, report)
            filename, tool = storage[name]
            sample = run_guest(args, template, driver / 'native-input', builds[name], expected,
                               destination, preferences if name not in candidate_storage else STORAGE_PREFERENCES,
                               scripts[name], fixtures[name], fixture_digests[name],
                               fixture_records_digest, expected_csv_digest,
                               expected_records_digest, limits,
                               image_digest=image_digest, filename=filename, tool=tool)
            if name in args.probe and 'phases' not in sample:
                raise RuntimeError(f'{name} did not produce the required phase timings')
            if sample['binary_sha256'] != binaries[name]:
                raise RuntimeError(f'{name} changed during the benchmark')
            if sha256(tool) != storage_inputs[name]['record_tool_sha256']:
                raise RuntimeError(f'{name} record tool changed during the benchmark')
            sample.update(build=name, repetition=repetition + 1, artifact_directory=destination.name,
                          resumed=args.resume is not None)
            report['samples'].append(sample)
            del report['active_sample']
            write_report(output, report)
            print(f'{name} sample {repetition + 1} {sample["seconds"]:.3f}s', flush=True)
    if sha256(args.image) != image_digest:
        raise RuntimeError('The source IDE image changed during the benchmark')
    check_compared_samples(report['samples'], args.same_csv, 'csv_sha256')
    check_compared_samples(report['samples'], args.same_records, 'records_sha256')
    report['summary'] = {}
    for name in builds:
        samples = [sample for sample in report['samples'] if sample['build'] == name]
        if len({sample['saved_list_sha256'] for sample in samples}) != 1:
            raise RuntimeError(f'{name} produced different saved-list bytes on the same input')
        values = [sample['seconds'] for sample in samples]
        summary = dict(median_seconds=median(values), min_seconds=min(values), max_seconds=max(values))
        if args.ready:
            ready_values = [sample['list_ready']['seconds'] for sample in samples]
            summary.update(median_list_ready_seconds=median(ready_values), min_list_ready_seconds=min(ready_values),
                           max_list_ready_seconds=max(ready_values))
            print(f'{name} median list ready {summary["median_list_ready_seconds"]:.3f}s')
        report['summary'][name] = summary
        print(f'{name} median {summary["median_seconds"]:.3f}s, range {min(values):.3f}–{max(values):.3f}s')
    report['status'] = 'complete'
    write_report(output, report)


if __name__ == '__main__':
    main()
