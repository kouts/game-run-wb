<h1>
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/artwork/brand/gamerunwb-dark.png">
    <img src="assets/artwork/brand/gamerunwb.png" alt="GameRunWB" width="384">
  </picture>
</h1>

GameRunWB is a lightweight WHDLoad launcher for classic Amigas running
**AmigaOS 3.2.2 or later**. Browse and play your games and demos from
Workbench.

![GameRunWB on Workbench showing the game library and details for Agony](assets/artwork/game-run-wb.png)

I built GameRunWB because I wanted to double-click an icon on Workbench
and see my games straight away, in a simple list I could browse with a
joystick or keyboard.

## Features

- **Fast scans and quick startup.** GameRunWB opens your saved library
  without rescanning your games.
- **No external library dependencies.** The launcher uses only the libraries
  supplied with AmigaOS. No MUI required.
- **One library.** Browse WHDLoad and standalone games together, with
  favourites and play history.
- **Search and filters.** Find games by title, genre or chipset.
- **Game artwork.** Browse [screenshots and covers](#screenshots-and-covers)
  as you move through the list.
- **Joystick support.** Browse with a joystick or joypad in port 2 and
  press fire to play.
- **Small executables.** The 68000 and 68020 builds are each under 50 KB
  unpacked.

## Get started

To play WHDLoad games and demos, [install WHDLoad](https://whdload.de/docs/en/install.html)
and put the `WHDLoad` command in `C:`.

1. Use LhA to unpack `GameRunWB.lha` into a writable drawer.
2. Open the **GameRunWB** drawer. Run **GameRunWB** on a **68020 or newer**
   or **GameRunWB.000** on a **68000**.
3. Choose **Library > Scan for Games...** (Right Amiga+R), then **Add
   Location...**. Choose your games drawer or volume. You can also type a
   path, volume name or assign in the **Drawer** field.
4. Choose **Save & Scan**. Once the scan finishes, choose **OK** to see
   your library.
5. To play, open a game from the list or select it and choose **Game > Play**.
   You can also use the arrow keys to select a game and press Return.

On the first scan, Return opens **Add Location...** from the empty scan
dialog. The bundled AmigaGuide walks through the keyboard-only setup.

Scan again after adding games. If you’re moving or removing games,
[back up your game data first](#back-up-and-restore-game-data).

To open the bundled AmigaGuide, press **Help** while the list is active
or choose **GameRunWB > Open Guide**.

## Use your library

Switch between **All Games**, **Favourites**, **Recently Played**,
**Unplayed** and **Hidden Games**. Search and filters work together in
every view. Select **Title**, **Year** or **Players** to sort the list.
**Recently Played** keeps the last ten distinct games you played, newest first.
A heading you select there sorts it until you leave the view.

Press Tab from browsing to focus **Search:**. Type part of a title and press
Return to search. Press Down or Up to highlight the first visible game, then
Return to play it. Up and Down move through the games currently shown without
applying pending Search text. The caret stays in Search. Editing the text
cancels the launch choice.

Enable **Search as you type** in **GameRunWB > Settings...** for automatic
filtering after a short pause. It starts at two characters. In either mode,
Return while editing searches even for one character and keeps focus in Search.
Settings also has **Start in Favourites**. Choose **Save** to keep your settings.

GameRunWB turns drawer names like `FastLane` into **Fast Lane** and can
list games separately when they share a drawer, as with **Superfrog** and
**Superfrog Intro**. Choose **Game > Add to Favourites** (Right Amiga+F) or
**Game > Hide Game** (Right Amiga+U) to change the selected game at once;
the same commands undo it. To change a title, choose
**Game > Edit Game Details...**. You can also edit the genre, publisher,
developer, year, player count and chipset. Clear a custom title to go
back to the name found by the scan.

To find a hidden game, choose **View > Hidden Games** (Right Amiga+H), or
**Hidden Games** in the view chooser. Choose **View > Hidden Games** again
or select **All Games** in the chooser to return to the regular library.

Choose **Clear Filters** beside Search to clear the query and filters,
return to **All Games**, and return focus to Search when the button becomes
disabled. From Search, Tab reaches it while it is enabled. Sort order and
Details stay as they are. Leaving Recently Played restores the previous
library sort.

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
To keep the pane open next time or change the **Preview Size**, open
**GameRunWB > Settings...**, choose your settings and select **Save**.

### Import, backup and restore

| What you want to do | Choose from **Library** | File |
| --- | --- | --- |
| Fill in missing details for scanned WHDLoad games | **Import WHDLoad Database...** | MrV2K’s `WHDLoad_Database.csv` |
| Save game details, edits, favourites, Hidden settings and play counts | **Back Up Game Data...** | A GameRunWB backup, usually `GameRunWB_Backup.csv` |
| Merge saved data into matching games already in your library | **Restore Game Data...** | A backup you made with GameRunWB |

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
of the path to identify each release, ignoring case. It skips a game with
more than one matching database row. Only when no row matches does it use
one that differs only in the install version, such as `Superfrog_v1.7_0035`
for `Superfrog_v1.9_0035`. It skips a game with no such row or more than one.

## Back up and restore game data

Rescanning keeps your edits and play history for games that stay in the
library. If a volume is offline or a scan is incomplete, GameRunWB keeps
entries it couldn’t check. **Removing a scan location or running a complete
scan after a game goes missing can remove its entry and your edits.** The
game files stay on disk.

### Moving your games to another drive

1. Before you move anything, choose **Library > Back Up Game Data...**
   and save `GameRunWB_Backup.csv`. Pick a new name to keep an earlier
   backup. This saves game data for the whole library, including hidden
   games. Copy the game files separately.
2. After moving the games, open **Library > Scan for Games...**. Add the
   new location, remove the old one and choose **Save & Scan**. Removing
   a location offers another chance to back up. The removal takes effect
   when you save and affects games found only in that location. If you
   remove the last location, choose **Save Locations** to keep just your
   standalone entries.
3. Once the games are back in the list, choose **Library > Restore Game Data...**
   and open your GameRunWB backup. The result tells you how many
   games were updated.

Restore matches games of the same kind by path first, ignoring case.
For a moved WHDLoad game, it then tries the release drawer, game drawer
and slave filename. Those names must identify exactly one remaining entry
on each side. Restore skips ambiguous matches and never adds games.

### Removing a standalone game

Choose **Library > Back Up Game Data...** first. Then select the game
and choose **Library > Remove Standalone Game...**. Confirming removes
the entry and its data immediately. The executable stays on disk. To get
your data back, add the game again at its original path and choose
**Library > Restore Game Data...**.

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
| `games_data.snapshot` | Library, scan locations, game information and play history | GameRunWB drawer |
| `genre-suggestions.txt` | Genre suggestions | GameRunWB drawer |
| `whd-launcher.prefs` | Settings | `ENVARC:` first, otherwise the GameRunWB drawer |
| `preview.iff`, `igame.iff` | Optional screenshot or cover | Game drawer |

## Credits and license

Copyright 2026 Giannis Koutsaftakis and contributors.
GameRunWB’s code and documentation are available under the [MIT License](LICENSE).
Third-party game artwork in the screenshot is subject to its own copyright.

I used [iGame](https://github.com/MrZammler/iGame) for years before
building GameRunWB. Thanks to the iGame team for the inspiration.

The bundled genre list uses labels from [MrV2K’s WHDLoad Database CSV](https://github.com/MrV2K/WHDLoad-Database/blob/0b3ae90f3bb9dcd2e35773c8d2525ad4957e928f/WHDLoad_Database.csv).
