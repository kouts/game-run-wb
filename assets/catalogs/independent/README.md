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
see [the draft package instructions](#gamerunwb-translation-drafts). After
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
IDs 10080, 10093, and 10101 are reserved for the retired Scan Drawers menu
item, direct scan picker title, and startup scan drawer error.
IDs 10117 and 10127 are reserved for retired Settings checkboxes.
IDs 10015 through 10017, 10063, and 10136 are reserved for retired menu
and library captions.
IDs 10096, 10099, 10100, 10104, and 10142 are reserved for the old scan status
and actions. IDs 10108, 10114, and 10128 through 10131 are reserved for the
retired session-only Settings action and title source controls.

## GameRunWB translation drafts

`drafts/` holds six translations of the GameRunWB English messages. Each JSON
file records its translator and wording reviewer.

| Drafts | Translator | Wording reviewer for native validation |
| --- | --- | --- |
| French and German | Codex (OpenAI), Facade agent #a929 | Codex (OpenAI), Facade agent #a932 |
| Greek, Italian, Portuguese, and Turkish | Codex (OpenAI), Facade agent #a954 | Codex (OpenAI), Facade agent #a957 |

To test your working translation in a package, copy it into
`assets/catalogs/independent/drafts/` in a disposable source copy. Use the
language key as its filename, for example `french.json`. Build the package with
`make -f Makefile.docker release-native translation_dir=assets/catalogs/independent/drafts`
inside the pinned GCC image. Keep the matching `.lha.manifest.json` alongside
the archive for exact package checks.

## Historical catalog credits

The original catalog credits name Amiguy (French), Martin Cornelius (German),
George Sokianos (Greek), Samir Hawamdeh (Italian), Pedro Cotter (Portuguese),
and Serkan Dursun (Turkish). Jens Maus authored the former catalog converter.
The [contributor notes](../../../CONTRIBUTING.md#historical-attribution) list the historical contributor credits.
