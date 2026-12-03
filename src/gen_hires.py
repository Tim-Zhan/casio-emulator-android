#!/usr/bin/env python3
"""
Bakes high-resolution copies of the two calculator skins.

The upstream skin bitmaps are 284 px wide. A 1080p phone stretches that to
~1050 px, i.e. 3.7x bilinear magnification, which is why the key legends look
soft. Upscaling the bitmap once, offline, with a Lanczos kernel and a light
unsharp pass, then scaling every coordinate in model.lua by the same factor,
lets the GPU sample the texture at roughly 1:1 - the LCD dots in particular
become exact integer blocks instead of smeared ones.

The model script is the only thing that needs to change: every sprite rectangle
comes from `rsd_*` entries and every button rectangle from the `generate(...)`
calls, both in the same pixel space as interface.png.

Called from build_apk.py after the 1x assets are copied out of dist/, or by
hand:  python gen_hires.py [factor]
"""
import os
import re
import struct
import sys

from PIL import Image, ImageFilter

HERE = os.path.dirname(os.path.abspath(__file__))
ASSETS = os.path.join(HERE, "assets", "models")
BACKUP = os.path.join(HERE, "..", "models_1x")
MODELS = ("fx991cnx", "fx991cncw")

FACTOR = 4

RSD = re.compile(r"^(\s*rsd_\w+\s*=\s*\{)([^}]*)(\})", re.M)
GEN = re.compile(r"^(\s*generate\()([^)]*)(\))", re.M)


def png_size(path):
    with open(path, "rb") as f:
        head = f.read(24)
    return struct.unpack(">II", head[16:24])


def scale_rsd(m):
    nums = [int(x) for x in m.group(2).replace(" ", "").split(",") if x != ""]
    return m.group(1) + ", ".join(str(n * FACTOR) for n in nums) + m.group(3)


def scale_gen(m):
    args = m.group(2)
    head, _, table = args.partition("{")
    nums = [int(x) for x in head.replace(" ", "").rstrip(",").split(",") if x != ""]
    # px, py, w, h, nx, ny, sx, sy - the two counts (nx, ny) are not pixels
    for i in (0, 1, 2, 3, 6, 7):
        if i < len(nums):
            nums[i] *= FACTOR
    return m.group(1) + ", ".join(str(n) for n in nums) + ", {" + table + m.group(3)


def bake(name):
    d = os.path.join(ASSETS, name)
    src_png = os.path.join(d, "interface.png")
    src_lua = os.path.join(d, "model.lua")

    w, h = png_size(src_png)

    keep = os.path.join(BACKUP, name)
    os.makedirs(keep, exist_ok=True)
    for f in ("interface.png", "model.lua"):
        dst = os.path.join(keep, f)
        if not os.path.exists(dst):
            with open(os.path.join(d, f), "rb") as s, open(dst, "wb") as t:
                t.write(s.read())

    lua = open(src_lua, encoding="utf-8").read()
    lua = RSD.sub(scale_rsd, lua)
    lua = GEN.sub(scale_gen, lua)
    open(src_lua, "w", encoding="utf-8", newline="\n").write(lua)

    im = Image.open(src_png).convert("RGBA")
    up = im.resize((w * FACTOR, h * FACTOR), Image.LANCZOS)
    up = up.filter(ImageFilter.UnsharpMask(radius=2.0, percent=48, threshold=2))
    up.save(src_png, optimize=True)

    print("  %-11s %dx%d -> %dx%d  (%d KB)" % (name, w, h, up.size[0], up.size[1],
                                               os.path.getsize(src_png) // 1024))


def bake_all(factor=FACTOR):
    global FACTOR
    FACTOR = factor
    print("== hires skin x%d ==" % FACTOR)
    for m in MODELS:
        bake(m)


if __name__ == "__main__":
    bake_all(int(sys.argv[1]) if len(sys.argv) > 1 else FACTOR)
