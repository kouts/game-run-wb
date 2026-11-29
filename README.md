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

1. [Build the package](#build-from-source) and unpack `build/GameLaunch.lha`
   with Amiga LhA into a drawer you can write to.
2. On a 68020 or newer, open the `GameLaunch` drawer and double-click the
   **GameLaunch** icon. On a 68000, run `GameLaunch.000` from Shell.

## Add your games

1. Choose **Library > Scan for Games...** and use **Add Drawer...** to pick
   where your WHDLoad games are installed. Use **Save Drawers** to reuse
   this list next time.
2. Choose **Scan** to scan the displayed drawers. Select a title and choose
   **Game > Play**, double-click it, or press Return or Enter with the
   game list active.

Scanning also adds standalone games that have an `exe=` entry in their
`gamelaunch.data` file.

To add a single program from outside your game drawers, use
**Library > Add Game...**.

Choose **GameLaunch > Open Guide** or press **Help** in the game list
for more details. [AmigaGuide](assets/GameLaunch.guide)

Use **View > Show Details** to see the selected game's information and
preview. GameLaunch tries the game's screenshot, then its icon. When neither
can be displayed, the preview frame shows **No preview**, or **N/A** in a
narrow frame. Set **Preview Size** under **GameLaunch > Settings...**.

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
| `GameLaunch.iff`   | Screenshot                | Each game's drawer                                          |

To back up your setup, quit GameLaunch and copy the first four files.
GameLaunch reads `ENVARC:gamelaunch.prefs` before the copy in its own drawer.

Scans use `gamelaunch.data` when available. **Default Title Source** sets
the fallback for WHDLoad games without a metadata title. Rescanning keeps
titles you edited yourself. Existing preference files retain their preview
dimensions. Preview visibility follows **View > Show Details**.

## Credits and license

GameLaunch is by Giannis Koutsaftakis and was inspired by iGame.
The packaged guide lists contributors and translators. See the
[catalog documentation](assets/catalogs/independent/README.md) for draft
credits and the review required before a catalog can ship.

The Workbench icon was made for GameLaunch. Its source is described in the
[artwork notes](assets/artwork/README.md).

GameLaunch is licensed under the
[GNU General Public License, version 3 or later](LICENSE).
