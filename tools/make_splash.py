#!/usr/bin/env python3
"""Écran de démarrage 1920x1080 : l'icône (carrée) au centre, sur un fond
de la même teinte, bords fondus (splash.c remplit l'écran en rognant).

    python3 tools/make_splash.py icone.jpg sdcard/frontend/splash.png
"""
import random
import sys
from PIL import Image, ImageDraw, ImageFilter

W, H = 1920, 1080
src = Image.open(sys.argv[1]).convert("RGB")
size = 1000
icon = src.resize((size, size), Image.LANCZOS)

# teinte du fond : moyenne des bords de l'icône
px = src.load()
edge = [px[x, y] for x in range(0, src.width, 8) for y in (2, src.height - 3)]
base = tuple(sum(c[i] for c in edge) // len(edge) for i in range(3))

random.seed(1)
bg = Image.new("RGB", (W, H), base)
noise = Image.effect_noise((W, H), 6).convert("L")
bg = Image.composite(bg, Image.new("RGB", (W, H), tuple(max(0, c - 4) for c in base)),
                     noise.point(lambda v: 255 if v > 128 else 0))

# masque : opaque au centre, fondu sur les 50 px du bord
mask = Image.new("L", (size, size), 0)
ImageDraw.Draw(mask).rectangle((50, 50, size - 51, size - 51), fill=255)
mask = mask.filter(ImageFilter.GaussianBlur(22))

bg.paste(icon, ((W - size) // 2, (H - size) // 2), mask)
bg.save(sys.argv[2], optimize=True)
print("splash", sys.argv[2], base)
