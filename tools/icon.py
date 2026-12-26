"""Makes assets/blood-player.res, the icon inside the Windows program. Needs nothing but Python.

    python tools/icon.py

The icon is the visualizer's bars, as in web/www/icon.svg, drawn on whole pixels at each size Windows asks for.
"""
import struct
import zlib
from pathlib import Path

SIZES = (16, 20, 24, 32, 40, 48, 64, 256)
GROUND, RED = (0x0A, 0x0A, 0x0A, 255), (0xDC, 0x1F, 0x3A, 255)
# Left, top, right and bottom of each bar on a grid of 16.
BARS = ((2, 9, 4, 13), (5, 5, 7, 13), (8, 2, 10, 13), (11, 7, 13, 13))


def draw(size):
    """Rows of (r, g, b, a), top first."""
    rows = [[GROUND] * size for _ in range(size)]
    for bar in BARS:
        left, top, right, bottom = (round(edge * size / 16) for edge in bar)
        for row in rows[top:bottom]:
            row[left:right] = [RED] * (right - left)
    return rows


def png(size, rows):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))

    raw = b"".join(b"\0" + bytes(v for pixel in row for v in pixel) for row in rows)
    head = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", head) + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b"")


def bitmap(size, rows):
    head = struct.pack("<IiiHHIIiiII", 40, size, size * 2, 1, 32, 0, 0, 0, 0, 0, 0)
    pixels = b"".join(bytes((b, g, r, a)) for row in reversed(rows) for r, g, b, a in row)
    return head + pixels + bytes((size + 31) // 32 * 4 * size)  # the old mask, unused beside alpha


def resource(kind, name, data):
    head = struct.pack("<IIHHHHIHHII", len(data), 32, 0xFFFF, kind, 0xFFFF, name, 0, 0x1030, 0, 0, 0)
    return head + data + bytes(-len(data) % 4)


ICON, GROUP = 3, 14
out = struct.pack("<IIHHHHIHHII", 0, 32, 0xFFFF, 0, 0xFFFF, 0, 0, 0, 0, 0, 0)  # says that this is a 32-bit file
group = struct.pack("<HHH", 0, 1, len(SIZES))
for at, size in enumerate(SIZES, 1):
    rows = draw(size)
    image = png(size, rows) if size == 256 else bitmap(size, rows)
    out += resource(ICON, at, image)
    group += struct.pack("<BBBBHHIH", size % 256, size % 256, 0, 0, 1, 32, len(image), at)
out += resource(GROUP, 1, group)
path = Path(__file__).parent.parent / "assets/blood-player.res"
path.write_bytes(out)
print(path.name, len(out), "bytes")
