<h1>
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/artwork/brand/gamerunwb-dark.png">
    <img src="assets/artwork/brand/gamerunwb.png" alt="GameRunWB" width="384">
  </picture>
</h1>

GameRunWB is a lightweight WHDLoad launcher for classic Amigas running
**AmigaOS 3.2.2 or later**. Browse and play your games and demos from
Workbench.

![GameRunWB on Workbench with Arkanoid selected, game details on the left and cover art on the right](assets/artwork/game-run-wb.png)

I built GameRunWB because I wanted a launcher that felt at home on
Workbench and used the libraries already supplied with AmigaOS. It had
to open my library quickly, make search feel responsive, and let me
browse and launch games from the keyboard.

## Features

- **Fast scans and quick startup.** GameRunWB opens your saved library
  without rescanning your games.
- **No external library dependencies.** The launcher uses only the libraries
  supplied with AmigaOS. No MUI required.
- **One library.** Browse WHDLoad and standalone games together, with
  favourites and play history.
- **Search and filters.** Search by title and filter by genre or chipset.
- **Keyboard-friendly browsing.** Tab to Search and press Return to
  filter the list. The cursor stays in Search, so you can keep typing or
  press Down to select a game and Return to play.
- **Game artwork.** Browse [screenshots and covers](docs/library-guide.md#screenshots-and-covers)
  as you move through the list.
- **Joystick support.** Browse with a joystick or joypad in port 2 and
  press fire to play.
- **Small executables.** The 68000 and 68020 builds are each under 50 KB
  unpacked.

## Set up WHDLoad games on your Amiga

1. **Install WHDLoad.** Unpack the WHDLoad User package on your Amiga and
   run its installer. Check that `WHDLoad` is in `C:`.
   [WHDLoad downloads](https://www.whdload.de/) ·
   [Installation instructions](https://whdload.de/docs/en/install.html) ·
   [Game requirements](https://whdload.de/docs/en/need.html)
2. **Download WHDLoad games.** On Windows, use
   [MrV2K’s WHDLoad Download Tool](https://github.com/MrV2K/WHDLoad-Download-Tool/releases)
   to download Retroplay game archives. For artwork, get an
   [iGame screenshot or cover pack](https://ftp2.grandis.nu/turran/FTP/Collection/Various/WHDLoad_Images/).
   For game details, save
   [`WHDLoad_Database.csv`](https://raw.githubusercontent.com/MrV2K/WHDLoad-Database/main/WHDLoad_Database.csv).
3. **Transfer and unpack.** Get `GameRunWB.lha` from the
   [GameRunWB releases page](https://github.com/kouts/game-run-wb/releases).
   Copy it, the game archives and any artwork or CSV files to your Amiga
   via a storage card or shared drawer in WinUAE. Unpack the full game
   archives, including their icons.
   For CSV import, name each outer drawer after its archive without the
   extension, as shown for `AbandonedPlaces_v1.3_1000.lha`. If you sort
   archives into letter drawers from A to Z, you can also unpack one straight
   into its letter drawer, as shown for `Agony_v2.1_0960.lha`. If no row
   matches the installation, import fills in missing details that all
   database rows with that game drawer and `.slave` agree on. Games in `0_9`
   can use a single matching row when their game drawer starts with a digit.
   To add artwork, unpack the image pack and put each `igame.iff` beside its
   game’s `.slave`.

   ```text
   Games:
     AbandonedPlaces_v1.3_1000/
       AbandonedPlaces/
         AbandonedPlaces.slave
         AbandonedPlaces.info
         igame.iff
     A/
       Agony/
         Agony.slave
         Agony.info
   ```

4. **Install GameRunWB and scan.** Use LhA to unpack `GameRunWB.lha`
   into a writable location. Open the **GameRunWB** drawer on Workbench and
   double-click **GameRunWB** on a 68020 or newer, or **GameRunWB.000** on a
   68000. In **Library > Game Locations...**, choose **Add Location...**
   and select your games drawer or volume. Choose **Save & Scan**, then
   **OK** when the scan finishes.
5. **Import game details (optional).** Choose **Library > Import WHDLoad Database...**
   and open `WHDLoad_Database.csv` to fill in missing details such as
   genre and publisher.
   [How GameRunWB matches games to the database](docs/library-guide.md#how-gamerunwb-recognises-a-release)
6. **Browse and play.** Find a game with Search or the filters. Double-click
   it to play, or select it and press Return or fire on a joystick in port 2.
   If the Details pane is closed, choose **View > Show Details** to see
   the game’s artwork and details.

For keyboard controls, launch options and backups, see the
[GameRunWB library guide](docs/library-guide.md) or press **Help** while
browsing on the Amiga.

## Credits and license

Copyright 2026 Giannis Koutsaftakis and contributors.
GameRunWB’s code and documentation are available under the [MIT License](LICENSE).
Third-party game artwork in the screenshot is subject to its own copyright.

I used [iGame](https://github.com/MrZammler/iGame) for years before
building GameRunWB. Thanks to the iGame team for the inspiration.

The bundled genre list uses labels from [MrV2K’s WHDLoad Database CSV](https://github.com/MrV2K/WHDLoad-Database/blob/0b3ae90f3bb9dcd2e35773c8d2525ad4957e928f/WHDLoad_Database.csv).
