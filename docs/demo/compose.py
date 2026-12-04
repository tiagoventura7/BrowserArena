#!/usr/bin/env python3
"""Builds the README images from frames rendered by the Browser Arena plugin (tests/test_host "shot x.pam").

  python3 docs/demo/compose.py <folder with .pam frames> <output folder>
"""
import os
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont

src, out = sys.argv[1], sys.argv[2]
os.makedirs(out, exist_ok=True)
FONT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fonts", "DMSans.ttf")
SIZE = (1600, 900)


def load(name):
    """RGBA frame. The plugin outputs premultiplied alpha: convert to straight alpha for PIL."""
    p = os.path.join(src, name + ".pam")
    if not os.path.exists(p):
        return Image.open(os.path.join(src, name + ".png")).convert("RGBA")  # previews from a normal browser
    data = open(p, "rb").read()
    end = data.index(b"ENDHDR\n") + 7
    head = dict(line.split(" ", 1) for line in data[:end].decode().splitlines()[1:-1])
    w, h = int(head["WIDTH"]), int(head["HEIGHT"])
    a = np.frombuffer(data[end:end + w * h * 4], np.uint8).reshape(h, w, 4).astype(np.float32)
    alpha = a[..., 3:4]
    rgb = np.where(alpha > 0, a[..., :3] * 255.0 / np.maximum(alpha, 1), 0)
    out = np.concatenate([np.clip(rgb, 0, 255), alpha], axis=2).round().astype(np.uint8)
    return Image.fromarray(out, "RGBA")


def label(im, text, x, y):
    f = ImageFont.truetype(FONT, 34)
    try:
        f.set_variation_by_axes([14, 700])
    except Exception:
        pass
    d = ImageDraw.Draw(im)
    x0, y0, x1, y1 = d.textbbox((0, 0), text, font=f)
    pad = 18
    w, h = x1 - x0 + pad * 2, y1 - y0 + pad * 2
    im.alpha_composite(Image.new("RGBA", (w, h), (10, 12, 18, 215)), (x, y))
    ImageDraw.Draw(im).text((x + pad - x0, y + pad - y0), text, font=f, fill=(255, 177, 59, 255))


def checker(size, sq=24):
    im = Image.new("RGBA", size, (58, 58, 64, 255))
    d = ImageDraw.Draw(im)
    for y in range(0, size[1], sq):
        for x in range(0, size[0], sq):
            if (x // sq + y // sq) % 2:
                d.rectangle([x, y, x + sq - 1, y + sq - 1], fill=(88, 88, 96, 255))
    return im


def save(im, name):
    im.convert("RGB").resize(SIZE, Image.LANCZOS).save(os.path.join(out, name), optimize=True)
    print("wrote", name)


stage = load("stage")
lower = load("lower-third")
score = load("scoreboard")

# 1. Hero: HTML lower third with transparency over a live stage.
hero = stage.copy()
hero.alpha_composite(lower)
save(hero, "hero.png")

# 2. Transparency: left half shows the alpha channel (checkerboard), right half the result in the composition.
w, h = score.size
left = checker((w, h))
left.alpha_composite(score)
right = stage.copy()
right.alpha_composite(score)
split = right.copy()
split.paste(left.crop((0, 0, w // 2, h)), (0, 0))
d = ImageDraw.Draw(split)
d.rectangle([w // 2 - 2, 0, w // 2 + 1, h], fill=(255, 177, 59, 255))
label(split, "Canal alfa (Transparent ON)", 40, h - 300)
label(split, "Na composição", w // 2 + 40, h - 300)
save(split, "transparency.png")

# 3. Opaque page (dashboard / countdown).
save(load("dashboard"), "dashboard.png")

# 4. How it works.
save(load("diagram"), "how-it-works.png")
