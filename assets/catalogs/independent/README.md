# GameLaunch messages and translations

`messages.en.json` holds the English fallback, explicit numeric IDs, ordered
C printf arguments, and translator context. Keep existing IDs when editing or
reordering entries. Give new keys unused IDs and reserve retired IDs. Change
`catalog_version` when a catalog's ID or format contract becomes incompatible.
The native binary requires that exact version. Keep English display text in
printable ASCII for Workbench fonts. Use `{app_name}` where a public message
names the application; the builder expands it from the product configuration.

IDs 10021 and 10045 are reserved for the retired Hide Details and Play
footer buttons. ID 10087 is reserved for the retired Settings menu heading.
ID 10048 is reserved for the retired Launch File caption.
IDs 10080, 10093, and 10101 are reserved for the retired Scan Drawers menu
item, direct scan picker title, and startup scan drawer error.
IDs 10117 and 10127 are reserved for the retired preview visibility and
metadata title checkboxes.

Start with `translation.example.json` and use the keys and context in the
English source. Save translations as UTF-8 JSON, with the language key from
`languages.json`. Enter translator and reviewer credits before adding a
translation to the release inputs. Leave a key out or set its value to
`null` to use the English fallback. Copy format arguments in the recorded order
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
working copy from the repository root using the pinned VBCC image. The example
expects the draft at `build/french.json` with at least one translated key.

```sh
./scripts/run-vbcc.sh "$PWD" python3 scripts/build-catalog.py catalog \
    build/french.json build/draft-catalogs/french/GameLaunch.catalog
```

For a reviewed translation, use its language key for its filename in
`assets/catalogs/independent/translations/`, for example `french.json`.
`make test` validates these release inputs. `make package` builds and stages
their native catalogs under `Catalogs/<Workbench language>/`. Verify the archive
and the resulting menu and requester layout with the intended Workbench locale
and font.

## GameLaunch translation drafts

`drafts/` holds six translations of the GameLaunch English messages. Each JSON
file records its translator and wording reviewer.

| Drafts | Translator | Wording reviewer for native validation |
| --- | --- | --- |
| French and German | Codex (OpenAI), Facade agent #a929 | Codex (OpenAI), Facade agent #a932 |
| Greek, Italian, Portuguese, and Turkish | Codex (OpenAI), Facade agent #a954 | Codex (OpenAI), Facade agent #a957 |

Build a draft-only package from a disposable source copy with
`make -f Makefile.docker release-native translation_dir=assets/catalogs/independent/drafts`
inside the pinned VBCC image. Keep its `GameLaunch.lha.manifest.json` alongside
the archive for exact package checks. Move sources to `translations/` after
native locale checks and maintainer approval.

## Historical catalog credits

The original catalog credits name Amiguy (French), Martin Cornelius (German),
George Sokianos (Greek), Samir Hawamdeh (Italian), Pedro Cotter (Portuguese),
and Serkan Dursun (Turkish). Jens Maus authored the former catalog converter.
The [GameLaunch guide](../../GameLaunch.guide) lists the contributor credits.
