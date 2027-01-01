# GameRunWB library guide

For the full walkthrough from downloading your first WHDLoad game to
seeing its artwork and details in GameRunWB, start with
[Set up WHDLoad games on your Amiga](../README.md#set-up-whdload-games-on-your-amiga).

## Get started

To play WHDLoad games and demos, [install WHDLoad](https://whdload.de/docs/en/install.html)
and put the `WHDLoad` command in `C:`. If a game needs a Kickstart image,
its ReadMe tells you which one. See the
[WHDLoad Kickstart requirements](https://whdload.de/docs/en/need.html).

1. Use LhA to unpack `GameRunWB.lha` into a writable drawer.
2. Open the **GameRunWB** drawer. Run **GameRunWB** on a **68020 or newer**
   or **GameRunWB.000** on a **68000**.
3. Choose **Library > Game Locations...** (Right Amiga+R), then **Add
   Location...**. Choose your games drawer or volume. You can also type a
   path, volume name or assign in the **Drawer** field.
4. Choose **Save & Scan**. Once the scan finishes, choose **OK** to see
   your library.
5. To play, open a game from the list or select it and choose **Game > Play**.
   You can also use the arrow keys to select a game and press Return.

If the GameRunWB drawer is missing on Workbench, choose
**Window > Show > All Files** where you unpacked the archive. For WHDLoad
launches, keep the full game install, including the icon whose `SLAVE`
tooltype matches the `.slave` filename.

When **Game Locations** is empty on the first scan, press Return to open
**Add Location...**. The bundled AmigaGuide walks through the keyboard-only setup.

Scan again after adding games. [Back up your game data](#back-up-and-restore-game-data)
before moving or removing games. After removing the last scan location,
choose **Save Locations** to keep just your standalone entries.

To open the bundled AmigaGuide, press **Help** while the list is active
or choose **GameRunWB > Open Guide**.

## Use your library

Choose the first **View** entry to browse all non-hidden games. The
other entries are **Favourites**, **Recently Played**, **Unplayed** and
**Hidden Games**. Search and filters work together in every view. Select
**Title**, **Year** or **Players** to sort the list.
**Recently Played** keeps the last ten distinct games you played, newest first.
A heading you select there sorts it until you leave the view.

Press Tab from browsing to focus **Search:**. Type part of a title and press
Return to search. Press Down or Up to highlight the first visible game, then
Return to play it. Up and Down move through the games currently shown without
applying pending Search text. The caret stays in Search. Editing the text
cancels the launch choice.

Enable **Settings > Search as you type** for automatic
filtering after a short pause. It starts at two characters. In either mode,
Return while editing searches even for one character and keeps focus in Search.

Options in the **Settings** menu take effect and are saved when you select
them. Enable **Remember my view** to reopen with the window size and position,
Details visibility, and All Games or Favourites view you had when you quit.
The saved window fits the screen when possible.

GameRunWB saves pending play history when you quit. Enable **Settings > Save
play history before each launch** to write each launch attempt to disk before
the game starts. That keeps the entry if you reset while playing, at the cost
of a disk write on each launch.

GameRunWB turns drawer names like `FastLane` into **Fast Lane** and can
list games separately when they share a drawer, as with **Superfrog** and
**Superfrog Intro**. Choose **Game > Add to Favourites** (Right Amiga+F) or
**Game > Hide Game** (Right Amiga+U) to change the selected game. Choose
**Remove from Favourites** or **Unhide Game** to undo it. To change a title,
choose **Game > Edit Game Details...**. You can also edit the genre, publisher,
developer, year, player count and chipset. Clear a custom title to go
back to the name found by the scan.

To find a hidden game, choose **View > Hidden Games** (Right Amiga+H), or
**Hidden Games** in the view chooser. Choose **View > Hidden Games** again
or select the first **View** entry to return to the regular library.

Choose **Clear All** at the right end of the filter row to clear the query
and filters and return to the first **View** entry. From Search, Tab reaches
**Clear All** while it is enabled. Focus returns to Search when the button
becomes disabled. Sort order and Details stay as they are. Leaving Recently
Played restores the previous library sort.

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

Choose **View > Show Details** to see the selected game's title, genre,
publisher, developer and chipset on the left and its artwork on the right.
A dash marks a missing detail. Artwork is centred and shrinks proportionally
to fit. Small images stay at their original size. A short window leaves less
space above and below the artwork. With **Settings > Remember my view**
enabled, GameRunWB remembers whether the pane was open when you quit.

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
   The info bar shows **Importing WHDLoad Database...** while the import runs.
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

If you sort archives into letter drawers from A to Z, you can also unpack
an archive straight into its letter drawer, so `A/Agony_v2.1_0960.lha`
gives this layout.

```text
Games:
  A/
    Agony/
      Agony.slave
```

When the drawer above the game drawer is a single letter from A to Z,
in either case, import first looks for a row that matches the path or
differs only in the install version, as above. If there is none, it looks
for rows with the same game drawer and `.slave` filename, ignoring case.
Import fills a missing detail when every matching row supplies the same
value. If the rows give different titles, the game keeps its discovered
title or your title edit. Give a release its own drawer as shown above
to match its specific row.

For a game such as `Games:0_9/3Demo/3Demo.slave`, import can also use a
row with the same game drawer and `.slave` filename, ignoring case. This
fallback requires the literal `0_9` parent, a game drawer starting with a
digit and exactly one matching database row. An exact installation match
takes precedence.

## Back up and restore game data

Rescanning keeps your edits and play history for games that stay in the
library. If a volume is offline or a scan is incomplete, GameRunWB keeps
entries it couldn’t check. **Removing a scan location or running a complete
scan after a game goes missing can remove its entry and your edits.** The
game files stay on disk.

### Moving scanned games to another drive

1. Before you move anything, choose **Library > Back Up Game Data...**
   and save `GameRunWB_Backup.csv`. Pick a new name to keep an earlier
   backup. This saves game data for the whole library, including hidden
   games. Copy the game drawers separately and keep the release drawer,
   game drawer and `.slave` names so restore can match them.
2. Check that the new volume is mounted and readable. In
   **Library > Game Locations...**, add the new location. Select the old
   one and choose **Remove Location...**. You get another chance to back
   up. Choose **Save & Scan** to apply the change. Removal affects games
   found only in the old location.
3. Once the games are back in the list, choose **Library > Restore Game Data...**
   and open your GameRunWB backup. The result tells you how many
   games were updated.

Restore matches games of the same kind by path first, ignoring case.
For a moved WHDLoad game, it then tries the release drawer, game drawer
and slave filename. Those names must identify exactly one remaining entry
on each side. Restore skips ambiguous matches and never adds games.

Standalone games match by path only. If you move a standalone executable,
keep its library entry and update **Game File:** in **Game > Launch Options...**
to carry its data over.

### Removing a standalone game

Choose **Library > Back Up Game Data...** first. Then select the game
and choose **Library > Remove Standalone Game...**. Confirm with **Remove**.
The entry and its data leave the library when the save succeeds. The
executable stays on disk. To recover the data, add the game again with its
original title and executable path, then choose **Library > Restore Game Data...**.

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
| `whd-launcher.prefs` | Settings | A readable copy in `ENVARC:`, otherwise the GameRunWB drawer |
| `preview.iff`, `igame.iff` | Optional screenshot or cover | Game drawer |
