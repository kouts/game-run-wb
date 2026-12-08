# GameRunWB artwork

The original preview placeholder and the Workbench icon were made for GameRunWB in
November 2026.

## Historical preview placeholder

The [editable preview source](historical-preview-source.png) was used to
create the [historical preview fixture](../../tests/winuae/fixtures/historical-preview.iff).
The joystick design came from an image generator working from a brief for
original 16-bit-style pixel art with a play symbol, restrained blue and teal
colors, and a flat dark background.

The image is resized to 160 × 128, reduced to 16 colors, and saved
as an eight-plane ILBM with ByteRun1 compression so the Amiga picture
datatype can load it.

## Workbench icon

[make-icon.py](make-icon.py) draws the icon from original pixel shapes and
writes a classic Workbench tool icon with separate 40 × 32 normal and
selected images. To regenerate `assets/launcher.info`, run
`python3 assets/artwork/make-icon.py` from the repository root.
