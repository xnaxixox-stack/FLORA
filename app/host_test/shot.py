#!/usr/bin/env python3
"""host_test/shot.py DIR [FONTS_DIR]: the stub's frames (NAME.raw + NAME.txt) as PNGs, 2x, the text in the FM-1's
fonts (fm1-base assets/fonts: Barlow Semi Condensed). Needs Pillow."""
import sys, os
from PIL import Image, ImageDraw, ImageFont

d = sys.argv[1]
fonts = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(__file__), "../../base/assets/fonts")
FACE = {0: "BarlowSemiCondensed-SemiBold.ttf", 1: "BarlowSemiCondensed-Medium.ttf", 2: "BarlowSemiCondensed-Bold.ttf"}
for name in sorted(f[:-4] for f in os.listdir(d) if f.endswith(".raw")):
    raw = open(os.path.join(d, name + ".raw"), "rb").read()
    img = Image.new("RGB", (240, 240))
    px = img.load()
    for i in range(240 * 240):
        v = raw[2 * i] | raw[2 * i + 1] << 8
        px[i % 240, i // 240] = ((v >> 11) * 255 // 31, (v >> 5 & 63) * 255 // 63, (v & 31) * 255 // 31)
    img = img.resize((480, 480), Image.NEAREST)
    dr = ImageDraw.Draw(img)
    for line in open(os.path.join(d, name + ".txt")):
        x, y, face, size, c, s = line.rstrip("\n").split("\t", 5)
        c = int(c)
        col = ((c >> 11) * 255 // 31, (c >> 5 & 63) * 255 // 63, (c & 31) * 255 // 31)
        f = ImageFont.truetype(os.path.join(fonts, FACE[int(face)]), int(size) * 2)
        dr.text((int(x) * 2, int(y) * 2), s, font=f, fill=col)
    img.save(os.path.join(d, name + ".png"))
    print(os.path.join(d, name + ".png"))
