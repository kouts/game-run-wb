"""Write the original two-state GameLaunch Workbench tool icon."""

from pathlib import Path
from struct import pack

WIDTH, HEIGHT = 40, 32

def pixels(selected):
    # The four Workbench pens are background, text, highlight, and detail.
    image = [bytearray(WIDTH) for _ in range(HEIGHT)]
    def box(x1, y1, x2, y2, pen):
        for y in range(y1, y2 + 1):
            image[y][x1:x2 + 1] = bytes([pen]) * (x2 - x1 + 1)

    # A sloping joystick base and a front-facing Play symbol.
    box(8, 19, 31, 29, 1)
    box(6, 22, 33, 28, 1)
    box(9, 20, 30, 26, 2 if selected else 3)
    box(7, 23, 32, 27, 3 if selected else 2)
    box(9, 26, 30, 28, 3)
    box(10, 25, 29, 27, 2 if selected else 3)
    for dy, length in enumerate((1, 3, 5, 3, 1)):
        box(18, 23 + dy, 17 + length, 23 + dy, 1)
    box(26, 21, 28, 22, 1)
    box(16, 8, 19, 21, 1)
    box(17, 12, 17, 19, 2)
    # The joystick ball is inked separately from the recessed shaft.
    for y in range(3, 14):
        for x in range(11, 24):
            d = (x - 17) ** 2 + (y - 8) ** 2
            if d <= 27:
                image[y][x] = 1 if d > 17 else (2 if selected else 3)
    box(15, 5, 17, 6, 2)
    return image

def encode_image(selected):
    image = pixels(selected)
    header = pack('>hhhhhIBBI', 0, 0, WIDTH, HEIGHT, 2, 1, 3, 0, 0)
    bitmap = bytearray()
    for plane in range(2):
        for row in image:
            word = 0
            for pen in row:
                word = (word << 1) | ((pen >> plane) & 1)
            bitmap.extend((word << 8).to_bytes(6, 'big'))
    return header + bytes(bitmap)

disk_object = pack('>HH', 0xE310, 1)
disk_object += pack('>IhhhhHHHIIIIIHI', 0, 0, 0, WIDTH, HEIGHT, 6, 1, 1,
                    1, 1, 0, 0, 0, 0, 1)
disk_object += pack('>BxIIiiIII', 3, 0, 0, -2147483648, -2147483648, 0, 0, 32768)
assert len(disk_object) == 78
output = Path(__file__).resolve().parent.parent / 'GameLaunch.info'
output.write_bytes(disk_object + encode_image(False) + encode_image(True))
