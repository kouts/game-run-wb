# GameLaunch artwork

The default screenshot and the Workbench icon were made for GameLaunch in
November 2026.

## Default screenshot

`GameLaunch-fallback-source.png` is the editable source for
`../GameLaunch.iff`. GameLaunch first looks for a screenshot in the game's
drawer, then tries the game's icon, and shows this picture when it finds
neither. The joystick design came from an image generator,
working from a brief for original 16-bit-style pixel art with a play
symbol, restrained blue and teal colors, and a flat dark background.

The shipped file is resized to 160 × 128, reduced to 16 colors, and saved
as an eight-plane ILBM with ByteRun1 compression so the Amiga picture
datatype can load it.

## Workbench icon

`make-icon.py` draws the icon from original pixel shapes and writes a
classic Workbench tool icon with separate 40 × 32 normal and selected
images. To regenerate `assets/GameLaunch.info`, run
`python3 assets/artwork/make-icon.py`.
