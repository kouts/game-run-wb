# GameRunWB artwork

The [logo and wordmark](brand/README.md) are available for light and dark backgrounds.

## Workbench icons

Both Cherry Workbench tool icons use 46 × 46 normal and selected images.
The joystick tips right and the fire button depresses on selection. The
silver base stays fixed. The classic ball stays blue with the standard
Workbench pens. Its white highlight grows slightly on selection.

- **GameRunWB (68020)** uses [launcher-020.info](../launcher-020.info).
  This native ColorIcon adds two palette-mapped images to the classic icon.
- **GameRunWB.000 (68000)** uses [launcher-000.info](../launcher-000.info).
  Its two planar images also serve as the 68020 fallback.

Run `python3 assets/artwork/make-icon.py` from the repository root to
regenerate both files. The [pixel grids](cherry.txt) have the normal state
on the left and the selected state on the right. The first pair uses the
colour palette in [make-icon.py](make-icon.py), with a transparent dot.
In the second pair, `. # W K` map to Workbench pens 0, 1, 2 and 3.

The original 40 × 32 [launcher.info](../launcher.info) remains available
for test fixtures. The release and local test drawer use the two Cherry
files above.
