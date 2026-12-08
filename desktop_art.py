"""Small raster UI skins and line icons, rendered once per desktop theme."""

import base64
from math import hypot, sqrt
import struct
import tkinter as tk
import zlib


def rgb(hex_color):
    return tuple(int(hex_color[index:index + 2], 16) for index in (1, 3, 5))


def photo(root, width, height, rows, existing=None):
    def chunk(kind, content):
        return struct.pack(">I", len(content)) + kind + content + struct.pack(">I", zlib.crc32(kind + content))

    pixels = b"".join(b"\0" + bytes(row) for row in rows)
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(pixels)) + chunk(b"IEND", b""))
    encoded = base64.b64encode(png)
    if existing is not None:
        existing.configure(data=encoded, width=width, height=height, format="png")
        return existing
    return tk.PhotoImage(master=root, data=encoded, format="png")


def skin(root, first, second, outline, radius, size=None, existing=None):
    start, end, edge = rgb(first), rgb(second), rgb(outline)
    width, height = size or (radius * 2 + 25, radius * 2 + 5)
    rows = []
    for y in range(height):
        row = []
        for x in range(width):
            dx = max(radius - x - 0.5, x - (width - radius - 0.5), 0)
            dy = max(radius - y - 0.5, y - (height - radius - 0.5), 0)
            distance = hypot(dx, dy)
            alpha = max(0.0, min(1.0, radius + 0.3 - distance))
            ratio = 0.86 * x / (width - 1) + 0.14 * y / (height - 1)
            color = tuple(round(left + (right - left) * ratio) for left, right in zip(start, end))
            border = max(0.0, min(1.0, distance - radius + 1.1))
            row.extend(round(channel * (1 - border) + stroke * border) for channel, stroke in zip(color, edge))
            row.append(round(alpha * 255))
        rows.append(row)
    return photo(root, width, height, rows, existing)


# Each stroke is a polyline on a 24 by 24 grid. The UI only recolors or scales these glyphs.
ICONS = {
    "folder": (((3, 7), (10, 7), (12, 10), (21, 10), (21, 20), (3, 20), (3, 7)),),
    "tools": (((14, 3), (11, 6), (12, 10), (5, 17), (5, 20), (8, 20), (15, 13),
               (19, 13), (21, 10), (17, 10), (14, 7), (14, 3)),),
    "clock": (((12, 3), (17, 4), (20, 8), (21, 12), (20, 16), (17, 20), (12, 21),
               (7, 20), (4, 16), (3, 12), (4, 8), (7, 4), (12, 3)),
              ((12, 7), (12, 12), (16, 14))),
    "settings": (((12, 3), (15, 5), (18, 5), (19, 8), (21, 10), (21, 14), (19, 16),
                  (18, 19), (15, 19), (12, 21), (9, 19), (6, 19), (5, 16), (3, 14),
                  (3, 10), (5, 8), (6, 5), (9, 5), (12, 3)),
                 ((12, 9), (15, 12), (12, 15), (9, 12), (12, 9))),
    "link": (((13, 6), (16, 3), (19, 3), (21, 5), (21, 8), (15, 14), (12, 14)),
             ((11, 18), (8, 21), (5, 21), (3, 19), (3, 16), (9, 10), (12, 10)),
             ((8, 16), (16, 8))),
    "layers": (((3, 8), (12, 3), (21, 8), (12, 13), (3, 8)),
               ((3, 13), (12, 18), (21, 13)), ((3, 17), (12, 22), (21, 17))),
    "package": (((12, 3), (21, 8), (21, 17), (12, 22), (3, 17), (3, 8), (12, 3)),
                ((3, 8), (12, 13), (21, 8)), ((12, 13), (12, 22)), ((7, 6), (16, 11))),
    "terminal": (((3, 4), (21, 4), (21, 20), (3, 20), (3, 4)),
                 ((7, 8), (11, 12), (7, 16)), ((14, 16), (18, 16))),
    "code": (((9, 6), (3, 12), (9, 18)), ((15, 6), (21, 12), (15, 18))),
    "file": (((6, 3), (14, 3), (19, 8), (19, 21), (6, 21), (6, 3)), ((14, 3), (14, 8), (19, 8))),
    "copy": (((9, 7), (20, 7), (20, 21), (9, 21), (9, 7)), ((16, 3), (4, 3), (4, 17), (7, 17))),
    "external": (((11, 4), (5, 4), (5, 20), (20, 20), (20, 13)),
                 ((14, 4), (20, 4), (20, 10)), ((20, 4), (11, 13))),
    "sun": (((12, 7), (15, 8), (17, 12), (15, 16), (12, 17), (9, 16), (7, 12), (9, 8), (12, 7)),
            ((12, 2), (12, 4)), ((12, 20), (12, 22)), ((2, 12), (4, 12)), ((20, 12), (22, 12)),
            ((5, 5), (6, 6)), ((18, 18), (19, 19)), ((5, 19), (6, 18)), ((18, 6), (19, 5))),
    "moon": (((19, 15), (15, 16), (11, 14), (8, 10), (9, 5), (6, 6), (3, 10), (3, 15),
             (6, 19), (11, 21), (16, 19), (19, 15)),),
    "check": (((4, 12), (9, 17), (20, 6)),),
    "rocket": (((8, 16), (7, 12), (14, 5), (20, 4), (19, 10), (12, 17), (8, 16)),
               ((7, 12), (4, 13), (3, 17), (7, 16)), ((12, 17), (11, 21), (15, 20), (17, 14)),
               ((7, 18), (4, 21)), ((15, 8), (16, 9))),
}


def icon(root, name, color, size=19):
    segments = [(left, right) for line in ICONS[name] for left, right in zip(line, line[1:])]
    fill = rgb(color)
    rows = []
    for y in range(size):
        row = []
        for x in range(size):
            px, py = (x + 0.5) * 24 / size, (y + 0.5) * 24 / size
            distances = []
            for (ax, ay), (bx, by) in segments:
                vx, vy = bx - ax, by - ay
                t = min(1, max(0, ((px - ax) * vx + (py - ay) * vy) / (vx * vx + vy * vy)))
                distances.append((px - ax - t * vx) ** 2 + (py - ay - t * vy) ** 2)
            alpha = max(0, min(1, (1.75 - sqrt(min(distances))) * size / 20))
            row.extend((*fill, round(255 * alpha)))
        rows.append(row)
    return photo(root, size, size, rows)
