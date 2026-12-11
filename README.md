# GameRunWB

Scan the drawers where your WHDLoad games and demos are installed, find a
title in GameRunWB, and double-click it to play from Workbench. GameRunWB
was inspired by iGame.

## Get started

You need **AmigaOS 3.2.2 or later** with its ReAction classes and Amiga LhA
to unpack the archive. Install WHDLoad separately with the `WHDLoad` command
in `C:`. [WHDLoad installation guide](https://whdload.de/docs/en/install.html)

1. Unpack `GameRunWB.lha` into a drawer you can write to.
2. Open the `GameRunWB` drawer created by extraction. On a 68020 or newer,
   double-click the **GameRunWB** icon. On a 68000, run `GameRunWB.000` from
   Shell. To use the icon on a 68000, see **Install and open GameRunWB** in the
   bundled guide.
3. Choose **Library > Scan for Games...** (Right Amiga+R). Use **Add
   Location...** to browse to a drawer or volume, or type a path, volume
   name, or assign in the requester's **Drawer** field. You can enter paths
   on offline volumes.
4. Choose **Save & Scan** to search the listed locations and their subdrawers.
   A message reports how many new games were added. Choose **OK** to return
   to the list. Scanned games leave the library when their location is
   removed or a complete scan finds their file missing. Their edits,
   favourites, Hidden setting and play history go with them. Games under
   offline locations stay in the library. Choose **Save Locations** to save
   an empty list and keep only manually added games in your library.
5. Double-click a title to play, choose **Game > Play**, or press Return or
   Enter while the game list is active.

## Set up WHDLoad games, artwork and metadata

If you already extracted your games, start at step 2. If GameRunWB already
lists them, go to step 5.

1. On your computer, use MrV2K’s WHDLoad Download Tool to download the
   Retroplay game archives you want. [WHDLoad Download Tool and releases](https://github.com/MrV2K/WHDLoad-Download-Tool)
2. Extract each archive into an outer drawer named after it, including its
   version and release number. Keep the inner drawers intact. For example,
   extract `AbandonedPlaces_v1.3_1000.lha` into
   `Games:AbandonedPlaces_v1.3_1000/`. Inside it you should find
   `AbandonedPlaces/AbandonedPlaces.slave`. The path identifies the exact release.
3. For optional artwork, pick an iGame covers or screenshots pack for your
   display. Copy the game's `igame.iff` next to its `.slave` file as
   `preview.iff`. Turn on **View > Show Details** to see it. GameRunWB tries
   the game's icon when the preview picture is unavailable. [Artwork packs](https://ftp2.grandis.nu/turran/FTP/Collection/Various/WHDLoad_Images/) · [Pack contents and filenames](https://ftp2.grandis.nu/turran/FTP/Collection/Various/WHDLoad_Images/ReadMe.txt)
4. Choose **Library > Scan for Games... > Add Location...** and select your
   games drawer. Choose **Save & Scan**, then dismiss the result with **OK**.
   One scan location covers the game drawers beneath it.
5. Save `WHDLoad_Database.csv` somewhere your Amiga can read. Choose
   **Library > Import Game Metadata...** and select the file. GameRunWB
   fills missing information for exact release matches, keeps your edits and
   reports how many games it updated. [Download the CSV](https://raw.githubusercontent.com/MrV2K/WHDLoad-Database/main/WHDLoad_Database.csv)

The import includes hidden scanned games. It keeps existing information and
fields you deliberately cleared. Use **Game > Edit Information...** for
individual changes. For example, Abandoned Places can keep your Publisher
and gain ArtGame as its Developer.

## Use your library

Live search in **Find Titles:** starts at two characters. Choose
**Library > Add Standalone Game...** to add a game or demo you can start
without WHDLoad. **Library > Remove Standalone Game...** removes the
selected manual entry and its saved details after confirmation. The
executable stays on disk.

Choose **GameRunWB > Open Guide** or press Help while the game list is active.
See **Find and play games** for filters and previews, **Edit Game Information**
for game details, favourites and hidden games, and **Game Launch Options** for
paths and tooltypes. The guide also covers settings, shortcuts, and
troubleshooting. [AmigaGuide source](assets/launcher.guide)

## Back up and restore game data

Game data is the information, Favourite and Hidden settings and play count
that GameRunWB keeps for each game in your library.

1. Choose **Library > Back Up Game Data...** and enter a new file name.
   GameRunWB saves every game, including hidden games, and reports how many it
   backed up. When you select a location in **Library > Scan for Games...**
   and choose **Remove**, a requester offers the same backup. **Back up...**
   takes the location off the dialog's list after the backup succeeds.
   **Remove without backup** takes it off the list at once, and **Cancel**
   keeps it. Neither choice changes your library until you choose
   **Save & Scan** or **Save Locations**.
2. Choose **Save & Scan** to apply the removal, or **Save Locations** after
   removing the last location. Scanned games found only in a removed location
   leave your library with their edits, favourites, Hidden setting and play
   count. Their files stay on disk. To remove a standalone entry, back up
   first with **Library > Back Up Game Data...**, then select the entry,
   choose **Library > Remove Standalone Game...** and confirm. The entry and
   its data leave your library at once, and the executable stays on disk.
3. Put a game back in the library first. Add its location again, or the new
   location of a moved game, and choose **Save & Scan**. For a standalone
   entry, choose **Library > Add Standalone Game...**, enter its
   **Game Title:** and the same executable path in **Game File:**, and choose
   **Add**.
4. Choose **Library > Restore Game Data...** and select the backup. The result
   reports how many games it updated.

Restore matches a game of the same kind at the same path, ignoring case. A
scanned game that moved can match by its release drawer, game drawer and slave
filename. After the exact path matches, this needs exactly one remaining game
in your library and exactly one remaining backup entry with those names.
Restore skips a game when it finds no match or more than one. A standalone
entry matches only at its saved path. Restore never adds games. It fills empty
fields, including a missing custom title, and keeps your current information
and fields you cleared on purpose. A field cleared in the backup is cleared
again only if it is still empty. Favourite and Hidden are on after Restore
when either the library or the backup has them, so an older backup can turn on
a setting you turned off. The higher play count is kept, and Recently Played
keeps its order. If the file is not a GameRunWB game data backup or cannot be
read in full, nothing changes.

A backup holds game data only, including each game's genre. It does not
include the genres file of genre suggestions, scan locations or settings.
**Library > Import Game Metadata...** is a separate command. It reads MrV2K's
WHDLoad Database CSV and fills missing information for scanned WHDLoad games.
It does not read GameRunWB backups.

## Library files

| File                 | Contents                                        | Location                      |
| -------------------- | ----------------------------------------------- | ----------------------------- |
| `gameslist.csv`      | Library, scan locations, game information and play history | GameRunWB drawer |
| `genres`             | Genre suggestions                               | GameRunWB drawer              |
| `whd-launcher.prefs` | Settings                                        | `ENVARC:` or GameRunWB drawer |
| `preview.iff`        | Optional screenshot                             | Game drawer                   |

To back up your setup, quit GameRunWB and copy `gameslist.csv`, `genres`, and
`whd-launcher.prefs`.
GameRunWB uses the preferences file in `ENVARC:` first when it exists.

Use **Game > Edit Information...** to change a game's title, genre,
publisher, developer, year, player count, or chipset. Clear Publisher and
Developer separately. Choose **Unspecified** to clear
Genre, Players, or Chipset. Players offers 1 through 12 and Chipset offers
OCS, ECS, and AGA. The choosers keep the game's saved value available if it
falls outside the offered choices. Rescanning keeps your edits, favourites,
Hidden preferences and play history for games that stay in the library. A
game found again after it left the library returns as a new game.
The main Genre filter lists genres assigned to games in your library.
Clear an edited or imported title to return to the name found by the scan.
New WHDLoad games get readable titles from their containing drawers, for
example `FastLane` becomes **Fast Lane**. When slaves in one drawer would
share a title, new entries use distinct names embedded in the slaves where
available, then readable names from the slave filenames. The list adds a
number if titles still match. Rescans keep saved titles.

Use **GameRunWB > Settings...** to choose **Show Details** and the **Preview Area**.
Artwork is centered at its original size when it fits and reduced proportionally
when the available area is smaller.
**Save** applies the changes and remembers them for the next launch.
**View > Show Details** switches the pane for the current session.

## Technical details

The LhA contains both CPU builds and a native AmigaGuide.

### Build from source

You need Make, a host C99 compiler, Python 3.9 or later, and Docker for the
pinned GCC cross-compiler. Run `make test` for the host tests and
`make package` to build both executables and write `build/GameRunWB.lha`
and its input manifest. [Build and test instructions](CONTRIBUTING.md)

## Credits and license

GameRunWB is by Giannis Koutsaftakis. The packaged guide lists draft translation
credits. See the
[catalog documentation](assets/catalogs/independent/README.md) for draft
credits and the review required before a catalog can ship.

Copyright 2005-2025 Emmanuel Vasilakis and contributors.
Copyright 2026 Giannis Koutsaftakis and contributors.

The Workbench icon was made for GameRunWB. Its source is described in the
[artwork notes](assets/artwork/README.md).

The bundled `genres` file contains 143 genre labels from MrV2K's standalone
WHDLoad Database CSV. [Pinned CSV revision](https://github.com/MrV2K/WHDLoad-Database/blob/0b3ae90f3bb9dcd2e35773c8d2525ad4957e928f/WHDLoad_Database.csv)

GameRunWB is licensed under the
[GNU General Public License, version 3 or later](LICENSE).
