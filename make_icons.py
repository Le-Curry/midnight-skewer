import struct, zlib

PAL = {
    '.': (20, 20, 40),      # #141428 outer background
    'd': (28, 30, 58),      # inner dark panel
    'b': (246, 180, 74),    # amber border
    's': (217, 179, 130),   # bamboo skewer stick
    'm': (245, 148, 66),    # grilled skewer meat
    'k': (168, 74, 40),     # seared edge
    'r': (239, 71, 111),    # chili piece
    'g': (59, 227, 130),    # green scallion / pickle
    'y': (255, 212, 82),    # gold sparkle
    'c': (72, 209, 255),    # cyan sparkle
}

GRID = [
    "................",
    ".bbbbbbbbbbbbbb.",
    ".bddddddddddddb.",
    ".bddyddddddssdb.",
    ".bdddddcddmmmdb.",
    ".bdddddddmmmkdb.",
    ".bddddddggmmddb.",
    ".bdddddrrggdddb.",
    ".bddddrrkrddddb.",
    ".bddddmmrrddcdb.",
    ".bdddmmmkddyddb.",
    ".bddssmmddddddb.",
    ".bddssddddddddb.",
    ".bddddddddddddb.",
    ".bbbbbbbbbbbbbb.",
    "................",
]

assert len(GRID) == 16 and all(len(row) == 16 for row in GRID)

def write_png(path, size):
    scale = size // 16
    raw = bytearray()
    for y in range(size):
        raw.append(0)
        row = GRID[y // scale]
        for x in range(size):
            raw.extend(PAL[row[x // scale]])

    def chunk(tag, data):
        return (
            struct.pack(">I", len(data))
            + tag
            + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        )

    ihdr = struct.pack(">IIBBBBB", size, size, 8, 2, 0, 0, 0)
    png = (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", zlib.compress(bytes(raw), 9))
        + chunk(b"IEND", b"")
    )
    with open(path, "wb") as f:
        f.write(png)

write_png("docs/icon-192.png", 192)
write_png("docs/icon-512.png", 512)
print("Created docs/icon-192.png and docs/icon-512.png")