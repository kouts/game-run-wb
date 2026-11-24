# iGame 68K

iGame 68K is a game and demo launcher for classic Amiga computers. It was
created to remove the original iGame's dependency on MUI (Magic User
Interface). Its windows use ReAction, the graphical toolkit supplied with
AmigaOS 3.2. [AmigaOS 3.2 features](https://www.hyperion-entertainment.com/index.php/where-to-buy/direct-downloads/327-amigaos-32)

Scan your WHDLoad drawers to build a library, or add Amiga executables by
hand. Search by title, filter by genre or chipset, and keep track of your
favourites and recently played games. Select a game to see its screenshot
and details, then double-click it to play.

## Requirements

- **Classic AmigaOS 3.2 or later.**
- **Amiga LhA** to extract the download.
- **WHDLoad** to start WHDLoad games and demos. Install the `WHDLoad` command
  in `C:` so iGame can find it from Workbench and Shell.
  [WHDLoad installation guide](https://whdload.de/docs/en/install.html)
- **OpenURL** is optional. Install it and configure a browser to open game
  database links. [OpenURL project](https://github.com/jens-maus/libopenurl)

Two executables are included in the same archive.

| Executable  | CPU                                               |
| ----------- | ------------------------------------------------- |
| `iGame`     | 68020, 68030, 68040, or 68060. Workbench default. |
| `iGame.000` | 68000, as in a stock A500, A600, or A2000.        |

The default build has passed WinUAE startup checks on an A1200 running
AmigaOS 3.2 and 3.2.2.1.

## Install and play

[Download the latest iGame-68K.lha](https://github.com/kouts/igame-68k/releases/latest/download/iGame-68K.lha)

1. Extract `iGame-68K.lha` into a writable location. If the new drawer is
   hidden in Workbench, choose **Window > Show > All Files**.
2. On a 68020 or later, open the `iGame-68K` drawer and double-click the
   **iGame** icon. On a 68000, run `iGame.000` from Shell. To use the icon on
   a 68000, run `Rename iGame iGame.020` and then `Rename iGame.000 iGame`
   from Shell in the extracted drawer. This keeps `iGame.info` in place.
   Keep the guide, icon, default screenshot, genres, and `Catalogs` next to
   the executable.
3. Choose **Preferences > Repositories...**. Choose **Add drawer...** and
   confirm a drawer that contains installed WHDLoad games. Use **Add by
   path...** to enter an Amiga assign or an offline volume. Add your other
   game drawers and choose **Save**.
4. Choose **Actions > Scan Repositories**. The status line shows the drawer
   being scanned. Once the list refreshes, double-click a title to start it,
   or use **Actions > Add game...** to add a standalone executable.

Open **Actions > iGame Guide...** for the manual, or press **Help** while
the game list has focus. [Bundled AmigaGuide](assets/iGame.guide)

## Bring over an existing iGame library

iGame 68K can read game lists, repositories, genres, and preferences from
iGame 2.x, so you can bring over your library and settings. Install iGame 68K
in its own drawer and copy these files from your original iGame drawer before
starting it.

| File            | What it carries                                      |
| --------------- | ---------------------------------------------------- |
| `gameslist.csv` | Games, favourites, hidden entries, and play history  |
| `repos.prefs`   | Drawers to scan                                      |
| `genres`        | Your genre list                                      |
| `igame.prefs`   | Drawer-local settings, if present                    |

Both editions look for `ENVARC:igame.prefs` before reading the copy in their
own drawer. Changes saved to `ENVARC:` can affect both editions.

## Build from source

Build with Make, a C99 host compiler, Python 3.9 or later, and Docker.

```sh
make test
make package
```

`make package` uses the pinned VBCC toolchain to build both executables and
write `build/iGame-68K.lha`. Use `make build` to build both executables
without packaging them. [Build and testing instructions](CONTRIBUTING.md)

## Credits and license

iGame 68K is by Giannis Koutsaftakis and is based on iGame by Emmanuel
Vasilakis and its contributors. The source retains their copyright
notices. iGame 68K is licensed under the GPL, version 3 or later.
[Original iGame](https://github.com/MrZammler/iGame) · [License](LICENSE)
