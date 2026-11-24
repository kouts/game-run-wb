# Contributing to iGame 68K

Preserve compatibility with existing game lists, repositories, genres, and
preferences. For UI changes, describe the behavior you tested and the AmigaOS
version you used. Include a small synthetic fixture when it helps reproduce a
problem. Keep ROMs, system disks, personal libraries, and guest logs local.

## Commits and releases

Use Conventional Commits. Use `feat:` for new features and `fix:` for bug
fixes. Include a `BREAKING CHANGE:` footer for a breaking change so the
release analyzer can detect it. [Conventional Commits specification](https://www.conventionalcommits.org/en/v1.0.0/)

Release numbers follow Semantic Versioning (`MAJOR.MINOR.PATCH`). The
compatibility contract includes supported AmigaOS versions, documented
launch behavior, and saved game lists, repositories, genres, and preferences.

- Increment `MAJOR` for changes that break compatibility.
- Increment `MINOR` for compatible features or deprecations.
- Increment `PATCH` for compatible bug fixes.

On pushes to `main`, the [release workflow](.github/workflows/release.yml)
runs host tests and uses Semantic Release to decide whether to publish. For
a release, it sets the version in [`src/version.h`](src/version.h), runs
`make package`, commits the header, tags that commit as `vMAJOR.MINOR.PATCH`,
and publishes release notes and `iGame-68K.lha` on GitHub. Run WinUAE checks
locally before merging release-ready changes. After publication, download
the release's LhA, run the packaged Workbench check below with that file
as `--archive`, and record its SHA-256. Treat published versions as
immutable. [Semantic Versioning specification](https://semver.org/)

If publication fails after the tag is pushed, finish the GitHub Release for
that tag with an LhA built from its tagged source. If the original CI
build log shows `-DRELEASE_DATE`, use that date with
`make package RELEASE_DATE=YYYY-MM-DD`. Verify the resulting archive
in WinUAE before uploading it. Semantic Release treats the existing tag
as already released on subsequent runs.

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

Use Windows with WSL, WinUAE, Docker available from WSL, and an
[amitools](https://github.com/cnvogelg/amitools) checkout containing
`bin/xdftool`. Set these variables in your local shell, using your own paths.

```sh
export IGAME_WINUAE_BASE=/mnt/c/igame-test
export IGAME_WINUAE_EXE='C:\path\to\WinUAE\winuae64.exe'
export IGAME_AMITOOLS_DIR=/path/to/amitools
```

Put `baseline.hdf` and `baseline.uae` in the test directory. Use a cleanly
shut down AmigaOS 3.2 or later guest with one plain hardfile as `DH0:`, a
Windows-accessible Kickstart ROM, and no shared folders in the baseline
profile. Use exactly one line containing only `LoadWB` in `S:Startup-Sequence`. UI checks
expect an English Workbench with standard fonts and layout. Choose a
Windows-visible test directory with a space-free path. The runner copies the
hardfile, adds an `IGAMETEST:` volume, and changes the startup sequence on the
copy. Close any other WinUAE instance before running the tests.

```sh
make doctor DOCTOR_SCOPE=guest
make smoke
python3 tests/winuae/smoke.py --help
```

Guest checks write `result.json` and `shared/probe.log` under the artifact
directory printed by the runner. Use `--keep-artifacts` to retain the guest
disk and staged build for diagnosis.

Use a 68020 A1200 profile for the default `iGame` build. To verify the
distributable, give the runner the exact archive you intend to release.
Install Amiga LhA at `C:LhA` on the standard baseline, with MUI under
`Expansion/MUI` for the original iGame comparisons. The packaged test
removes MUI from the disk copy so it can verify startup without MUI.

```sh
make package
make smoke SMOKE_ARGS='--native --packaged --workbench-start --archive build/iGame-68K.lha'
```

For the MUI v2.6.1 upgrade test, clone the original iGame repository and set
`IGAME_MUI_REFERENCE` to the clone. [Original iGame repository](https://github.com/MrZammler/iGame)

```sh
git clone --branch v2.6.1 --single-branch \
  https://github.com/MrZammler/iGame.git "$HOME/igame-mui-reference"
export IGAME_MUI_REFERENCE="$HOME/igame-mui-reference"
make smoke SMOKE_ARGS='--previous-release --packaged --archive build/iGame-68K.lha'
```

Paired comparisons and standalone MUI tests use the reference revisions
pinned in [`scenarios.py`](tests/winuae/scenarios.py). The maintainer's
local `../iGame` checkout contains those revisions on `reaction-port`.
Set `IGAME_MUI_REFERENCE` if your checkout is elsewhere and run
`make doctor DOCTOR_SCOPE=guest` to check the pins.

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
`use_gui=no`. Keep the ROM, profile and disk images outside the checkout.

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
`igame.data` lookup and parsing. WinUAE timings describe
the saved profile and host. Measuring a physical A1200 with the same
workload is needed to establish hardware timing.
