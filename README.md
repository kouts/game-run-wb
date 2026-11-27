# GameLaunch

GameLaunch is a ReAction launcher for games and demos on classic Amiga.
Scan your drawers for installed WHDLoad games or add standalone programs.
Search by title, filter by genre or chipset, and see a game's details and
screenshot before you launch it.

## Requirements

GameLaunch requires **AmigaOS 3.2.2 or later** for the updated ReAction
classes used by the game list. To play WHDLoad games and demos, install
the `WHDLoad` command in `C:`. [WHDLoad installation guide](https://whdload.de/docs/en/install.html)

## Install

1. Download `GameLaunch.lha` and unpack it with Amiga LhA into a drawer you
   can write to. [Downloads](https://github.com/kouts/gamelaunch/releases)
2. On a 68020 or newer, open the `GameLaunch` drawer and double-click the
   **GameLaunch** icon. On a 68000, run `GameLaunch.000` from Shell.

## Add your games

1. Choose **Manage Library > Scan Drawers...**, use **Choose Drawer...** to pick
   where your WHDLoad games are installed, then choose **Save**.
2. Choose **Manage Library > Scan for WHDLoad Games**. Select a title and choose
   **Play > Play Selected Game**, or double-click it.

To add a single program from outside your game drawers, use
**Manage Library > Add Game...**.

Choose **GameLaunch > Open Guide** or press **Help** in the game list
for more details. [AmigaGuide](assets/GameLaunch.guide)

## Build from source

You need Make, a C99 compiler for your host, Python 3.9 or later, and Docker.
The pinned VBCC cross-compiler runs in Docker.

```sh
make test
make package
```

`make test` runs the host tests. `make package` builds both CPU versions
and writes `build/GameLaunch.lha` and its input manifest. Use `make build` to build the executables.
[Build and test instructions](CONTRIBUTING.md)

## Library files

GameLaunch keeps your library in these files.

| File               | Contents                  | Location                                                    |
| ------------------ | ------------------------- | ----------------------------------------------------------- |
| `gameslist.csv`    | Saved game list           | GameLaunch drawer                                           |
| `repos.prefs`      | Game drawers to scan      | GameLaunch drawer                                           |
| `genres`           | Genre names               | GameLaunch drawer                                           |
| `gamelaunch.prefs` | Settings                  | `ENVARC:` or GameLaunch drawer                              |
| `gamelaunch.data`  | Optional game information | Each game's drawer                                          |
| `GameLaunch.iff`   | Screenshot                | Each game's drawer or the GameLaunch drawer for the default |

To back up your setup, quit GameLaunch and copy the first four files.
GameLaunch reads `ENVARC:gamelaunch.prefs` before the copy in its own drawer.

The **Use the title from metadata when available** setting is saved in
`gamelaunch.prefs` as `use_metadata_title=1` for on or `use_metadata_title=0`
for off. A preferences file without this line leaves the setting on. To turn
it off, clear it in **Settings > GameLaunch Settings...** and choose **Save**.

## Credits and license

GameLaunch is by Giannis Koutsaftakis. GameLaunch v1.0.0 (26 November 2026)
incorporates and modifies code from iGame v2.6.1 by Emmanuel Vasilakis,
Walkero and contributors. The source retains the original copyright
notices. The packaged guide records the iGame contributor and historical
translation credits alongside the credits for the six GameLaunch drafts.
The archive includes [HISTORICAL-NOTICES](HISTORICAL-NOTICES) for retired
source files. See the [catalog documentation](assets/catalogs/independent/README.md)
for draft credits and the review required before a catalog can ship.

The default screenshot and the Workbench icon were made for GameLaunch.
Their sources are described in the [artwork notes](assets/artwork/README.md).

GameLaunch is licensed under the
[GNU General Public License, version 3 or later](LICENSE).
