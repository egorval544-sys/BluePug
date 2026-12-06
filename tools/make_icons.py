#!/usr/bin/env python3
"""Pack BluePug's pug icon into a Windows .ico and a macOS .icns.

The pug is drawn by the app itself (no image editor needed):

    bluepug --export-icons /tmp/pug        # writes icon_16.png ... icon_1024.png
    python3 tools/make_icons.py /tmp/pug   # writes the files below

Outputs (relative to the repository root):
    assets/windows/bluepug.ico   16-64 px as 32-bit bitmaps, 256 px as PNG
    assets/macos/bluepug.icns    PNG entries, 16 px up to 1024 px (512@2x)
    assets/icon.png              256 px, for the README

Only the Python standard library is used.
"""

import pathlib
import struct
import sys
import zlib

ROOT = pathlib.Path(__file__).resolve().parent.parent


def read_png(path):
    """Decodes an 8-bit RGBA, non-interlaced PNG (what stb_image_write makes)."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"{path}: not a PNG")
    pos, idat, width, height = 8, b"", 0, 0
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            width, height, depth, color, _, _, interlace = struct.unpack(">IIBBBBB", body)
            if depth != 8 or color != 6 or interlace != 0:
                raise ValueError(f"{path}: expected 8-bit RGBA without interlacing")
        elif kind == b"IDAT":
            idat += body
        elif kind == b"IEND":
            break
    raw = zlib.decompress(idat)
    stride = width * 4
    rows, prev = [], bytearray(stride)
    for y in range(height):
        f = raw[y * (stride + 1)]
        line = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        for i in range(stride):
            a = line[i - 4] if i >= 4 else 0
            b = prev[i]
            c = prev[i - 4] if i >= 4 else 0
            if f == 1:
                line[i] = (line[i] + a) & 0xFF
            elif f == 2:
                line[i] = (line[i] + b) & 0xFF
            elif f == 3:
                line[i] = (line[i] + (a + b) // 2) & 0xFF
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pred = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                line[i] = (line[i] + pred) & 0xFF
        rows.append(bytes(line))
        prev = line
    return width, height, rows


def bmp_icon_image(width, height, rows):
    """A 32-bit BGRA DIB with an AND mask, as stored inside .ico files."""
    header = struct.pack("<IiiHHIIiiII", 40, width, height * 2, 1, 32, 0, 0, 0, 0, 0, 0)
    xor = bytearray()
    for row in reversed(rows):   # bottom-up
        for x in range(width):
            r, g, b, a = row[x * 4:x * 4 + 4]
            xor += bytes((b, g, r, a))
    mask_stride = ((width + 31) // 32) * 4
    mask = bytearray()
    for row in reversed(rows):
        bits = bytearray(mask_stride)
        for x in range(width):
            if row[x * 4 + 3] == 0:
                bits[x // 8] |= 0x80 >> (x % 8)
        mask += bits
    return header + bytes(xor) + bytes(mask)


def write_ico(path, images):
    """images: list of (size, bytes) where bytes is a DIB or a PNG."""
    out = bytearray(struct.pack("<HHH", 0, 1, len(images)))
    offset = 6 + 16 * len(images)
    for size, blob in images:
        dim = 0 if size >= 256 else size
        out += struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(blob), offset)
        offset += len(blob)
    for _, blob in images:
        out += blob
    path.write_bytes(bytes(out))


def write_icns(path, entries):
    """entries: list of (OSType, png bytes)."""
    body = b"".join(kind + struct.pack(">I", len(png) + 8) + png for kind, png in entries)
    path.write_bytes(b"icns" + struct.pack(">I", len(body) + 8) + body)


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    src = pathlib.Path(sys.argv[1])

    def png(size):
        return (src / f"icon_{size}.png").read_bytes()

    ico = []
    for size in (16, 20, 24, 32, 40, 48, 64):
        w, h, rows = read_png(src / f"icon_{size}.png")
        ico.append((size, bmp_icon_image(w, h, rows)))
    ico.append((256, png(256)))
    ico_path = ROOT / "assets/windows/bluepug.ico"
    ico_path.parent.mkdir(parents=True, exist_ok=True)
    write_ico(ico_path, ico)

    icns = [(b"icp4", png(16)), (b"icp5", png(32)), (b"icp6", png(64)), (b"ic07", png(128)),
            (b"ic08", png(256)), (b"ic09", png(512)), (b"ic10", png(1024)), (b"ic11", png(32)),
            (b"ic12", png(64)), (b"ic13", png(256)), (b"ic14", png(512))]
    icns_path = ROOT / "assets/macos/bluepug.icns"
    icns_path.parent.mkdir(parents=True, exist_ok=True)
    write_icns(icns_path, icns)

    (ROOT / "assets/icon.png").write_bytes(png(256))
    for p in (ico_path, icns_path, ROOT / "assets/icon.png"):
        print(f"wrote {p.relative_to(ROOT)} ({p.stat().st_size} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
