#!/usr/bin/env python3
"""
Generates the Android UI artwork: the two tab captions and the launcher icon.

The app draws its own chrome with OpenGL and has no font engine linked in, so
every piece of text it shows is baked here as a transparent PNG and stretched
into place at run time. Keeping it in a script means the captions can be
re-rendered (different wording, different size) without touching C++.
"""
import os

from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
UI = os.path.join(HERE, "assets", "ui")
RES = os.path.join(HERE, "res")
FONT_BOLD = "C:/Windows/Fonts/msyhbd.ttc"
FONT_REG = "C:/Windows/Fonts/msyh.ttc"
FONT_ICON = "C:/Windows/Fonts/arialbd.ttf"

SCALE = 3          # supersample, then let the GPU filter it down


def caption(text, size_px, path, color=(255, 255, 255), font=FONT_BOLD):
    f = ImageFont.truetype(font, size_px)
    tmp = Image.new("L", (8, 8))
    w, h = ImageDraw.Draw(tmp).textbbox((0, 0), text, font=f)[2:]
    img = Image.new("RGBA", (w + 8, h + 8), (0, 0, 0, 0))
    ImageDraw.Draw(img).text((4, 2), text, font=f, fill=color + (255,))
    img.save(path)
    print("%-22s %dx%d" % (os.path.basename(path), img.size[0], img.size[1]))


def icon(size, path):
    s = size * 4           # draw large, downsample with LANCZOS
    img = Image.new("RGBA", (s, s), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    body = (int(s * 0.10), int(s * 0.06), int(s * 0.90), int(s * 0.94))
    d.rounded_rectangle(body, radius=int(s * 0.12), fill=(38, 42, 50, 255))
    d.rounded_rectangle(body, radius=int(s * 0.12), outline=(96, 104, 118, 255),
                        width=max(2, int(s * 0.012)))

    # screen
    scr = (int(s * 0.17), int(s * 0.13), int(s * 0.83), int(s * 0.34))
    d.rounded_rectangle(scr, radius=int(s * 0.03), fill=(150, 178, 160, 255))
    d.text((int(s * 0.22), int(s * 0.19)), "3", font=ImageFont.truetype(FONT_ICON, int(s * 0.13)),
           fill=(30, 52, 90, 255))

    # keys
    kx, ky = int(s * 0.17), int(s * 0.42)
    kw, kh, gap = int(s * 0.17), int(s * 0.12), int(s * 0.035)
    colors = [(220, 224, 230, 255), (220, 224, 230, 255), (90, 150, 240, 255),
              (220, 224, 230, 255), (220, 224, 230, 255), (240, 120, 110, 255)]
    for i in range(6):
        cx = kx + (i % 3) * (kw + gap)
        cy = ky + (i // 3) * (kh + gap)
        d.rounded_rectangle((cx, cy, cx + kw, cy + kh), radius=int(s * 0.025),
                            fill=colors[i])

    img = img.resize((size, size), Image.LANCZOS)
    img.save(path)
    print("%-22s %dx%d" % (os.path.basename(path), size, size))


def main():
    os.makedirs(UI, exist_ok=True)

    caption("fx-991CN X", 44 * SCALE, os.path.join(UI, "tab_cnx.png"))
    caption("fx-991CN CW", 44 * SCALE, os.path.join(UI, "tab_cncw.png"))
    caption("长按按键锁定", 30 * SCALE, os.path.join(UI, "hint.png"), (150, 158, 172))
    caption("正在加载计算器…", 34 * SCALE, os.path.join(UI, "loading.png"), (146, 154, 168))

    for folder, px in (("mipmap-mdpi", 48), ("mipmap-hdpi", 72), ("mipmap-xhdpi", 96),
                       ("mipmap-xxhdpi", 144), ("mipmap-xxxhdpi", 192)):
        d = os.path.join(RES, folder)
        os.makedirs(d, exist_ok=True)
        icon(px, os.path.join(d, "ic_launcher.png"))


if __name__ == "__main__":
    main()
