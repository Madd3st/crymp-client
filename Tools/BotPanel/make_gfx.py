"""Writes Pak/Libs/UI/HUD_BotPanel.gfx: an empty drawing clip `g` and pools of text fields in the game menu font.

Layout lives in BotPanelView.h; the movie holds no logic. Font_Body is Agency FB from the game's own localization pak,
so Russian text works and no font is shipped. Pool sizes must match kPoolSize in BotPanel.cpp.
"""
import pathlib
import struct
import zlib

POOLS = (("L", 0, 110), ("R", 1, 24), ("C", 2, 90))  # name, SWF alignment, count
WIDTH, HEIGHT, SIZE = 1366, 768, 20
FIELD_W, FIELD_H = 700, 32


def bits(values):
    s = "".join(format(v & ((1 << n) - 1), f"0{n}b") for v, n in values)
    s += "0" * (-len(s) % 8)
    return bytes(int(s[i:i + 8], 2) for i in range(0, len(s), 8))


def rect(x0, x1, y0, y1):
    v = [round(a * 20) for a in (x0, x1, y0, y1)]
    n = max(abs(a).bit_length() for a in v) + 1
    return bits([(n, 5)] + [(a, n) for a in v])


def tag(code, data):
    n = len(data)
    return (struct.pack("<H", code << 6 | n) if n < 63 else struct.pack("<HI", code << 6 | 63, n)) + data


def place(depth, char, name):
    # HasName | HasMatrix | HasCharacter, identity matrix
    return tag(26, struct.pack("<BHH", 0x26, depth, char) + bits([(0, 1), (0, 1), (0, 5)]) + name.encode() + b"\0")


def sprite(char, inner):
    return tag(39, struct.pack("<HH", char, 1) + inner + tag(1, b"") + tag(0, b""))


def build():
    font = 1
    out = tag(69, struct.pack("<I", 0)) + tag(9, b"\0\0\0")
    out += tag(71, b"HUD_Font_LocFont.gfx\0" + struct.pack("<BBHH", 1, 0, 1, font) + b"Font_Body\0")
    out += sprite(2, b"")
    placed = place(1, 2, "g")
    char, depth = 3, 2
    for name, align, count in POOLS:
        x = {0: 0, 1: -FIELD_W, 2: -FIELD_W / 2}[align]
        # text, read-only, colour, font | layout, not selectable, outlines
        field = struct.pack("<H", char) + rect(x - 2, x + FIELD_W + 2, 0, FIELD_H) + bytes((0x8D, 0x31))
        field += struct.pack("<HH4B", font, SIZE * 20, 255, 255, 255, 255)
        field += struct.pack("<BHHHh", align, 0, 0, 0, 0) + b"\0" + b"\0"
        out += tag(37, field) + sprite(char + 1, place(1, char, "t"))
        for i in range(count):
            placed += place(depth, char + 1, f"{name}{i}")
            depth += 1
        char += 2
    body = rect(0, WIDTH, 0, HEIGHT) + struct.pack("<HH", 30 << 8, 1) + out + placed + tag(1, b"") + tag(0, b"")
    return b"CWS\x08" + struct.pack("<I", len(body) + 8) + zlib.compress(body, 9)


if __name__ == "__main__":
    target = pathlib.Path(__file__).resolve().parents[2] / "Pak/Libs/UI/HUD_BotPanel.gfx"
    target.write_bytes(build())
    print(target, target.stat().st_size)
