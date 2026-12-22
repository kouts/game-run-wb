#!/usr/bin/env python3
"""Measure guest-visible sequential throughput on a copied benchmark IDE image."""

import argparse
import json
from pathlib import Path
import shutil

import bench
import smoke


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--profile', type=Path, required=True)
    parser.add_argument('--image', type=Path, required=True)
    bench.add_machine_argument(parser)
    parser.add_argument('--timeout', type=int, default=300)
    parser.add_argument('--keep-artifacts', action='store_true',
                        help='keep the disposable guest disk after WinUAE exits')
    args = parser.parse_args()
    if args.timeout < 1:
        parser.error('--timeout must be positive')
    template = args.profile.read_bytes().decode('cp1252')
    bench.render_profile(template, 'DUMMY', 'DUMMY', args.machine)
    with smoke.retained_runs((args.profile, args.image)):
        calibrate(args, template)


def calibrate(args, template):
    image_digest = bench.sha256(args.image)
    work = smoke.new_run_directory('scan-ide-calibration', keep=args.keep_artifacts)
    print(f'Calibration artifacts: {work}', flush=True)
    shared = work / 'control'
    shared.mkdir()
    disk = work / 'guest.hdf'
    with bench.disposable_disk(disk, args.keep_artifacts) as guest:
        shutil.copyfile(args.image, disk)
        data = work / 'throughput.bin'
        with data.open('wb') as stream:
            block = bytes(range(256)) * 128
            for _ in range(512):
                stream.write(block)
        smoke.disk_tool(disk, 'open', 'part=1', '+', 'write', str(data), 'throughput.bin')
        data.unlink()
        bench.install_startup(disk, work / 'startup-sequence')
        smoke.build_probe(shared, 'disk-calibration')
        (shared / 'run').write_text(
            'FailAt 21\nVersion FULL >LauncherTest:versions.txt\n'
            'Version scsi.device FULL >>LauncherTest:versions.txt\n'
            'Info >LauncherTest:volumes.txt\n'
            'LauncherTest:disk-calibration >LauncherTest:calibration.txt\n'
            'IF WARN\n  Echo FAIL >LauncherTest:result.txt\n'
            'ELSE\n  Echo PASS >LauncherTest:result.txt\nEndIF\n', encoding='ascii')
        if smoke.winuae_is_running():
            raise RuntimeError('Another process owns WinUAE')
        bench.boot_guest(template, disk, shared, work / 'calibration.uae', args.timeout, guest=guest,
                         machine=args.machine)
    bench.verify_volumes(shared)
    if bench.sha256(args.image) != image_digest:
        raise RuntimeError('The source IDE image changed during calibration')
    records = {words[0]: list(map(int, words[1:])) for words in
               (line.split() for line in (shared / 'calibration.txt').read_text().splitlines())}
    frequency, = records['frequency']
    ticks, checksum = records['cpu']
    report = dict(profile_sha256=bench.sha256(args.profile), image_sha256=image_digest,
                  emulator_sha256=bench.emulator_hash(), frequency=frequency,
                  cpu_ticks=ticks, cpu_checksum=checksum, machine=bench.machine_record(template, args.machine),
                  versions=(shared / 'versions.txt').read_text(encoding='latin-1').strip())
    print(f'CPU loop {ticks / frequency:.3f}s (checksum {checksum})')
    for direction in ('read', 'write'):
        size, ticks, checksum = records[direction]
        mib_per_second = size * frequency / (ticks * 1024 ** 2)
        report[direction] = dict(bytes=size, ticks=ticks, checksum=checksum, mib_per_second=mib_per_second)
        print(f'{direction}: {mib_per_second:.3f} MiB/s ({size} bytes, {ticks} ticks, checksum {checksum})')
    (work / 'calibration.json').write_text(json.dumps(report, indent=2) + '\n', encoding='ascii')


if __name__ == '__main__':
    main()
