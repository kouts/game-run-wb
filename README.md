# GameLaunch

GameLaunch is a **WHDLoad game and demo launcher for the Amiga**. Scan the
drawers where your games are installed, find a title, and double-click it
to play. GameLaunch keeps your library, favourites, and play history
between sessions. You can add standalone Amiga games and demos to the same
library.

## Get started

You need **AmigaOS 3.2.2 or later** and Amiga LhA to unpack the archive.
To play WHDLoad games and demos, install WHDLoad separately with the
`WHDLoad` command in `C:`.
[WHDLoad installation guide](https://whdload.de/docs/en/install.html)

1. Unpack `GameLaunch.lha` into a drawer you can write to. If you have a
   source checkout, see [Build from source](#build-from-source).
2. On a 68020 or newer, double-click **GameLaunch** in the unpacked drawer.
   On a 68000, run `GameLaunch.000` from Shell.
3. Choose **Library > Scan for Games...**, then use **Add Drawer...** to
   select the drawers that contain your installed WHDLoad games. Choose
   **Save Drawers** to remember the list, then **Scan** to search the
   displayed drawers and their subdrawers.
4. Double-click a title to play. You can also choose **Game > Play**, or
   press Return or Enter while the game list is active.

## Use your library

- Type in **Find Titles:** or narrow the list by genre or chipset. Use the
  first chooser to see your favourites, recently played, most played, or
  unplayed games.
- Turn on **View > Show Details** to see information about the selected
  game. The preview frame shows the game's screenshot or icon when
  available. Set **Preview Size** in **GameLaunch > Settings...**.
- Use **Game > Edit Game Information...** to rename a title, change its
  genre, mark it as a favourite, or hide it. Find hidden entries again
  with **View > Hidden Games Only**.
- Use **Game > Launch Options...** to edit the game file path or its icon
  tooltypes. Use **Library > Add Game...** to add a standalone executable.

Choose **GameLaunch > Open Guide** or press Help with the game list active.
The bundled guide covers scanning, settings, menu shortcuts, and
troubleshooting. [AmigaGuide source](assets/GameLaunch.guide)

## Library files

| File | Contents | Location |
| --- | --- | --- |
| `gameslist.csv` | Saved library and play history | GameLaunch drawer |
| `repos.prefs` | Saved list of drawers to scan | GameLaunch drawer |
| `genres` | Genre suggestions | GameLaunch drawer |
| `gamelaunch.prefs` | Settings | `ENVARC:` or GameLaunch drawer |
| `gamelaunch.data` | Optional metadata | Game drawer |
| `GameLaunch.iff` | Optional screenshot | Game drawer |

To back up your setup, quit GameLaunch and copy the first four files.
GameLaunch uses the preferences file in `ENVARC:` first when it exists.

Scans use `gamelaunch.data` when available, including an `exe=` entry
for a standalone game. **Default Title Source** supplies a title for
WHDLoad games without a metadata title. Rescanning keeps titles you
edited yourself.

## Technical details

GameLaunch uses the ReAction classes included in AmigaOS 3.2.2 and later.
The package contains 68020 and 68000 executables and a native AmigaGuide.

### Build from source

You need Make, a C99 compiler for your host, Python 3.9 or later, and Docker.
The pinned VBCC cross-compiler runs in Docker.

```sh
make test
make package
```

`make test` runs the host tests. `make package` builds both executables
and writes `build/GameLaunch.lha` and its input manifest.
[Build and test instructions](CONTRIBUTING.md)

## Credits and license

GameLaunch is by Giannis Koutsaftakis and was inspired by iGame.
The packaged guide lists contributors and translators. See the
[catalog documentation](assets/catalogs/independent/README.md) for draft
credits and the review required before a catalog can ship.

The Workbench icon was made for GameLaunch. Its source is described in the
[artwork notes](assets/artwork/README.md).

GameLaunch is licensed under the
[GNU General Public License, version 3 or later](LICENSE).
