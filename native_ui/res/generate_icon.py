"""Build app.ico from desktop_assets/default-app-icon.png."""

from pathlib import Path
import struct


def write_ico(source_png: Path, target_ico: Path) -> None:
    png_bytes = source_png.read_bytes()
    if png_bytes[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"Expected a PNG image at {source_png}")

    header = struct.pack("<HHH", 0, 1, 1)
    entry = struct.pack("<BBBBHHII", 0, 0, 0, 0, 1, 32, len(png_bytes), 6 + 16)
    target_ico.write_bytes(header + entry + png_bytes)


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[2]
    src = root / "desktop_assets" / "default-app-icon.png"
    out = Path(__file__).with_name("app.ico")
    write_ico(src, out)
    print(f"Generated {out} from {src.name} ({out.stat().st_size} bytes)")
