# GameRunWB

GameRunWB is a WHDLoad launcher for classic Amigas running **AmigaOS 3.2.2
or later**. Browse and play your games and demos from Workbench.

![GameRunWB on Workbench showing the game library and details for Agony](assets/artwork/game-run-wb.png)

After years of using [iGame](https://github.com/MrZammler/iGame), I wanted
a lightweight launcher that doesn’t require installing any third-party
libraries. I built GameRunWB around a simple interface, fast scans and a
game list that’s ready when I open it.

- **Small executables.** Both builds are under 50 KB unpacked.
- **No MUI or third-party libraries required.**
- **A saved game library.** Your list is ready the next time you open GameRunWB.
- **Search and filters.** Find games by title, filter by genre or chipset
  and browse [screenshots and covers](#screenshots-and-covers).
- **Joystick support.** Browse the list with a joystick or joypad in
  port 2 and press fire to play.

## Get started

To play WHDLoad games and demos, [install WHDLoad](https://whdload.de/docs/en/install.html)
and put the `WHDLoad` command in `C:`.

1. Use LhA to unpack `GameRunWB.lha` somewhere you can write to.
2. In the **GameRunWB** drawer, open **GameRunWB** on a **68020 or newer**,
   or **GameRunWB.000** on a **68000**.
3. Choose **Library > Scan for Games...** (Right Amiga+R), then **Add
   Location...**. Choose your games drawer or volume. You can also type a
   path, volume name or assign in the **Drawer** field.
4. Choose **Save & Scan**. Once the scan finishes, choose **OK** to see
   your library.
5. To play, open a game from the list or select it and choose **Game > Play**.
   You can also use the arrow keys to select a game and press Return.

Scan again after adding games. If you’re moving or removing games,
[back up your game data first](#back-up-and-restore-game-data).

To open the bundled AmigaGuide, press **Help** while the list is active
or choose **GameRunWB > Open Guide**.

## Use your library

Switch between **All Games**, **Favourites**, **Recently Played**,
**Most Played** and **Unplayed**. Search and filters work together in
every view. Select **Title**, **Year** or **Players** to sort the list.

Type part of a title in **Search:** and press Return. To search as you type,
clear **Press Return to search** in **GameRunWB > Settings...**. Live search
starts after two characters. You can also turn on **Start in Favourites**
here. Choose **Save** to keep your settings.

GameRunWB turns drawer names like `FastLane` into **Fast Lane** and can
list games separately when they share a drawer, as with **Superfrog** and
**Superfrog Intro**. To change a title, mark a favourite or hide a game, choose
**Game > Edit Information...**. You can also edit the genre, publisher,
developer, year, player count and chipset. Clear a custom title to go
back to the name found by the scan.

To find a hidden game, clear **Search:** and press Return. Choose
**All Games**, **All Genres** and **All Chipsets**, then turn on
**View > Show Only Games Marked Hidden**.

- **Game > Launch Options...** lets you change the game’s path and edit
  its icon tooltypes when available.
- **Game > Open Drawer** opens the selected game’s drawer on Workbench.
- **Library > Add Standalone Game...** puts a game or demo that runs
  without WHDLoad in the same list. Enter its title, choose the executable
  in **Game File:** and choose **Add**.

### Screenshots and covers

Put `preview.iff` or `igame.iff` next to the game’s `.slave` file or
standalone executable. GameRunWB tries `preview.iff` first, then `igame.iff`,
then the game’s icon. You can use the original filenames from an
[iGame artwork pack](https://ftp2.grandis.nu/turran/FTP/Collection/Various/WHDLoad_Images/).

Choose **View > Show Details** to see the picture for the selected game.
To keep the pane open next time or change the **Preview Area**, open
**GameRunWB > Settings...**, choose your settings and select **Save**.

### Import, backup and restore

| What you want to do | Choose from **Library** | File |
| --- | --- | --- |
| Fill in missing details for scanned WHDLoad games | **Import WHDLoad Database...** | MrV2K’s `WHDLoad_Database.csv` |
| Save game details, edits, favourites, Hidden settings and play counts | **Back Up My Game Data...** | A GameRunWB backup, usually `GameRunWB_Backup.csv` |
| Merge saved data into matching games already in your library | **Restore My Game Data...** | A backup you made with GameRunWB |

## Import the WHDLoad Database

Import fills in missing details for matching WHDLoad games, including hidden
ones. It keeps your edits and any fields you cleared on purpose. If you’ve
already entered a publisher for **Abandoned Places**, for example, import can
add **ArtGame** as the developer and keep your publisher.

1. Save [MrV2K’s WHDLoad_Database.csv](https://raw.githubusercontent.com/MrV2K/WHDLoad-Database/main/WHDLoad_Database.csv)
   somewhere your Amiga can read it.
2. Choose **Library > Import WHDLoad Database...** and open the CSV.
   GameRunWB tells you how many games it updated.

### How GameRunWB recognises a release

If you use [MrV2K’s WHDLoad Download Tool](https://github.com/MrV2K/WHDLoad-Download-Tool)
to get Retroplay archives, give each archive its own drawer. Keep the
version and release number, drop the `.lha` or `.lzx` extension and leave
the drawers inside the archive intact.

For example, extract `AbandonedPlaces_v1.3_1000.lha` so the game looks
like this on your Amiga.

```text
Games:
  AbandonedPlaces_v1.3_1000/
    AbandonedPlaces/
      AbandonedPlaces.slave
```

You can scan all of `Games:` in one go. Import uses the last three parts
of the path to identify each release, ignoring case. It skips a game if
it finds no matching database row or more than one.

## Back up and restore game data

Rescanning keeps your edits and play history for games that stay in the
library. If a volume is offline or a scan is incomplete, GameRunWB keeps
entries it couldn’t check. **Removing a scan location or running a complete
scan after a game goes missing can remove its entry and your edits.** The
game files stay on disk.

### Moving your games to another drive

1. Before you move anything, choose **Library > Back Up My Game Data...**
   and save `GameRunWB_Backup.csv`. Pick a new name to keep an earlier
   backup. This saves game data for the whole library, including hidden
   games. Copy the game files separately.
2. After moving the games, open **Library > Scan for Games...**. Add the
   new location, remove the old one and choose **Save & Scan**. Removing
   a location offers another chance to back up. The removal takes effect
   when you save and affects games found only in that location. If you
   remove the last location, choose **Save Locations** to keep just your
   standalone entries.
3. Once the games are back in the list, choose **Library > Restore My Game
   Data...** and open your GameRunWB backup. The result tells you how many
   games were updated.

Restore matches games of the same kind by path first, ignoring case.
For a moved WHDLoad game, it then tries the release drawer, game drawer
and slave filename. Those names must identify exactly one remaining entry
on each side. Restore skips ambiguous matches and never adds games.

### Removing a standalone game

Choose **Library > Back Up My Game Data...** first. Then select the game
and choose **Library > Remove Standalone Game...**. Confirming removes
the entry and its data immediately. The executable stays on disk. To get
your data back, add the game again at its original path and choose
**Library > Restore My Game Data...**.

### What gets merged?

Restore fills gaps and keeps your current details, including fields you
cleared on purpose. It keeps the higher play count and each game’s current
**Recently Played** status. If either copy marks a game as **Favourite** or
**Hidden**, that setting will be on after restoring. An older backup can
therefore turn either setting back on. If GameRunWB can’t read the entire
backup or doesn’t recognise the file, it leaves your library alone.

## Library files

To copy your library and settings, quit GameRunWB and copy the first three files
below. A game data backup leaves out scan locations, genre suggestions,
application settings and game files.

| File | Contents | Location |
| --- | --- | --- |
| `gameslist.csv` | Library, scan locations, game information and play history | GameRunWB drawer |
| `genres` | Genre suggestions | GameRunWB drawer |
| `whd-launcher.prefs` | Settings | `ENVARC:` first, otherwise the GameRunWB drawer |
| `preview.iff`, `igame.iff` | Optional screenshot or cover | Game drawer |

## Credits and license

Copyright 2026 Giannis Koutsaftakis and contributors.
Licensed under the [GNU GPL v3 or later](LICENSE).

Thanks to the iGame team for the inspiration. I put together the bundled
genre list using labels from [MrV2K’s WHDLoad Database CSV](https://github.com/MrV2K/WHDLoad-Database/blob/0b3ae90f3bb9dcd2e35773c8d2525ad4957e928f/WHDLoad_Database.csv).

[Build from source](CONTRIBUTING.md) · [Translations](assets/catalogs/independent/README.md) · [Artwork](assets/artwork/README.md)
