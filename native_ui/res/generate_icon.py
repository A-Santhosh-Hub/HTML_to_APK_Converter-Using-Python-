"""Generate multi-resolution app.ico matching the SanStudio octagonal <> emblem."""

from math import hypot
from pathlib import Path
import struct
import zlib


def make_png(size: int) -> bytes:
    scale = size / 42.0
    # Octagon vertices on 42x42 grid matching desktop.py: (9,3),(30,3),(39,12),(39,29),(30,38),(9,38),(2,29),(2,12)
    poly = [(9, 3), (30, 3), (39, 12), (39, 29), (30, 38), (9, 38), (2, 29), (2, 12)]
    chevrons = [
        ((17, 14), (11, 20)), ((11, 20), (17, 26)),
        ((24, 14), (30, 20)), ((30, 20), (24, 26)),
    ]

    def point_in_poly(x: float, y: float) -> bool:
        inside = False
        n = len(poly)
        for i in range(n):
            x1, y1 = poly[i]
            x2, y2 = poly[(i + 1) % n]
            if (y1 > y) != (y2 > y):
                x_int = (x2 - x1) * (y - y1) / (y2 - y1) + x1
                if x < x_int:
                    inside = not inside
        return inside

    def seg_dist(px: float, py: float, a, b) -> float:
        ax, ay = a
        bx, by = b
        vx, vy = bx - ax, by - ay
        t = max(0.0, min(1.0, ((px - ax) * vx + (py - ay) * vy) / (vx * vx + vy * vy)))
        return hypot(px - ax - t * vx, py - ay - t * vy)

    rows = []
    for y in range(size):
        row = bytearray([0])
        for x in range(size):
            gx = (x + 0.5) / scale
            gy = (y + 0.5) / scale
            edge_dist = min(seg_dist(gx, gy, poly[i], poly[(i + 1) % len(poly)]) for i in range(len(poly)))
            inside = point_in_poly(gx, gy)
            signed = edge_dist if inside else -edge_dist
            alpha = max(0.0, min(1.0, (signed + 0.6) * scale * 0.9))
            if alpha <= 0.0:
                row.extend((0, 0, 0, 0))
                continue

            # Gradient from #6645d8 to #a442d2
            t = max(0.0, min(1.0, (gx * 0.7 + gy * 0.3) / 42.0))
            r = int(round(0x66 + (0xA4 - 0x66) * t))
            g = int(round(0x45 + (0x42 - 0x45) * t))
            b = int(round(0xD8 + (0xD2 - 0xD8) * t))

            # Edge stroke #b898ff
            border_w = max(0.9, 1.4)
            if edge_dist < border_w:
                bt = max(0.0, min(1.0, 1.0 - edge_dist / border_w))
                r = int(round(r * (1 - bt) + 0xB8 * bt))
                g = int(round(g * (1 - bt) + 0x98 * bt))
                b = int(round(b * (1 - bt) + 0xFF * bt))

            # White <> strokes
            cd = min(seg_dist(gx, gy, a, b_pt) for a, b_pt in chevrons)
            if cd < 1.55:
                ct = max(0.0, min(1.0, (1.55 - cd) * 1.4))
                r = int(round(r * (1 - ct) + 255 * ct))
                g = int(round(g * (1 - ct) + 255 * ct))
                b = int(round(b * (1 - ct) + 255 * ct))

            row.extend((r, g, b, int(round(alpha * 255))))
        rows.append(bytes(row))

    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    raw = b"".join(rows)
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw, 9))
        + chunk(b"IEND", b"")
    )


def write_ico(target: Path) -> None:
    sizes = (16, 32, 48, 256)
    images = [make_png(s) for s in sizes]
    header = struct.pack("<HHH", 0, 1, len(sizes))
    offset = 6 + 16 * len(sizes)
    entries = bytearray()
    for s, img in zip(sizes, images):
        dim = 0 if s == 256 else s
        entries.extend(struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(img), offset))
        offset += len(img)
    target.write_bytes(header + bytes(entries) + b"".join(images))


if __name__ == "__main__":
    out = Path(__file__).with_name("app.ico")
    write_ico(out)
    print(f"Generated {out} ({out.stat().st_size} bytes)")
