#!/usr/bin/env python3
"""Generate 6x8 font bitmaps (DejaVu Sans Mono Bold) and PSG note table."""
from PIL import Image, ImageDraw, ImageFont
import math, os

ROOT = os.path.join(os.path.dirname(__file__), "..")
font = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf", 9)
rows = []
for code in range(32, 127):
    img = Image.new("L", (6, 8), 0)
    d = ImageDraw.Draw(img)
    d.text((-1, -2), chr(code), font=font, fill=255)
    glyph = []
    for y in range(8):
        bits = 0
        for x in range(6):
            if img.getpixel((x, y)) > 100:
                bits |= 0x80 >> x
        glyph.append(bits)
    rows.append(glyph)

with open(os.path.join(ROOT, "src/font.h"), "w") as f:
    f.write("/* 6x8 font, rendered from DejaVu Sans Mono Bold (free license). */\n")
    f.write("static const unsigned char FONT[95][8] = {\n")
    for code, glyph in zip(range(32, 127), rows):
        f.write("  {%s}, /* %s */\n" % (",".join("0x%02X" % b for b in glyph), chr(code) if chr(code) not in "*/" else "?"))
    f.write("};\n")

# Notes 1..60 = C2..B6. PSG frequency register: 2048 - 131072/freq
with open(os.path.join(ROOT, "src/notes.h"), "w") as f:
    f.write("/* PSG frequency registers for C2..B6 (60 semitones). */\n")
    f.write("static const unsigned short NOTE_FREQ[60] = {\n")
    vals = []
    for i in range(60):
        midi = 36 + i  # C2
        freq = 440.0 * 2 ** ((midi - 69) / 12)
        reg = int(round(2048 - 131072 / freq))
        vals.append(max(0, min(2047, reg)))
    for i in range(0, 60, 12):
        f.write("  " + ",".join(str(v) for v in vals[i:i+12]) + ",\n")
    f.write("};\n")
print("font.h + notes.h generated")
