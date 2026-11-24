# Contributing to iGame 68K

Keep iGame 68K compatible with existing game lists, repositories, genres,
and preferences. For UI changes, describe the behavior you tested and the
AmigaOS version you used. Include a small synthetic fixture when it helps
reproduce a problem. Keep ROMs, system disks, personal libraries, and
guest logs local.

## Build and test

Use Git, Make, a C99 compiler, and Python 3.9 or later in a Unix-like build
environment. The Amiga build uses a running Docker engine and the VBCC image
pinned in [`config/vbcc-image`](config/vbcc-image).

The bundled guide, icon, preview, and default genres live in `assets/`.
Translation sources live in `assets/catalogs/`. Build and development
commands live in `scripts/`.

| Command              | Purpose                                                                                                      |
| -------------------- | ------------------------------------------------------------------------------------------------------------ |
| `make doctor`        | Check host prerequisites.                                                                                    |
| `make test`          | Run the C and Python host tests. The first run fetches a checksum-verified Unity archive into `build/host/`. |
| `make test-sanitize` | Run the host suites with Clang AddressSanitizer and UndefinedBehaviorSanitizer enabled for C.                |
| `make lint`          | Check C functions and catalog references locally. Requires Cppcheck and Docker.                              |
| `make compdb`        | Generate `build/compile_commands.json` from the host test recipes.                                           |
| `make build`         | Build `build/iGame` for 68020 and `build/iGame.000` for 68000.                                               |
| `make package`       | Build the distributable `build/iGame-68K.lha`.                                                               |

Cppcheck diagnostics from `make lint` are advisory. Unused catalog messages
fail the check. To select another executable, run
`make lint CPPCHECK=/path/to/cppcheck`.

For clangd, use `make compdb COMPDB_SCOPE=native` to index every `src/*.c`
with the pinned AmigaOS 3.2 NDK and generated catalog header. This mode
requires Docker and retains the host test entries. VBCC builds the Amiga
executables.

Run `./scripts/build-workbench-test-drawer.sh` to stage both executables,
the Workbench icon, the default preview, and the LhA in `tmp/` for a manual
guest check.

## WinUAE tests

Run the core suite from WSL on an interactive Windows desktop, with Windows
interop enabled, WinUAE installed, and Docker reachable from WSL. Alongside
the host tools above, you need an [amitools](https://github.com/cnvogelg/amitools)
checkout with `bin/xdftool`.

If the pinned compiler image is missing, pull it from the repository root.

```sh
docker pull "$(cat config/vbcc-image)"
```

Set these paths in WSL. Use an absolute test directory that Windows can
access and whose path has no spaces.

```sh
export IGAME_WINUAE_BASE="$PWD/tmp/winuae"
export IGAME_WINUAE_EXE='C:\path\to\WinUAE\winuae64.exe'
export IGAME_AMITOOLS_DIR=/path/to/amitools
```

- Save `baseline.uae` in the test directory. Use a PAL A1200 profile with a
  68020 and a licensed, Windows-accessible Kickstart ROM matching the guest
  OS. Mount a single plain hardfile as `DH0:` on the UAE controller. The
  profile needs one `use_gui=`, `hardfile2=`, and `uaehf0=` entry each.
  Leave other disks and shared folders unmounted.
- Use vanilla AmigaOS 3.2.2.1 for the core suite. Save the cleanly shut down
  disk as `baseline.hdf` in the test directory. In `S:Startup-Sequence`,
  keep exactly one unindented `LoadWB` line, with a line feed before and
  after it.
- Use English Workbench, Topaz 8 as the screen font, and the standard
  palette and layout. Choose a screen mode with room for the 567 × 358
  initial window, such as PAL High Res Laced at 640 × 512.

Close other WinUAE sessions before running the core suite. The runner stages
the bundled fixtures on `IGAMETEST:` and changes the startup sequence on a
copy of the hardfile.

```sh
make doctor DOCTOR_SCOPE=guest
make smoke
python3 tests/winuae/smoke.py --help
```

Guest checks write `result.json` and `shared/probe.log` under the artifact
directory printed by the runner. Use `--keep-artifacts` to retain the guest
disk and staged build for diagnosis.

### Native behavior checks

The search suite runs live and Enter-only search in one guest boot. It
restarts iGame with fresh data for each case and keeps named results.

```sh
make smoke SMOKE_ARGS='--native --workflow search-suite'
```

Use `--native --workflow` with `enter-search`, `live-search`, `genre`,
`chipset`, or `hidden-view` to run one scenario and check its expected
rows. The native `game-edit` workflow saves and reopens the edited list.

### Previous data and packages

The native import check opens and preserves the
[v2.6.1 fixtures](tests/winuae/fixtures/legacy-v2.6.1/PROVENANCE) stored in Git.

```sh
make smoke SMOKE_ARGS='--native --workflow legacy-import'
```

To test an exact release archive for Workbench startup and import, supply
Amiga LhA as described in the next section.

```sh
make package
make smoke SMOKE_ARGS='--native --packaged --workbench-start --archive build/iGame-68K.lha'
make smoke SMOKE_ARGS='--native --workflow legacy-import --packaged --archive build/iGame-68K.lha'
```

### Packaged and MUI checks

Keep optional guest tools under `$IGAME_WINUAE_BASE/guest-tools` or set
`IGAME_GUEST_TOOLS` to another Windows-accessible directory whose path has
no spaces. Put Amiga LhA at `C/LhA` under that directory for packaged checks.
Cache optional historical archives in a shared ignored directory and use
the published SHA-256 for each version. Reuse the file with `--archive`.

For the MUI v2.6.1 upgrade test, supply `MUI/Libs/muimaster.library` and
`MUI/Libs/mui/` under the guest tools directory. Clone the v2.6.1 tag from
the original iGame repository and set `IGAME_MUI_REFERENCE` to the clone.

```sh
reference="$IGAME_WINUAE_BASE/references/iGame-v2.6.1"
if [ ! -d "$reference/.git" ]; then
  mkdir -p "$(dirname "$reference")"
  git clone --branch v2.6.1 --single-branch https://github.com/MrZammler/iGame.git "$reference"
fi
git -C "$reference" cat-file -e '08454715cfca2df480677f739639b2158c2ea8a5^{commit}' &&
  IGAME_MUI_REFERENCE="$reference" make smoke SMOKE_ARGS='--previous-release --packaged --archive build/iGame-68K.lha'
```

The v2.6.1 clone above supplies the upgrade check. Paired and standalone
MUI checks use the maintainer's reference checkout with the ReAction
port's `reaction-port` history. The pins are listed in
[scenarios.py](tests/winuae/scenarios.py). The reference defaults to
`../iGame`. Set `IGAME_MUI_REFERENCE` if it lives elsewhere. Run
`make doctor DOCTOR_SCOPE=mui` with the full reference checkout to
check the guest setup and all three pins.
Use `--compare` for a paired check or append `--check-mui-reopen` to the
native `game-edit` workflow to check that old iGame reads the edited list.

### Run storage and the manual demo

Preview removable smoke runs and the disk space they occupy with
`python3 tests/winuae/smoke.py prune --days 0`. Append `--delete` to
remove the listed runs after closing WinUAE. Add `--include-kept` to list
runs explicitly kept for debugging.

With a calibrated real-game IDE profile, disk, and matching 203-row
CSV, start a disposable demo from the checkout root.

```sh
make build
python3 tests/winuae/demo.py \
  --profile /path/to/bench.uae \
  --image /path/to/real-203.hdf \
  --fixture /path/to/real-203-gameslist.csv \
  --binary build/iGame
```

The demo prints the captured window path and leaves WinUAE open. Close
WinUAE to remove the writable copy. Supply `--whdload /path/to/WHDLoad`
to stage a guest launcher for playing games.

## Scan benchmarks

Run the host scan fixtures at 200, 1,000 and 5,000 entries with
`python3 scripts/host-tests.py scan-scale`. The command reports comparison
counts and checks the saved CSVs against their baseline SHA-256 values.

For guest timings, use a private whole-disk RDB image with a bootable Workbench
partition first and a `BENCH:` partition containing `Games` second. Install MUI
and its required classes on the boot partition when comparing the original
iGame. Prepare a PAL 68020 A1200 profile with cycle-exact timing, JIT off,
onboard IDE unit 0 and enough Fast RAM for the fixture. In both `hardfile2`
and `uaehf0`, replace the image path with `@DISK@`. Use `@CONTROL@` in both
`filesystem2` and `uaehf1` for the `IGAMETEST:` control directory. Set
`use_gui=no`. Keep the ROM, profile and disk images outside Git.

```sh
python3 tests/winuae/bench.py --profile bench.uae --image library.hdf \
  --expected-paths expected-slaves.txt \
  --build baseline=/path/to/baseline/iGame \
  --build candidate=/path/to/candidate/iGame \
  --build upstream=/path/to/iGame-v2.6.1/iGame \
  --same-csv baseline candidate
```

The expected-paths file lists one `BENCH:Games/...` guest path per line.
The runner uses fresh image copies, an empty saved list, and identical scan
preferences. Each sample measures the time from the scan shortcut to the
first readable, complete CSV. It checks the CSV against the paths and
records timing and memory in the printed directory's `report.json`. The
default is five samples per build. Use the original release executable for
the upstream arm. Its default executable targets the 68000.
To recover an interrupted series, rerun the command with
`--resume RUN_DIRECTORY`. The runner checks the input hashes and reuses the
original driver and completed samples. A retry starts from a fresh copy.

Measure sequential reads and writes on a separate image copy, or build
an iGame 68K phase probe from an isolated source copy.

```sh
python3 tests/winuae/calibrate_disk.py --profile bench.uae --image library.hdf
python3 tests/winuae/build_scan_probe.py /path/to/probe/iGame
```

Build again with `--timer-only` to estimate detailed probe overhead. Run
the probes separately from the release binaries and add `--probe BUILD`
to require phase records for each probe build. Detailed probes report
directory calls individually. Add `--use-metadata` to include the default
`igame.data` lookup and parsing. WinUAE timings describe the saved profile
and host. Hardware timing needs a physical A1200 run with the same workload.

### Released-build comparison

This WinUAE comparison uses the shipped 68000 executables from
[iGame 68K v1.2.1](https://github.com/kouts/igame-68k/releases/tag/v1.2.1),
[iGame v2.6.1](https://github.com/MrZammler/iGame/releases/tag/v2.6.1), and
[iGame v2.1b3](https://github.com/MrZammler/iGame/releases/tag/v2.1b3).
All three ran on fresh copies of the same 203-game IDE disk in WinUAE
6.1.0.0, using a cycle-exact PAL A1200 with a 68020, 8 MiB of Fast RAM,
and AmigaOS 3.2.2.1. Each run started with an empty list, with metadata
lookup, smart spacing, and screenshot previews turned off.

Each sample times the scan shortcut to the first readable, complete CSV.
The check requires all 203 distinct slave paths, a final newline, and
the same bytes at the timing marker and after quit. For v2.1b3, the
comparison reads the path from its eight-field CSV and checks filenames
case-insensitively, as AmigaDOS does.

| Release | Run 1 | Run 2 | Run 3 | Median |
| --- | ---: | ---: | ---: | ---: |
| iGame 68K v1.2.1 | 6.826 s | 6.957 s | 6.805 s | 6.826 s |
| Original iGame v2.6.1 | 17.849 s | 17.982 s | 18.058 s | 17.982 s |
| Original iGame v2.1b3 | 29.259 s | 29.109 s | 29.364 s | 29.259 s |

### Earlier WinUAE measurements

For the [3,000-game scan comparison](https://github.com/kouts/igame-68k/pull/1),
each build used the same fixture on a cycle-exact A1200 profile with
calibrated IDE throughput. Metadata lookup and smart spacing were off.
All three builds produced byte-identical lists. The iGame 68K builds
targeted 68020, and the original iGame release targeted 68000.

| Build | Median from scan shortcut to complete CSV |
| --- | ---: |
| Original iGame v2.6.1 (68000) | 278.014 s |
| iGame 68K before scan optimization (68020) | 164.001 s |
| iGame 68K after scan optimization (68020) | 38.242 s |

Paired runs measured changes to [list previews and CSV I/O](https://github.com/kouts/igame-68k/pull/1)
and [startup time](https://github.com/kouts/igame-68k/pull/5). Each pair
used the same WinUAE profile.

| Work measured | Before | After |
| --- | ---: | ---: |
| Default-preview work during six live-search refreshes | 14.4 s | 0.12 s |
| Load the CSV at startup | 9.05 s | 7.45 s |
| Save the CSV | 2.24 s | 1.62 s |
| Open a usable 3,000-game list | 24.6 s | 17.6 s |

The [native game record](https://github.com/kouts/igame-68k/pull/1) also
shrank from 664 to 596 bytes on both CPU builds, preserving the CSV format.

## Commits and releases

Use [Conventional Commits](https://www.conventionalcommits.org/en/v1.0.0/).
Use `feat:` for new features and `fix:` for bug fixes. Include a
`BREAKING CHANGE:` footer so the release analyzer can detect breaking changes.

Release numbers follow [Semantic Versioning](https://semver.org/)
(`MAJOR.MINOR.PATCH`). The compatibility contract includes supported
AmigaOS versions, documented launch behavior, and saved game lists,
repositories, genres, and preferences.

- Increment `MAJOR` for changes that break compatibility.
- Increment `MINOR` for compatible features or deprecations.
- Increment `PATCH` for compatible bug fixes.

On pushes to `main`, the [release workflow](.github/workflows/release.yml)
runs the host tests and uses Semantic Release to decide whether to publish. For
a release, it sets the version in [`src/version.h`](src/version.h), runs
`make package`, commits the header, tags that commit as `vMAJOR.MINOR.PATCH`,
and publishes release notes and `iGame-68K.lha` on GitHub. Run WinUAE checks
locally before merging release-ready changes. After publication, download
the release's LhA, run the packaged Workbench check from
[Previous data and packages](#previous-data-and-packages) with that file as
`--archive`, and record its SHA-256. Treat published versions as
immutable.

If publication fails after the tag is pushed, finish the GitHub Release for
that tag with an LhA built from its tagged source. If the original CI
build log shows `-DRELEASE_DATE`, use that date with
`make package RELEASE_DATE=YYYY-MM-DD`. Verify the resulting archive
in WinUAE before uploading it. Semantic Release treats the existing tag
as already released on subsequent runs.
