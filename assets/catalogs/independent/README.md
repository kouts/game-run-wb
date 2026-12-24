# GameRunWB messages and translations

## Translate GameRunWB

Copy [translation.example.json](translation.example.json) and use the keys
and context in [messages.en.json](messages.en.json). Save the translation as
UTF-8 JSON with the language key from [languages.json](languages.json). Leave
a key out or set it to `null` to use the English fallback. Copy format arguments in the recorded order
and keep their exact conversions (`%s`, `%d`, `%ld`). Use `%%` for a literal
percent in formatted text. Plain labels have no percent directives. A
requester button label represents a single button and omits the `|` separator.

End field captions with a colon, using the spacing customary for the
language. Use a colon between a caption and its value in display lines.
Keep checkboxes, section headings, and action labels free of trailing colons.

`languages.json` gives each language's Workbench drawer name, target encoding,
and FlexCat code set. French, German, Italian, and Portuguese use ISO-8859-1
(code set 4). Greek uses ISO-8859-7 (10) and Turkish uses ISO-8859-9 (12).
AmigaOS 3.2.2 locale catalogs use CSET 0 for default ISO-8859-1, CSET 5 for
ISO-8859-2, and CSET 2104 for Russian Amiga-1251. The builder emits explicit
CSET metadata for these locale catalogs. Its Amiga-1251 encoder maps Euro,
Numero Sign, Russian Cyrillic, and ё/Ё at their registered byte positions.
Latin-1 characters that collide with those positions, and characters absent
from the mapping, are rejected instead of being silently changed to another
glyph.
The builder strictly encodes the message and drawer bytes before calling
FlexCat. Preserve meaningful trailing ellipses and spaces where FlexCat expects
them. A warning fails the catalog build.

Keep working copies outside `assets/catalogs/independent/translations/`. Build a
working copy from the repository root using the pinned build image. The example
expects the draft at `build/french.json` with at least one translated key.

```sh
./scripts/run-toolchain.sh "$PWD" python3 scripts/build-catalog.py catalog \
    build/french.json build/draft-catalogs/french/GameRunWB.catalog
```

Record the translator and reviewer in the JSON. For native locale checks,
see [the draft workflow](#draft-workflow). After
those checks and maintainer approval, move the JSON to
`assets/catalogs/independent/translations/` with the language key as its
filename, for example `french.json`.
`make test` validates the release inputs. `make package` builds and stages
their native catalogs under `Catalogs/<Workbench language>/`. Verify the archive
and the menu and requester layout with the intended Workbench locale and font.

## Catalog contract

`messages.en.json` holds the English fallback, explicit numeric IDs, ordered
C printf arguments, and translator context. Keep existing IDs when editing or
reordering entries. Give new keys unused IDs and reserve retired IDs. Change
`catalog_version` when a catalog's ID or format contract becomes incompatible.
The native binary requires that exact version. Keep English display text in
printable ASCII for Workbench fonts. Use `{app_name}` where a public message
names the application; the builder expands it from the product configuration.

The generated executable header starts the English fallback pool with
a table of 16 frequent printable bytes. Control bytes are read from
the same stream as data bytes, most significant bit first. Fetch a
new control byte only when the next bit is needed. A zero bit selects
a four-bit table index. A one bit consumes a data byte. Values below
128 are literal ASCII. For larger values, the low seven bits hold
the low part of a backward distance minus one. Two positive integers
follow in the control bits, using interleaved Elias gamma coding.
They give the high part of that distance plus one and the copy length
minus two. The encoder minimizes the bit count for this table using
distances up to 4,096 bytes and lengths from 3 to 34. Copy forward
to allow overlap and stop at the decoded pool size. Workbench catalogs
use the external IDs and native FlexCat format.

IDs 10021 and 10045 are reserved for the retired Hide Details and Play
footer buttons. ID 10087 is reserved for the retired Settings menu heading.
ID 10048 is reserved for the retired Launch File caption.
IDs 10018, 10020, 10022, and 10024 are reserved for the retired Chipset, Genre,
Players, and Year details formats. Details lines use the editor captions.
IDs 10080, 10093, 10097, and 10101 are reserved for the retired Scan Drawers
menu item, direct scan picker title, dismissal button, and startup scan drawer
error.
IDs 10117 and 10127 are reserved for retired Settings checkboxes.
IDs 10110, 10116, 10118 through 10122, and 10154 are reserved for the
retired preview size controls and validation message.
IDs 10015 through 10017, 10063, and 10136 are reserved for retired menu
and library captions.
IDs 10096, 10099, 10100, 10104, and 10142 are reserved for the old scan status
and actions. IDs 10108, 10114, and 10128 through 10131 are reserved for the
retired session-only Settings action and title source controls.
IDs 10086, 10109, 10112, 10113, 10115, 10124 through 10126, and 10133 are
reserved for the retired Settings window, its menu item and its controls.
ID 10074 is reserved for the retired Most Played view and ID 10078 for the
retired hidden-only View menu command. IDs 10036 and 10038 are reserved for
the retired Favourite and Hidden checkboxes in the game editor.

## Package translations and draft workflow

`translations/` contains the 15 catalogs selected for the default package. The
six original catalogs retain their recorded translator and wording-reviewer
credits:

| Languages | Translator | Wording reviewer |
| --- | --- | --- |
| French and German | Codex (OpenAI), Facade agent #a929 | Codex (OpenAI), Facade agent #a932 |
| Greek, Italian, Portuguese, and Turkish | Codex (OpenAI), Facade agent #a954 | Codex (OpenAI), Facade agent #a957 |

The Czech, Danish, Dutch, Norwegian, Polish, Russian, Serbian, Spanish, and
Swedish translations were machine-assisted first drafts generated by Codex
(OpenAI) with Google Translate. Codex Sol 6.2 High independently reviewed
their wording against the English source and official Workbench terminology.
Giannis Koutsaftakis approved their inclusion in the default package.

The official AmigaOS 3.2.2 Serbian locale supplies `srpski` and CSET 0.
`amiga-serbian` uses the custom bytes rendered with the external SrpskiWB v1.1
TopazSrpski bitmap. Č/Ć/Đ/Š/Ž map to C0–C4 and č/ć/đ/š/ž to E0–E4. The
encoder rejects colliding Latin-1 characters. The Serbian catalog requires a
font with this matching glyph map. The verified font is from the separate
1998 ATO Serbian package [SrpskiWB v1.1](https://aminet.net/misc/misc/SrpskiWB.lha),
SHA-256 `f952f3921bcfd68cf2fa771108bae0ac1b4c4068d6785b68a2a25e63991b9633`.

For a Serbian Workbench setup, extract the font descriptor to
`FONTS:TopazSrpski.font` and the size-8 bitmap file to `FONTS:TopazSrpski/8`.
Use the official locale files and select Serbian in Locale preferences. In
`Prefs/Font`, set `Screen Text` and `System Default Text` to `TopazSrpski`
size 8, save, reopen Workbench if required, then relaunch GameRunWB. Leave the
user's `Workbench Icon Text` setting unchanged. The font files are supplied
separately from GameRunWB.

The original AmigaOS 3.2.2 PAL test staged one `ENVARC:Sys/font.prefs` using
the 518-byte official `Font-RU.prefs` preset as a template. It preserved the
template's `FP_WBFONT` record (type 0) and set the `FP_SYSFONT` and
`FP_SCREENFONT` records (types 1 and 2) to `TopazSrpski.font`, size 8, with
flags `0x42` (`FPF_DISKFONT | FPF_DESIGNED`). The main window, Settings, Scan
for Games, Edit Information and the standalone removal requester used
`TopazSrpski.font` size 8 in the native captures. The Russian catalog uses
Amiga-1251 and needs the locale's `topaz_Amiga-1251` font replacement for a
complete Cyrillic display.

## Draft workflow

Keep new working copies outside `assets/catalogs/independent/translations/`,
for example at `build/french.json`. Record the translator, the actual reviewer, and the scope of each review. Build
an individual working catalog with the pinned image using the command above.
For a full package candidate, use a disposable source copy and a temporary
`translation_dir` containing the complete candidate set. Validate its
reviewed-file metadata and archive before changing the tracked
`translations/` set. Promote a working JSON there only after independent review
and maintainer approval, updating its reviewer attribution to describe the
review and acceptance accurately. `make test` validates every checked-in
translation. `make package` includes exactly those inputs under
`Catalogs/<Workbench language>/`. Keep the matching `.lha.manifest.json` with
the archive used for exact package checks.

## Historical catalog credits

The original catalog credits name Amiguy (French), Martin Cornelius (German),
George Sokianos (Greek), Samir Hawamdeh (Italian), Pedro Cotter (Portuguese),
and Serkan Dursun (Turkish). Jens Maus authored the former catalog converter.
The [contributor notes](../../../CONTRIBUTING.md#historical-attribution) list the historical contributor credits.
