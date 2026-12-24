# Contributing to GameRunWB

GameRunWB 1.0.0 is the first public release and the compatibility baseline.
Preserve compatibility with released game lists, scan locations, genres, and
preferences. When you change the interface, say what you tested and on which
AmigaOS version. A small synthetic fixture is welcome when it helps
reproduce a problem. ROMs, system disks, personal libraries, and guest logs
stay on your own machine.

## Build and test

You need Git, Make, a C99 compiler, and Python 3.9 or later in a Unix-like
build environment. The Amiga build runs the GCC image pinned in
[`config/gcc-image`](config/gcc-image) on a running Docker engine. The build
also needs the pinned [VBCC image](config/vbcc-image). The GCC image has no
host C compiler, so the build wrapper uses the host compiler in the VBCC
image to build a GCC extension against the cross compiler's own headers.
The assembler can then shorten direct calls and jumps when the target is in
range. The wrapper caches the extension under `build/gcc-plugins/`. The
WinUAE helper programs are built with VBCC from the same image so they also
run on a 68000.

The guide, Workbench icon, and default genres are in `assets/`.
Build and development scripts are in `scripts/`. For translation sources
and the catalog build workflow, see the
[catalog notes](assets/catalogs/independent/README.md).

| Command              | Purpose                                                                                                      |
| -------------------- | ------------------------------------------------------------------------------------------------------------ |
| `make doctor`        | Check host prerequisites. Add `DOCTOR_SCOPE=guest` to check the WinUAE setup too.                            |
| `make test`          | Run the C and Python host tests. The first run fetches a checksum-verified Unity archive into `build/host/`. |
| `make test-sanitize` | Run the host suites with Clang AddressSanitizer and UndefinedBehaviorSanitizer enabled for C.                |
| `make lint`          | Check C functions and catalog references locally. Requires Cppcheck and Docker.                              |
| `make compdb`        | Generate `build/compile_commands.json` from the host test recipes.                                           |
| `make build`         | Build `build/GameRunWB` for 68020 and `build/GameRunWB.000` for 68000.                                       |
| `make package`       | Build the distributable `build/GameRunWB.lha`.                                                               |

Cppcheck diagnostics from `make lint` are advisory, but unused catalog
messages fail the check. To use a different Cppcheck, run
`make lint CPPCHECK=/path/to/cppcheck`.

For clangd, `make compdb COMPDB_SCOPE=native` indexes every `src/*.c` against
the pinned AmigaOS 3.2 NDK and the generated catalog header. It needs Docker
and keeps the host test entries. The Amiga executables are built with GCC.

The default GCC flags include extra size optimizations for 68000 during
compilation and LTO linking. An explicit `NATIVE_CFLAGS` replaces the defaults
for both CPUs. When comparing executable sizes, use the same `RELEASE_DATE`
and `SOURCE_REVISION` and measure both members of the resulting LhA.

The launcher requests a 32 KiB stack through `runWithStack`. When the process
stack is smaller, it allocates a temporary stack and uses Exec `StackSwap`
to run the launcher and restore the caller's stack. The product stack size
is set by `LAUNCHER_STACK_SIZE` in [native_main.c](src/native_main.c).
Earlier libnix startup code used `__stack`.

The release uses buffered AmigaDOS file handles through
[file_stream.c](src/file_stream.c). Host tests implement the same interface
with stdio. Smoke and timing probes that use stdio to record observations
add its header to the staged sources through `ensure_observer_stdio`.

For a manual check in a guest, `./scripts/build-workbench-test-drawer.sh`
stages both executables, their Workbench icons, the LhA archive, and its
manifest in `tmp/`. Extract the LhA in the guest when checking the guide,
default genres, or catalogs.

### Testing strategy

Write regression checks at the lowest layer that can reproduce the
behavior. A change to product logic should carry the relevant host
coverage in the same change. Reuse the existing suites and fixtures.

| Layer                              | Coverage and cadence                                                                                                                                                                                                                                                                                                                                                                                                                     |
| ---------------------------------- | ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Host unit tests                    | Exercise rules for choices, filtering, strings, settings and catalog validation. Run the affected suite while editing. For example, `python3 scripts/host-tests.py session-choices` covers choice values, order and selection.                                                                                                                                                                                                           |
| Host integration and harness tests | Check codec round trips, repository scanning, saved-data recovery, fault injection, and WinUAE fixture staging. Run `make test` before the first guest check on a changed candidate. Pull request CI also runs it. Run `make test-sanitize` at implementation milestones and `python3 scripts/host-tests.py scan-scale` when record layout, storage or scanning changes. The Python staging tests under `tests/winuae/` run on the host. |
| Native build and package           | Compile both CPU targets with pinned GCC. Check release members and catalog encodings on the host before using a guest boot to test the installed package.                                                                                                                                                                                                                                                                              |
| WinUAE end-to-end tests            | Use one targeted full-speed canary during implementation when a change needs native input, rendering, Workbench, ASL, WHDLoad, or save and reopen through the UI. Run the affected A600 and A1200 workflows on the integrated candidate. Use one representative translated locale plus English fallback. Render each translation selected for shipping in its intended Workbench locale.                                                 |
| Calibrated WinUAE benchmarks       | Measure performance on pinned profiles after functional qualification. Use calibrated boots for timing-sensitive reproductions.                                                                                                                                                                                                                                                                                                          |

The catalog-builder tests that invoke FlexCat require the tool from the
pinned GCC image or a local installation.

Keep one WinUAE guest active at a time. Group compatible cases in a single
boot when each gets fresh app state and an independent result. Keep the
first failure artifacts and record the failed step, profile, app and fixture
identity before retrying. Wait for observable readiness and state changes
in guest input checks. Preserve the expected result when fixing a fixture.
Rerun changed paths and keep passing evidence for cases whose inputs and
assertions still apply.

## WinUAE tests

The core suite runs from WSL on an interactive Windows desktop. It needs
Windows interop enabled, WinUAE installed, and Docker reachable from WSL. On
top of the host tools above, you need an
[amitools](https://github.com/cnvogelg/amitools) checkout with
`bin/xdftool`.

If a pinned compiler image is missing, pull it from the repository root.

```sh
docker pull "$(cat config/gcc-image)"
docker pull "$(cat config/vbcc-image)"
```

Set these paths in WSL. The test directory must be an absolute path that
Windows can reach, with no spaces in it.

```sh
export WINUAE_BASE="$PWD/tmp/winuae"
export WINUAE_EXE='C:\path\to\WinUAE\winuae64.exe'
export AMITOOLS_DIR=/path/to/amitools
```

- Save `baseline.uae` in the test directory. Use a PAL A1200 profile with a
  68020 and a licensed, Windows-accessible Kickstart ROM that matches the
  guest OS. Mount a single plain hardfile as `DH0:` on the UAE controller.
  The profile needs exactly one `use_gui=`, one `hardfile2=`, and one
  `uaehf0=` entry. Leave other disks and shared folders unmounted.
- Install vanilla AmigaOS 3.2.2.1 for the core suite. The supported minimum
  for GameRunWB is AmigaOS 3.2.2. Shut down the test guest cleanly and save
  its disk as `baseline.hdf` in the test directory.
  `S:Startup-Sequence` must contain exactly one unindented `LoadWB` line, with
  a line feed before and after it.
- Use English Workbench, Topaz 8 as the screen font, and the standard
  palette and layout. Pick a screen mode with room for the 567 × 358
  initial window, such as PAL High Res Laced at 640 × 512.

Close any other WinUAE sessions first. The runner stages the bundled
fixtures on `LauncherTest:` and edits the startup sequence on a copy of
the hardfile.

```sh
make doctor DOCTOR_SCOPE=guest
make guest-test
```

`make guest-test` runs the quick set, which takes under three minutes. Run it
while you work on native code. Before a release, run the full set against the
release archive. It also needs the packaged and real-game fixtures below and a
68000 baseline in `$WINUAE_BASE/fast-a600`, or in the directory you give with
`--a600-baseline`.

```sh
make package
make guest-test CASES=full SUITE_ARGS='--archive build/GameRunWB.lha'
make guest-test CASES='settings repositories'
python3 tests/winuae/suite.py --help
```

The set continues after a failure and ends with one table, saved as
`summary.txt` next to the log of each case. It keeps the artifacts of failed
runs. Add every new guest check to `tests/winuae/suite.py`.

Each native check has its own boot. Workbench starts in WinUAE's warp mode, and
the driver returns the emulator to normal speed before the check begins.

To run one check with other options, use `make smoke`.

```sh
python3 tests/winuae/smoke.py --help
```

Each guest check writes `result.json` and `shared/probe.log` under the
artifact directory the runner prints. Add `--keep-artifacts` to keep the
guest disk and staged build for diagnosis.

### Native behavior checks

The search suite runs live and Enter-only search in one guest boot. It
restarts GameRunWB with fresh data for each case and keeps the results
under their case names.

```sh
make smoke SMOKE_ARGS='--native --workflow search-suite'
```

To run one scenario and check its expected rows, pass `--native --workflow`
with `enter-search`, `live-search`, `genre`, `chipset`, or `hidden-view`. The
native `game-edit` workflow saves the edited list and opens it again.

To check scanning against real games, extract 200 WHDLoad archives that you
own into `$WINUAE_BASE/whdload-fixtures/games-200`, one drawer
per archive, with 203 `.slave` files outside their data drawers. The runner
copies 100 drawers into each of two repositories and checks every saved
slave path.

```sh
make smoke SMOKE_ARGS='--native --workflow real-repositories'
```

### Packaged checks

Optional guest tools go in `$WINUAE_BASE/guest-tools`, or in
another Windows-accessible directory without spaces named by
`WINUAE_GUEST_TOOLS`. The packaged checks need Amiga LhA at `C/LhA`
under that directory.

Pass the exact release archive with `--archive`. `--workbench-start` opens
GameRunWB from the shipped icon on the AmigaOS 3.2.2.1 baseline and checks
Help and Quit.

```sh
make package
make smoke SMOKE_ARGS='--native --packaged --workbench-start --archive build/GameRunWB.lha'
```

### Run storage and the manual demo

Smoke, UI and scan benchmarks, and IDE calibration share run retention.
Each test base keeps outputs for up to seven days, with up to five ordinary
runs and five debug copies per run type. The UI benchmark keeps up to 20
ordinary outputs for multi-run comparisons. The runner prunes before and
after each invocation with WinUAE closed and protects inputs used by the
invocation, including scan benchmark directories supplied with `--resume`.
Use `--keep-artifacts` for short-term debugging and copy the reports, logs,
or screenshots needed long term to `tmp/evidence/`.

`python3 tests/winuae/smoke.py prune --days 0` lists managed WinUAE output
and its size. Add `--include-kept --delete` to clear all managed output,
including debug copies, once WinUAE is closed. Baselines, fixtures, and
unmarked folders are preserved.

With a calibrated real-game IDE profile, its disk, and the matching
203-row CSV, start a disposable demo from the checkout root.

```sh
make build
python3 tests/winuae/demo.py \
  --profile /path/to/bench.uae \
  --image /path/to/real-203.hdf \
  --fixture /path/to/real-203-games_data.csv \
  --binary build/GameRunWB
```

The demo prints the path of the captured window and leaves WinUAE open.
Closing WinUAE removes the writable copy. Add `--whdload /path/to/WHDLoad`
to stage WHDLoad in the guest so the games can be played.

## Saved library and backup formats

GameRunWB stores its library in `games_data.snapshot`. The binary header is
the seven ASCII bytes `GRWBLIB` and version byte 3. The scan locations and
the game records follow as two sections of frames. A frame is a big-endian
unsigned 16-bit payload length followed by the payload, and a zero length
ends the section. Text is stored as its original bytes followed by NUL. CR
and LF are excluded.

A location payload is the entered path and the last resolved path. Each path
holds up to 255 bytes. An empty resolved path indicates unresolved coverage.
An empty entered path is invalid.

A record payload starts with a big-endian unsigned 16-bit title rank and a
16-bit presence mask. The present fields follow in bit order, which is also
the column order of a backup. Bits 0–3 are edited title, genre, publisher and
developer, bits 4–5 year and players, bits 6–8 chipset, discovered title and
installed path. Bits 9–14 are instance, membership, Favourite, Hidden, play
count and recent rank. Bit 15 is the intentional clear mask. The numbers and
the mask are signed 32-bit big-endian values. An absent field is zero or
empty, and an absent genre is `Unknown`. Records retain library order.

The title rank is the low 16 bits of the record's position when the library
was last put in title order. It is only a hint that lets the opening sort
confirm an order instead of finding it. Any value loads, and the list has
the same order.

An invalid record within an intact, bounded frame is skipped and
protects the library against writes. Oversized or incomplete frames,
missing terminators and trailing bytes fail the load.

The `.games_data.snapshot-save` drawer holds the write lock,
`next.snapshot` and `previous.snapshot` during replacement. Promotion
publishes locations and records together. Startup restores the previous
snapshot if promotion stopped with the active file missing.

A game data backup from **Library > Back Up Game Data...** starts with
`GameRunWB game data 1` followed by LF. One CSV row per active game follows,
including hidden games. The 16 semicolon-separated fields are edited title,
genre, publisher, developer, year, players, chipset, discovered title,
installed path, instance, membership, favourite, Hidden, play count, recent
rank and intentional clear mask. An empty edited title uses the discovered
title. Membership `0` means scanned and `-1` means standalone. Removed games
are omitted. Mask bits 0 through 6 represent Title, Genre, Publisher,
Developer, Year, Players and Chipset.

Quote every text field and double literal quotes inside it. A semicolon inside
a quoted field is literal. NUL, CR and LF are excluded from field values.
Numbers use canonical signed decimal. Writers end each row with LF and omit
the final semicolon. Backup files omit the locations section.

**Library > Restore Game Data...** reads a backup only when it starts with
that exact line, has no blank lines and every row re-encodes to the same
bytes, so a backup that fails to parse or read changes nothing. A row matches
a game of the same type at the same path,
ignoring case. A remaining scanned row matches by installation only when exactly
one unmatched game shares it. Restore fills only empty fields and the title
override, turns on Favourite and Hidden, keeps the higher play count and
publishes all changes through one library save.

Guest benchmark and smoke tools accept readable CSV fixtures and encode
them before launch. Fixture CSV starts with `GameRunWB library 1` followed
by LF, one `P` line and one `D` line per location, then an `@` line
and game rows in the backup field order. Path values begin immediately
after their tag and continue through the LF.

## Scan benchmarks

`python3 scripts/host-tests.py scan-scale` runs the host scan fixtures at
200, 1,000 and 5,000 entries. It reports comparison counts and checks the
saved CSVs against their baseline SHA-256 values.

Guest timings need a private whole-disk RDB image. The first partition is a
bootable Workbench, and the second is `BENCH:` with a `Games` drawer.
Prepare a PAL profile for the selected machine with cycle-exact timing, JIT
off, onboard IDE unit 0, and a Kickstart ROM for that model. The scan, UI and
disk calibration runners take `--machine`.

| `--machine`              | Required hardware                                          | Binary          |
| ------------------------ | ---------------------------------------------------------- | --------------- |
| `a1200-68020` (default)  | A1200 68020, `cpu_multiplier=4`, enough Fast RAM           | `GameRunWB`     |
| `a600-68000`             | A600 ECS 68000, `cpu_multiplier=2`, 2 MiB Chip, 4 MiB Fast | `GameRunWB.000` |
| `a600-68000-constrained` | A600 ECS 68000, `cpu_multiplier=2`, 1 MiB Chip, no Fast    | `GameRunWB.000` |

An A600 profile must also set `cpu_compatible=true`,
`blitter_cycle_exact=true`, `immediate_blits=false`, `chipset=ecs`,
`chipset_compatible=A600`, `ide=a600/a1200`, `bogomem_size=0`,
`chipmem_size=4` (2 MiB) or `2` (1 MiB), and `fastmem_size=4` or `0`. The
runners reject linked profiles and CPU speed overrides. On an A600 they also
reject CPU boards and other memory expansions. The guest checks free memory
bounds and whether Fast RAM is present. Reports record the machine, profile
settings, and the CPU target when the runner can identify it in a binary.
The runner rejects a recognized 68020 build on an A600. Boot and calibrate a
disk copy before relying on its timings or choosing a library size.

Replace the image path with `@DISK@` in both `hardfile2` and `uaehf0`, and
use `@CONTROL@` in both `filesystem2` and `uaehf1` for the `LauncherTest:`
control directory. Set `use_gui=no`. The ROM, profile, and disk images stay
outside Git.

```sh
python3 tests/winuae/bench.py --profile bench.uae --image library.hdf \
  --expected-paths expected-slaves.txt \
  --build baseline=/path/to/baseline-scan-probe \
  --build candidate=/path/to/candidate-scan-probe \
  --same-records baseline candidate
```

The expected-paths file lists one `BENCH:Games/...` guest path per line.
Each sample starts with the same scan preferences and a fresh copy of the
IDE image verified against the recorded digest before staging. The runner
stages `BENCH:Games` as the only scan location in `games_data.snapshot` and checks
that the saved snapshot records that location as resolved. The example pairs
two instrumented builds. The runner measures an
empty-start scan from shortcut submission to first shared access to the
saved CSV. It checks the complete path set and records observed memory
lows through that checkpoint. Each build gets five samples by default.

Each build must be a current scan probe, because the staged location
header makes the saved list readable before the scan saves. The runner also
measures the native list refresh. The driver focuses GameRunWB and waits for its event loop to
acknowledge an active window, a clear requester, and an enabled scan menu.
It submits Right-Amiga+R once. The probe must acknowledge the native menu
dispatch within five guest seconds. The app publishes save commitment after
the save succeeds and before list refresh. Only then does the driver poll
for first shared access after successful save. The driver retains that lock
and observes list readiness before copying the CSV or asking the app to
export the attached path/title pairs with empty selection. The runner checks
that capture against the expected displayed rows in title order.

Use `--rescan-fixture CSV` to stage an existing visible library on the boot
partition and time first shared access after the rescan. Supply a complete
snapshot with an empty location section and rows that match the expected
path set. The harness stages its own resolved location. Rescan uses
OFS/FFS file identity to record whether the rescan
replaced the starting CSV. Pass `--expected-csv CSV` in either workload to
compare each capture with a complete snapshot with an empty location section.
The runner compares decoded records and checks that the saved row bytes
match the reference. Choose a reference produced with the same preferences
and starting data.

Build the host record tool with
`python3 scripts/host-tests.py build-record-tool --output build/library-records`.
Add `--record-tool build/library-records --same-records baseline candidate`
to compare all normalized fields in stored order. The tool also accepts
`dump INPUT` and `encode INPUT OUTPUT` for fixture checks. Keep `--same-csv`
when both arms must produce identical CSV bytes.

For a paired scan, pass `--same-records baseline candidate` to the
benchmark to compare all decoded rows. On unchanged rescans it also records
whether the saved file was replaced.

When an assign resolves to a different drawer and the scan fails, its
committed drawer continues to cover games. A separately saved root that
was removed stops covering rows even if it matches the proposed target.
Rows verified by another saved location stay active.

Extended memory sampling begins before shortcut submission and continues
during the wait for native dispatch. The report includes the sample count
and each checkpoint's E-clock, signed offset from its timing marker, free
Chip and Fast bytes, and largest free blocks. Each offset is bounded to one
guest second. The timing metric uses the app's list-ready timestamp.
Use `--no-memory-sampling` to repeat the same workload with only the
pre-scan free-memory check. Compare the two arms
on the same CPU and image to estimate sampling overhead.

```sh
python3 tests/winuae/bench.py --profile a600.uae --machine a600-68000 \
  --image real-203.hdf --expected-paths expected-203.txt \
  --expected-csv known-good-203.csv --build baseline=/path/to/scan-probe \
  --repeat 1
```

For a rescan add `--rescan-fixture known-good-203.csv`. Both modes retain
`scan.log`, `scan-phases.txt`, `scan-rows.bin`, `at-marker.csv`, and
`saved.csv` in each sample's control directory. Use a one-sample run
on each machine to check native behavior before collecting timing series.

To pick up an interrupted series, rerun the command from the same runner
revision with `--resume RUN_DIRECTORY`. The runner checks the input hashes
and reuses the original driver and the completed samples. A retry uses
a fresh image copy in its own artifact directory.

To measure sequential reads and writes, use a separate image copy. To see
where scan time goes, build a GameRunWB phase probe from an isolated source
copy.

```sh
python3 tests/winuae/calibrate_disk.py --profile a600.uae --image library.hdf \
  --machine a600-68000 --timeout 600
python3 tests/winuae/build_scan_probe.py --cpu 68000 --source-rev REV /path/to/scan-probe
```

Build the probe again with `--timer-only` to estimate the overhead of the
detailed probe. Run probes apart from the release binaries. The runner
requires phase records from every build. Detailed probes report directory
calls one by one.
WinUAE timings describe the saved profile and the host they ran on.
Hardware figures need the same workload on the same physical machine.

For a UI startup measurement, pass `--startup-empty` or `--startup-csv CSV`
to `tests/winuae/ui_bench.py`. Supply a complete snapshot with up to 3,000
visible, nondeleted rows. The runner verifies the attached rows and compares
the staged snapshot byte for byte after exit, including when it has zero
visible rows.
For browse measurements with `--startup-launch-library` or `--rows`, the
runner stages per-game screenshots and verifies the selected preview
alongside the visible list.

### Earlier ReAction measurements

Paired builds on the same WinUAE profile measured changes to list previews,
CSV I/O, and startup time.

| Work measured                                         | Before |  After |
| ----------------------------------------------------- | -----: | -----: |
| Default-preview work during six live-search refreshes | 14.4 s | 0.12 s |
| Load the CSV at startup                               | 9.05 s | 7.45 s |
| Save the CSV                                          | 2.24 s | 1.62 s |
| Open a usable 3,000-game list                         | 24.6 s | 17.6 s |

The native game record also shrank from 664 to 596 bytes on both CPU
builds. These measurements predate `games_data.csv`.

## Launch latency benchmarks

`smoke.py --native --launch whdload --time-launch` runs the WHDLoad
fixture through the native UI on a disposable IDE image. GameRunWB loads
the staged CSV from `SYS:LaunchBench`. The real-library workload,
`real-203-plus-dispatch-v1`, prepends `! Stage 2 Launch Fixture` to the
snapshot supplied by `--launch-library`. The snapshot must contain 203
visible, canonical 16-field records with distinct `BENCH:Games/` slave paths.
All 203 source records retain their exact bytes and insertion order.
The runner disables host drive mapping and rejects external media in the
profile. The fixture sorts first and dispatches a test-only executable
from a separate drawer. The driver
confirms the exact window title for the selected fixture and
reads the guest E-clock just before injecting Return. The fixture reads
the same clock at the start of `main`, before parsing arguments or reading
the saved list. The interval includes input delivery, GameRunWB's dispatch
and the fixture's executable startup. In save-before-launch mode it also
includes the IDE save.

Time the executables from `make build`, stamped with the commit they were
built from. To compare with an earlier revision, build that revision's
executables from a clean export with the same pinned image and
`RELEASE_DATE`. Measurements of builds from before the current source layout
are kept with their recorded results. Run them from their own source
revision, as described below.

```sh
launch_revision=$(git rev-parse --short=12 HEAD)
SOURCE_REVISION=$launch_revision make build
launch_68020=build/GameRunWB
launch_68000=build/GameRunWB.000
```

Run the same workload on both trusted local [IDE benchmark profiles](#scan-benchmarks).
Set `a600_profile` to the local validated A600 2 MiB Chip, 4 MiB Fast
template. Use the same source image for both profiles. The timed runner
rejects host execution hooks and disables host drive mapping and native SCSI
passthrough while retaining onboard IDE. Set your environment as described
under [WinUAE tests](#winuae-tests) and adjust `fixture` for the location of
your real-game disk and CSV.

```sh
fixture="$WINUAE_BASE/demo-fixture"
a600_profile=/path/to/a600-68000.47.111.template.uae

python3 tests/winuae/smoke.py --native --launch whdload --time-launch \
  --launch-machine a1200-68020 --launch-profile "$fixture/bench.uae" \
  --launch-image "$fixture/real-203.hdf" --launch-binary "$launch_68020" \
  --launch-library "$fixture/games_data.csv"

python3 tests/winuae/smoke.py --native --launch whdload --time-launch \
  --launch-machine a600-68000 --launch-profile "$a600_profile" \
  --launch-image "$fixture/real-203.hdf" --launch-binary "$launch_68000" \
  --launch-library "$fixture/games_data.csv"
```

Run each command with and without `--save-stats-on-exit`. For the synthetic
size checks, use `--launch-rows 203` or `--launch-rows 3000` in place of
`--launch-library`. The `synthetic-whdload-padded-v1` fixture still uses two
launch rows and either 201 or 2,998 padding rows. Omitting both workload
options defaults to the synthetic 203-row case.

The host verifies the WHDLoad arguments and compares the complete on-disk
CSV before app startup, at fixture entry just after the end timestamp, and
after exit. At entry, immediate mode
requires play count 5 and last-played flag 1. Deferred mode requires the
original bytes with count 4 and flag 0. Both modes must finish with count 5
and flag 1. All 16 fields are covered by the complete byte comparison. The
report records all three CSV hashes and fingerprints the staged `genre-suggestions.txt`.
Run a retained prebuilt binary with the runner from its source revision if
it requires historical guest fixtures. For the real workload,
`launch_inputs.workload` also records the source CSV hash and the count of
real and dispatch records.

For a matching startup check, build a UI probe from the same source
revision and pass the same profile, HDF and source CSV. `--source-rev`
builds the probe from that commit, which must use the current source
layout, and stamps it with the revision the benchmark requires. This
example covers the 68000. For the 68020, use `--cpu 68020`,
`--machine a1200-68020`, and `--profile "$fixture/bench.uae"`.

```sh
python3 tests/winuae/build_ui_probe.py --source-rev "$launch_revision" \
  --cpu 68000 --no-memory-sampling build/real-launch-ui.000
python3 tests/winuae/ui_bench.py --machine a600-68000 --profile "$a600_profile" \
  --image "$fixture/real-203.hdf" --probe build/real-launch-ui.000 \
  --startup-launch-library "$fixture/games_data.csv" --no-memory-sampling
```

Pass `--save-stats-on-exit` to the startup command when pairing it with a
deferred launch. Use `--startup-csv "$fixture/games_data.csv"` for the
separate 203-record startup baseline with default preferences. The matching
startup run builds the same 204-row CSV. After the startup sample closes,
the native driver checks Favourites, uses live search for `sta`, selects the
dispatch row and verifies that its staged screenshot was drawn. It clears the
search and checks the full list and empty selection. The host verifies the
captured paths, displayed titles and order, along with the CSV and preference
readbacks. The `ui_correctness` report field links these checks to their
capture digests. Compare workload, CSV and preference digests, profile,
image, CPU and source revision with the launch report. The pinned UI probe
embeds the 12-character prefix of the source commit.

`RUN_RESULT` and `result.json` label a passing launch sample
`launch_timing.qualification = local-fixture` and identify the workload in
`launch_inputs.workload`. A timed report records `frontend = native` and
`build_origin = external-binary`. The executable must embed its CPU target
and source revision. `app_revision` comes from the staged executable and
`launch_inputs.binary` records its SHA-256, CPU, and revision. Retain either
report before the runner prunes old runs. A qualified launch entry must
link the launch run ID to passing UI
verification run IDs for the same source revision, CPU/profile, disk and
logical workload. Those runs must check complete row identity and order,
filters, selection, previews, and persisted data. A warm UI run on a
different fixture cannot qualify this sample, even with the same row count.
Record the actual staged workload and its CSV hash in the baseline evidence.
The real-library case requires the actual 203-game records and matching UI
evidence.

## Historical attribution

Historical contributors include Walkero, Dimitris Panokostas, Chris
Charabaruk, Javier R. Santurde (tolkien), and Willem Drijver. See the
[catalog notes](assets/catalogs/independent/README.md#historical-catalog-credits)
for historical translator and converter credits.

## Commits and releases

Write commit messages as
[Conventional Commits](https://www.conventionalcommits.org/en/v1.0.0/):
`feat:` for new features and `fix:` for bug fixes. Mark breaking changes
with a `BREAKING CHANGE:` footer so the release analyzer picks them up.

Release numbers follow [Semantic Versioning](https://semver.org/)
(`MAJOR.MINOR.PATCH`). The compatibility promise covers the supported
AmigaOS versions, the documented launch behavior, and saved game lists,
scan locations, genres, and preferences.

- Increment `MAJOR` for changes that break compatibility.
- Increment `MINOR` for compatible features or deprecations.
- Increment `PATCH` for compatible bug fixes.

### Later releases

Keep the history of `main`. Add reviewed changes as Conventional Commits
and never rewrite, squash or force-push `main`. Keep released game lists,
scan locations, genres and preferences readable, and record what you tested
against the released behavior. Pushes to `main` start the
[release workflow](.github/workflows/release.yml). You can also start it
manually on `main`. After the host tests pass, Semantic Release checks the
commits since the previous release. If they warrant a release, it sets the
version in [`src/version.h`](src/version.h), builds the archive, and publishes
the release. Once it is published, download the LhA, run the
packaged Workbench check from
[Packaged checks](#packaged-checks) with that file as
`--archive`, and record its SHA-256. Never change a version once it is published.

If publication fails after the tag is pushed, finish the GitHub Release for
that tag with an LhA built from the tagged source. If the original CI build
log shows `-DRELEASE_DATE`, pass the same date with
`make package RELEASE_DATE=YYYY-MM-DD`. Verify that archive in WinUAE before
uploading it. On later runs, Semantic Release treats the existing tag as
already released.

### First public release

The 1.0.0 release was prepared by hand on 23 December 2026. The reviewed
source was made the single root commit on `main`, and the LhA was built from
it with the full commit hash as `SOURCE_REVISION`. The matching source
archive includes a `SOURCE_REVISION` file with the same hash, so About can
identify builds made from the unpacked source. The full WinUAE suite,
including packaged Workbench startup on both CPUs, ran against that exact
LhA. The tested LhA and source archive are the assets of the `v1.0.0` GitHub
release, and the tag points to the same commit. These were one-off steps for
the first release. Keep the `v1.0.0` tag and its assets as published.
