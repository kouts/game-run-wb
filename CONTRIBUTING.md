# Contributing to iGame 68K

Preserve compatibility with existing game lists, repositories, genres, and
preferences. For UI changes, describe the behavior you tested and the AmigaOS
version you used. Include a small synthetic fixture when it helps reproduce a
problem. Keep ROMs, system disks, personal libraries, and guest logs local.

## Commits and releases

Use Conventional Commits. Use `feat:` for new features and `fix:` for bug
fixes. Mark a breaking change with `!` after the commit type or scope, or
with a `BREAKING CHANGE:` footer. [Conventional Commits specification](https://www.conventionalcommits.org/en/v1.0.0/)

Release numbers follow Semantic Versioning (`MAJOR.MINOR.PATCH`). The
compatibility contract includes supported AmigaOS versions, documented
launch behavior, and saved game lists, repositories, genres, and preferences.

- Increment `MAJOR` for changes that break compatibility.
- Increment `MINOR` for compatible features or deprecations.
- Increment `PATCH` for compatible bug fixes.

Set the release version in [`src/version.h`](src/version.h) before building the
archive. Tag the tested commit as `vMAJOR.MINOR.PATCH`. Treat published
versions as immutable. [Semantic Versioning specification](https://semver.org/)

## Build and test

Use Git, Make, a C99 compiler, and Python 3.8 or later in a Unix-like build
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
| `make compdb`        | Generate `build/compile_commands.json` for clangd.                                                           |
| `make build`         | Build `build/iGame` for 68020 and `build/iGame.000` for 68000.                                               |
| `make package`       | Build the distributable `build/iGame-68K.lha`.                                                               |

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
