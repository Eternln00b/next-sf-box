#!/usr/bin/env python3
"""Images de l'écran d'accueil (navigateur façon mini-console de salon) :

  home_bg.png  1920x1080 : fond clair, bandeau du bas avec « NEXT SF-BOX »
               (Russo One, penché, comme le menu de l'émulateur) et le voyant
               d'alimentation allumé
  gear.png     icône des réglages (menu de l'émulateur)
  restart.png  icône « redémarrer »
  power.png    icône « éteindre »
  folder.png   dossier
  pad_*.png    boutons de la manette pour l'aide (croix, A, B, L, R)

    python3 tools/make_home_assets.py [--pcb graphite|black|blue|green] RussoOne-Regular.ttf sdcard/frontend

Russo One : OFL (Google Fonts) ; seules les images sont livrées.
"""
import os
import sys
import math
from PIL import Image, ImageDraw, ImageFont, ImageFilter

W, H = 1920, 1080
K = 2                       # dessin en 2x, puis réduction (bords lisses)

DARK = (44, 44, 52)
MID = (92, 92, 100)
RED = (200, 16, 30)


def s(v):
    return int(round(v * K))


# couleurs du circuit imprimé : vernis, pistes sous le vernis, pastilles et
# vias dorés, sérigraphie ; --pcb <nom> pour choisir
PCB_PALETTES = {
    "green":    ((14, 58, 36), (26, 88, 54), (190, 152, 74), (150, 122, 66), (206, 226, 212)),
    "black":    ((22, 22, 25), (40, 40, 46), (176, 142, 72), (132, 108, 60), (196, 196, 202)),
    "blue":     ((12, 22, 52), (26, 44, 92), (186, 150, 74), (140, 114, 62), (200, 210, 232)),
    "graphite": ((34, 36, 40), (54, 58, 64), (178, 118, 64), (136, 92, 54), (210, 210, 214)),
}
PCB_MASK, PCB_TRACE, PCB_GOLD, PCB_VIA, PCB_SILK = PCB_PALETTES["graphite"]


def pcb(img, font_path, y0, y1):
    """circuit imprimé procédural dans la bande y0..y1 (coordonnées 2x)"""
    import random
    rnd = random.Random(7)
    w = img.width
    d = ImageDraw.Draw(img)

    # fond : vert foncé, plus sombre sur les bords (vignette)
    for y in range(y0, y1):
        t = (y - y0) / (y1 - y0)
        k = 1.0 - 0.25 * abs(t - 0.5) * 2
        d.line((0, y, w, y), fill=tuple(int(c * k) for c in PCB_MASK))

    G = s(24)                           # pas de la grille de routage
    def snap(v):
        return (v // G) * G

    # pistes : segments horizontaux / verticaux avec coudes à 45°
    ends = []
    for _ in range(115):
        x = snap(rnd.randrange(0, w))
        y = snap(rnd.randrange(y0 + G, y1 - G))
        pts = [(x, y)]
        dx, dy = rnd.choice(((1, 0), (-1, 0), (0, 1), (0, -1)))
        for _seg in range(rnd.randint(2, 4)):
            n = rnd.randint(2, 9)
            x, y = x + dx * n * G, y + dy * n * G
            y = max(y0 + G, min(y1 - G, y))
            pts.append((x, y))
            # coude à 45° puis nouvelle direction
            if dx == 0:
                ndx, ndy = rnd.choice((1, -1)), dy
            else:
                ndx, ndy = dx, rnd.choice((1, -1))
            m = rnd.randint(1, 2)
            x, y = x + ndx * m * G, y + ndy * m * G
            y = max(y0 + G, min(y1 - G, y))
            pts.append((x, y))
            if dx == 0:
                dx, dy = ndx, 0
            else:
                dx, dy = 0, ndy
        wd = rnd.choice((s(3), s(4), s(4), s(6)))
        d.line(pts, fill=PCB_TRACE, width=wd, joint="curve")
        ends.append(pts[0])
        ends.append(pts[-1])

    # vias aux extrémités : anneau doré, trou sombre
    for (x, y) in ends:
        if rnd.random() < 0.45:
            continue
        r = s(rnd.choice((4, 5, 6)))
        d.ellipse((x - r, y - r, x + r, y + r), fill=PCB_VIA)
        d.ellipse((x - r * 0.45, y - r * 0.45, x + r * 0.45, y + r * 0.45), fill=(10, 30, 20))

    # zone plus calme derrière le nom du jeu (lisibilité)
    calm = Image.new("L", img.size, 0)
    ImageDraw.Draw(calm).ellipse((s(140), s(195), s(1780), s(305)), fill=200)
    calm = calm.filter(ImageFilter.GaussianBlur(s(30)))
    img.paste(Image.new("RGB", img.size, tuple(int(c * 0.8) for c in PCB_MASK)), (0, 0), calm)
    d = ImageDraw.Draw(img)

    silk = ImageFont.truetype(font_path, s(16))
    silk_big = ImageFont.truetype(font_path, s(22))

    def chip(x, y, cw, ch, pins, label, ref):
        """empreinte de circuit intégré : pastilles dorées, contour sérigraphié"""
        for i in range(pins):
            px = x + s(14) + i * (cw - s(28)) / max(1, pins - 1)
            d.rectangle((px - s(4), y - s(14), px + s(4), y - s(2)), fill=PCB_GOLD)
            d.rectangle((px - s(4), y + ch + s(2), px + s(4), y + ch + s(14)), fill=PCB_GOLD)
        d.rectangle((x, y, x + cw, y + ch), fill=PCB_MASK, outline=PCB_SILK, width=s(2))
        d.ellipse((x + s(8), y + s(8), x + s(16), y + s(16)), fill=PCB_SILK)
        d.text((x + cw / 2, y + ch / 2), label, font=silk_big, fill=PCB_SILK, anchor="mm")
        d.text((x, y - s(20)), ref, font=silk, fill=PCB_SILK, anchor="ls")

    def passive(x, y, ref, vertical=False):
        """résistance / condensateur CMS : deux pastilles et un repère"""
        if vertical:
            d.rectangle((x - s(5), y, x + s(5), y + s(8)), fill=PCB_GOLD)
            d.rectangle((x - s(5), y + s(18), x + s(5), y + s(26)), fill=PCB_GOLD)
            d.text((x + s(10), y + s(13)), ref, font=silk, fill=PCB_SILK, anchor="lm")
        else:
            d.rectangle((x, y - s(5), x + s(8), y + s(5)), fill=PCB_GOLD)
            d.rectangle((x + s(18), y - s(5), x + s(26), y + s(5)), fill=PCB_GOLD)
            d.text((x + s(13), y - s(10)), ref, font=silk, fill=PCB_SILK, anchor="ms")

    # composants : sous la rangée de jaquettes (le haut reste libre pour le
    # nom du jeu)
    chip(s(100), s(794), s(220), s(48), 9, "CPU", "U1")
    chip(s(380), s(800), s(110), s(38), 4, "RAM", "U3")
    chip(s(560), s(794), s(170), s(48), 7, "DSP", "U5")
    chip(s(1190), s(794), s(170), s(48), 7, "I/O", "U6")
    chip(s(1430), s(800), s(110), s(38), 4, "APU", "U4")
    chip(s(1600), s(794), s(220), s(48), 9, "PPU", "U2")
    for i, (x, y) in enumerate(((780, 812), (840, 812), (900, 812), (990, 812),
                                (1050, 812), (1110, 812))):
        passive(s(x), s(y), ("R%d" if i % 2 else "C%d") % (i + 3))
    d.text((s(100), s(184)), "NEXT SF-BOX  ·  DEBUG BOARD  ·  REV 1.0", font=silk,
           fill=PCB_SILK, anchor="lm")
    # repères d'angle (trous de fixation)
    for (x, y) in ((s(40), y0 + s(34)), (w - s(40), y0 + s(34)),
                   (s(40), y1 - s(34)), (w - s(40), y1 - s(34))):
        d.ellipse((x - s(14), y - s(14), x + s(14), y + s(14)), fill=PCB_GOLD)
        d.ellipse((x - s(8), y - s(8), x + s(8), y + s(8)), fill=(10, 30, 20))


def background(font_path, out):
    w, h = W * K, H * K
    img = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(img)

    # dégradé vertical clair, fines rayures horizontales (rappel du menu)
    top, bot = (238, 238, 242), (214, 214, 220)
    for y in range(h):
        t = min(1.0, y / s(880))
        c = tuple(int(top[i] + (bot[i] - top[i]) * t) for i in range(3))
        if (y // K) % 8 == 0:
            c = tuple(v - 5 for v in c)
        d.line((0, y, w, y), fill=c)

    # entre les deux bandeaux : un circuit imprimé (clin d'œil aux consoles
    # de développement), sombre pour faire ressortir les jaquettes
    pcb(img, font_path, s(156), s(880))
    d = ImageDraw.Draw(img)
    # bord du bandeau du haut : reflet, puis ombre sur le circuit
    d.rectangle((0, s(150), w, s(152)), fill=(176, 176, 184))
    d.rectangle((0, s(153), w, s(155)), fill=(120, 120, 128))

    # bandeau du bas : façade de console (deux gris, rainure, reflet)
    d.rectangle((0, s(880), w, h), fill=(192, 192, 199))
    d.rectangle((0, s(880), w, s(882)), fill=(246, 246, 248))
    d.rectangle((0, s(900), w, s(902)), fill=(160, 160, 168))
    d.rectangle((0, s(903), w, s(904)), fill=(226, 226, 230))
    d.rectangle((0, s(1046), w, h), fill=(176, 176, 184))

    # NEXT SF-BOX, penché, foncé sur gris clair (fort contraste)
    font = ImageFont.truetype(font_path, s(78))
    sub = ImageFont.truetype(font_path, s(24))
    layer = Image.new("L", (w, h), 0)
    ld = ImageDraw.Draw(layer)
    ld.text((s(92), s(904)), "NEXT SF-BOX", font=font, fill=255)
    shear = 0.18
    layer = layer.transform((w, h), Image.AFFINE, (1, shear, -shear * s(1000), 0, 1, 0),
                            resample=Image.BICUBIC)
    img.paste(Image.new("RGB", (w, h), DARK), (0, 0), layer)
    tw = font.getlength("NEXT SF-BOX") / K
    d.rectangle((s(96), s(998), s(92 + tw), s(1001)), fill=RED)
    d.text((s(98), s(1008)), "SNES EMULATOR  ·  SNES9X", font=sub, fill=MID)

    # voyant d'alimentation : creux sombre, diode rouge allumée, halo
    cx, cy = s(1806), s(958)
    glow = Image.new("L", (w, h), 0)
    ImageDraw.Draw(glow).ellipse((cx - s(34), cy - s(34), cx + s(34), cy + s(34)), fill=150)
    glow = glow.filter(ImageFilter.GaussianBlur(s(16)))
    img.paste(Image.new("RGB", (w, h), (255, 40, 40)), (0, 0), glow)
    d = ImageDraw.Draw(img)
    d.ellipse((cx - s(19), cy - s(19), cx + s(19), cy + s(19)), fill=(70, 70, 78))
    d.ellipse((cx - s(14), cy - s(14), cx + s(14), cy + s(14)), fill=(232, 24, 34))
    d.ellipse((cx - s(8), cy - s(9), cx + s(2), cy - s(1)), fill=(255, 150, 150))
    lab = ImageFont.truetype(font_path, s(22))
    d.text((cx, cy + s(46)), "POWER", font=lab, fill=MID, anchor="mm")

    img.resize((W, H), Image.LANCZOS).save(out, optimize=True)


ICON = (74, 74, 82, 255)
TILE = (250, 250, 252, 255)


def tile(size=128):
    """carré arrondi des icônes du haut (dessiné en 4x)"""
    w = size * 4
    img = Image.new("RGBA", (w, w), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    r = w // 6
    d.rounded_rectangle((8, 8, w - 9, w - 9), r, fill=(176, 176, 184, 255))
    d.rounded_rectangle((20, 20, w - 21, w - 21), r - 10, fill=TILE)
    return img, d, w


def gear(out, size=128):
    img, d, w = tile(size)
    cx = cy = w / 2
    teeth, ro, ri = 8, w * 0.33, w * 0.25
    pts = []
    for i in range(teeth * 4):
        a = 2 * math.pi * i / (teeth * 4) - math.pi / 2
        rad = ro if (i % 4) in (0, 1) else ri
        pts.append((cx + rad * math.cos(a + math.pi / (teeth * 4)),
                    cy + rad * math.sin(a + math.pi / (teeth * 4))))
    d.polygon(pts, fill=ICON)
    d.ellipse((cx - w * 0.25, cy - w * 0.25, cx + w * 0.25, cy + w * 0.25), fill=ICON)
    d.ellipse((cx - w * 0.10, cy - w * 0.10, cx + w * 0.10, cy + w * 0.10), fill=TILE)
    img.resize((size, size), Image.LANCZOS).save(out, optimize=True)


def power(out, size=128):
    img, d, w = tile(size)
    c, r, t = w / 2, w * 0.25, int(w * 0.075)
    d.arc((c - r, c - r + w * 0.03, c + r, c + r + w * 0.03), -55, 235, fill=ICON, width=t)
    d.rounded_rectangle((c - t / 2, c - r - w * 0.05, c + t / 2, c + w * 0.02), t / 2, fill=ICON)
    img.resize((size, size), Image.LANCZOS).save(out, optimize=True)


def restart(out, size=128):
    img, d, w = tile(size)
    c, r, t = w / 2, w * 0.24, int(w * 0.075)
    d.arc((c - r, c - r, c + r, c + r), 330, 270, fill=ICON, width=t)
    # pointe de flèche en haut, dans le sens des aiguilles d'une montre
    ex, ey = c, c - r + t / 2 - 2
    k = w * 0.115
    d.polygon([(ex - k * 0.2, ey - k), (ex - k * 0.2, ey + k), (ex + k * 1.0, ey)], fill=ICON)
    img.resize((size, size), Image.LANCZOS).save(out, optimize=True)


def pad_glyphs(font_path, outdir, h=40):
    """boutons de la manette pour la ligne d'aide (gris, lettre blanche)"""
    K4 = 4
    grey, dark, white = (120, 120, 128, 255), (84, 84, 92, 255), (250, 250, 252, 255)
    font = ImageFont.truetype(font_path, int(h * K4 * 0.62))

    def save(img, name):
        img.resize((img.width // K4, img.height // K4), Image.LANCZOS).save(
            os.path.join(outdir, name), optimize=True)

    # croix
    S = h * K4
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    a, b = S * 0.33, S * 0.67
    d.rounded_rectangle((a, 0, b, S - 1), S * 0.06, fill=dark)
    d.rounded_rectangle((0, a, S - 1, b), S * 0.06, fill=dark)
    d.rounded_rectangle((a + 8, 8, b - 8, S - 9), S * 0.05, fill=grey)
    d.rounded_rectangle((8, a + 8, S - 9, b - 8), S * 0.05, fill=grey)
    save(img, "pad_dpad.png")

    # boutons ronds A, B ; gâchettes L, R (pastilles)
    for letter, pill in (("A", False), ("B", False), ("L", True), ("R", True)):
        W2 = int(S * 1.5) if pill else S
        img = Image.new("RGBA", (W2, S), (0, 0, 0, 0))
        d = ImageDraw.Draw(img)
        if pill:
            d.rounded_rectangle((0, S * 0.12, W2 - 1, S * 0.88), S * 0.38, fill=dark)
            d.rounded_rectangle((8, S * 0.12 + 8, W2 - 9, S * 0.88 - 8), S * 0.34, fill=grey)
        else:
            d.ellipse((0, 0, S - 1, S - 1), fill=dark)
            d.ellipse((8, 8, S - 9, S - 9), fill=grey)
        d.text((W2 / 2, S / 2), letter, font=font, fill=white, anchor="mm")
        save(img, "pad_%s.png" % letter.lower())


def folder(out):
    w, h = 1120, 840
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    # ombre portée (floue), puis le dossier par-dessus
    sh = Image.new("L", (w, h), 0)
    ImageDraw.Draw(sh).rounded_rectangle((52, 158, w - 4, h - 4), 40, fill=70)
    sh = sh.filter(ImageFilter.GaussianBlur(14))
    img.paste(Image.new("RGBA", (w, h), (0, 0, 0, 255)), (0, 0), sh)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((20, 40, 470, 200), 36, fill=(196, 140, 36, 255))     # onglet
    d.rounded_rectangle((20, 120, w - 40, h - 40), 40, fill=(214, 158, 48, 255))
    d.rounded_rectangle((20, 200, w - 40, h - 40), 40, fill=(232, 178, 64, 255))
    d.rectangle((20, 200, w - 40, 214), fill=(246, 204, 104, 255))           # reflet
    img.resize((w // 4, h // 4), Image.LANCZOS).save(out, optimize=True)


if __name__ == "__main__":
    args = sys.argv[1:]
    if "--pcb" in args:
        i = args.index("--pcb")
        PCB_MASK, PCB_TRACE, PCB_GOLD, PCB_VIA, PCB_SILK = PCB_PALETTES[args[i + 1]]
        del args[i:i + 2]
    font, outdir = args[0], args[1]
    background(font, os.path.join(outdir, "home_bg.png"))
    gear(os.path.join(outdir, "gear.png"))
    power(os.path.join(outdir, "power.png"))
    restart(os.path.join(outdir, "restart.png"))
    pad_glyphs(font, outdir)
    folder(os.path.join(outdir, "folder.png"))
    print("ok")
