# iGame 68K

iGame 68K is a game and demo launcher for classic Amiga computers. It is
a port of [iGame](https://github.com/MrZammler/iGame), the WHDLoad
launcher, rebuilt with the ReAction classes that come with AmigaOS 3.2.

The original iGame needs [MUI](https://muidev.de/) and several extra MUI
classes. I wanted a launcher that runs on a fresh AmigaOS install with
nothing else to set up. My game collection is also large, and I wanted
less waiting when the list opens, when search results update, and when
I quit. You can see the times on my A1200 under [Performance](#performance).

Point iGame at the drawers that hold your WHDLoad games and it builds the
list for you. You can also add any Amiga program by hand. Search by title,
filter by genre or chipset, and keep track of your favourites and the games
you played last. Select a game to see its screenshot and details, then
double-click it to play.

![iGame 68K on AmigaOS 3.2.2.1 showing a 203-game library and the screenshot preview pane](docs/igame-68k.png)

## Requirements

- **Classic AmigaOS 3.2.2 or later.** iGame itself needs nothing else.
  This is the earliest version I verified to show the game list correctly.
  On AmigaOS 3.2 without updates, the game list can appear blank.
- **Amiga LhA** to extract the download.
- **[WHDLoad](https://whdload.de/docs/en/install.html)** to start WHDLoad
  games and demos. Install the `WHDLoad` command in `C:`, so iGame can find
  it whether you start iGame from Workbench or from Shell.
- **[OpenURL](https://github.com/jens-maus/libopenurl)** if you want the
  game database links to open. Install it and set up a browser. You can
  skip it otherwise.

The archive has two versions of iGame. Use the one that matches your CPU.

| Executable  | CPU                                       |
| ----------- | ----------------------------------------- |
| `iGame`     | 68020, 68030, 68040, or 68060             |
| `iGame.000` | 68000, as in a stock A500, A600, or A2000 |

The **iGame** icon starts `iGame`. I have checked that it starts in
WinUAE on an A1200 running AmigaOS 3.2.2.1.

## Install and play

1. Download [iGame-68K.lha](https://github.com/kouts/igame-68k/releases/latest/download/iGame-68K.lha)
   and extract it to a drawer you can write to. If you can't see the new
   drawer in Workbench, choose **Window > Show > All Files**.
2. Open the `iGame-68K` drawer and double-click the **iGame** icon. On a
   68000, start `iGame.000` from Shell instead. Leave the guide, icon,
   default screenshot, genres, and `Catalogs` drawer next to the program.
   iGame looks for them there, and help and screenshots go missing if they
   are moved.
3. Choose **Preferences > Repositories...**, then **Add drawer...**, and
   pick a drawer that holds installed WHDLoad games. To type a path
   instead, such as an assign or a volume that isn't inserted right now,
   use **Add by path...**. Add your other game drawers the same way and
   choose **Save**.
4. Choose **Actions > Scan Repositories**. The status line shows each
   drawer as iGame reads it. When the list refreshes, double-click a title
   to start it. To add a single program that isn't in a scanned drawer,
   use **Actions > Add game...**.

The icon always starts the file named `iGame`. To make it start the 68000
version, rename the two files from Shell in the extracted drawer. This
leaves `iGame.info` as it is.

```
Rename iGame iGame.020
Rename iGame.000 iGame
```

To read the [bundled AmigaGuide](assets/iGame.guide), choose
**Actions > iGame Guide...**, or press **Help** while the game list is
active.

## Bring over an existing iGame library

iGame 68K uses the same files as iGame 2.x, so you can keep your library.
Install iGame 68K in its own drawer, then copy these files over from your
original iGame drawer before you start it.

| File            | What it holds                                       |
| --------------- | --------------------------------------------------- |
| `gameslist.csv` | Games, favourites, hidden entries, and play history |
| `repos.prefs`   | The drawers to scan                                 |
| `genres`        | Your genre list                                     |
| `igame.prefs`   | Settings kept in the iGame drawer, if you have them |

Both editions read `ENVARC:igame.prefs` first, and use the copy in their
own drawer only when it isn't there. If you save settings to `ENVARC:`,
they can change both editions.

## Performance

I timed each release with my 3,700-game library on my Amiga 1200 with a
Blizzard 1230 IV accelerator. Lower is better. The
[contributor guide](CONTRIBUTING.md#scan-benchmarks) has detailed scan
comparisons from WinUAE.

| Release               |       Time |
| --------------------- | ---------: |
| **iGame 68K**         | **6.83 s** |
| Original iGame v2.1   |    12.70 s |
| Original iGame v2.6.1 |    16.23 s |

## Build from source

You need Make, a C99 compiler for your computer, Python 3.9 or later, and
Docker. Docker runs the Amiga cross-compiler, so you don't have to install
it yourself.

```sh
make test
make package
```

`make test` runs the tests that don't need an Amiga. `make package` builds
both versions with the pinned VBCC compiler and writes
`build/iGame-68K.lha`. To build the programs without the archive, use
`make build`. The [build and testing instructions](CONTRIBUTING.md) cover
compiler setup and the WinUAE checks.

## Credits and license

iGame 68K is by Giannis Koutsaftakis. It is based on
[iGame](https://github.com/MrZammler/iGame) by Emmanuel Vasilakis and its
contributors, and the source keeps their copyright notices.
iGame 68K is licensed under the [GPL, version 3 or later](LICENSE).
