"""Generate both 46 × 46 Cherry Workbench tool icons."""

from pathlib import Path
from struct import pack

WIDTH, HEIGHT = 46, 46
PALETTE = {
    '.': 'aaaaaa', '#': '000000', 'W': 'ffffff', 'L': 'e0e4f0',
    'S': '838ba9', 'N': '202043', 'B': '3353ba', 'Y': 'ffdf36',
    'O': 'ff8d16', 'R': 'f32836', 'P': 'ff9283', 'H': 'a00932',
}


def read_pair(block, symbols):
    rows = [line.split() for line in block.splitlines()]
    if len(rows) != HEIGHT or any([len(s) for s in row] != [WIDTH, WIDTH] for row in rows):
        raise ValueError(f'Expected two {WIDTH} x {HEIGHT} images side by side')
    return [[bytes(symbols.index(c) for c in line) for line in state]
            for state in zip(*rows)]


def encode_image(image):
    header = pack('>hhhhhIBBI', 0, 0, WIDTH, HEIGHT, 2, 1, 3, 0, 0)
    # Workbench stores each bitplane separately, with word-aligned rows.
    row_bytes = ((WIDTH + 15) // 16) * 2
    padding = row_bytes * 8 - WIDTH
    bitmap = bytearray()
    for plane in range(2):
        for row in image:
            word = 0
            for pen in row:
                word = (word << 1) | ((pen >> plane) & 1)
            bitmap.extend((word << padding).to_bytes(row_bytes, 'big'))
    return header + bytes(bitmap)


def classic_icon(images):
    disk_object = pack('>HH', 0xE310, 1)
    disk_object += pack('>IhhhhHHHIIIIIHI', 0, 0, 0, WIDTH, HEIGHT, 6, 1, 1,
                        1, 1, 0, 0, 0, 0, 1)
    disk_object += pack('>BxIIiiIII', 3, 0, 0, -2147483648, -2147483648, 0, 0, 32768)
    assert len(disk_object) == 78
    return disk_object + b''.join(map(encode_image, images))


def chunk(name, data):
    return name + pack('>I', len(data)) + data + bytes(len(data) % 2)


def coloricon_extension(images):
    palette = bytes.fromhex(''.join(PALETTE.values()))
    # Frameless, square pixels. FACE and IMAG store counts minus one.
    face = pack('>BBBBH', WIDTH - 1, HEIGHT - 1, 1, 0x11, len(palette) - 1)
    form = b'ICON' + chunk(b'FACE', face)
    for image in images:
        # Transparent index 0, uncompressed indices followed by RGB triples.
        data = b''.join(image)
        header = pack('>6BHH', 0, len(PALETTE) - 1, 3, 0, 0, 4,
                      len(data) - 1, len(palette) - 1)
        form += chunk(b'IMAG', header + data + palette)
    return chunk(b'FORM', form)


if __name__ == '__main__':
    artwork = Path(__file__).resolve().parent
    colour, planar = (artwork / 'cherry.txt').read_text(encoding='ascii').strip().split('\n\n')
    classic = classic_icon(read_pair(planar, '.#WK'))
    extension = coloricon_extension(read_pair(colour, list(PALETTE)))
    (artwork.parent / 'launcher-000.info').write_bytes(classic)
    (artwork.parent / 'launcher-020.info').write_bytes(classic + extension)
