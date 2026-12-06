#!/usr/bin/env python3
"""
make_menu_bg.py - dessine sdcard/frontend/menu_bg.png (1920x1080), le fond du
menu et du navigateur de Next SF-Box. Motif original, dans l'esprit des
emballages 16 bits : noir, rayures grises, bandeau rouge, et une scène
d'Égypte ancienne (soleil, pyramides, pyramidion doré).

  python3 tools/make_menu_bg.py <police-titre.ttf> sdcard/frontend/menu_bg.png

Police du titre utilisée : Russo One (OFL, Google Fonts). Seule l'image est
nécessaire sur la carte SD.
"""
import sys
from PIL import Image, ImageDraw, ImageFont

W, H, SS = 1920, 1080, 2              # suréchantillonnage x2 pour les bords
RED, GREY, BLACK = (200, 16, 30), (74, 74, 78), (0, 0, 0)

def main(title_font, out):
    w, h = W * SS, H * SS
    img = Image.new("RGB", (w, h), BLACK)
    d = ImageDraw.Draw(img)
    s = lambda v: int(v * SS)

    # bandeau rouge en haut, au centre
    d.rectangle((s(760), 0, s(1500), s(14)), fill=RED)

    # zone rayée : 0..1560 x 60..860, rayures de 10 px tous les 20 px
    x0, y0, x1, y1 = 0, 60, 1560, 860
    for y in range(y0, y1, 20):
        d.rectangle((s(x0), s(y), s(x1), s(y + 10) - 1), fill=GREY)

    # motif : l'Égypte ancienne. Grand soleil couchant dans les rayures,
    # trois pyramides en silhouette (face éclairée rayée plus sombre),
    # pyramidion doré qui rayonne, quelques étoiles.
    GOLD, DARK = (214, 160, 52), (36, 36, 40)

    # soleil : les rayures deviennent dorées dans le disque
    sun = Image.new("L", (w, h), 0)
    sd = ImageDraw.Draw(sun)
    cx, cy, rad = 860, 560, 300
    sd.ellipse((s(cx - rad), s(cy - rad), s(cx + rad), s(cy + rad)), fill=255)
    gold = Image.new("RGB", (w, h), BLACK)
    gd = ImageDraw.Draw(gold)
    for y in range(y0, y1, 20):
        gd.rectangle((s(x0), s(y), s(x1), s(y + 10) - 1), fill=GOLD)
    img.paste(gold, (0, 0), sun)

    # pyramides : (x du sommet, y du sommet, demi-base), base sur y1
    def pyramid(px, py, half, apex_gold=False):
        base = y1
        d.polygon([(s(px), s(py)), (s(px + half), s(base)), (s(px - half), s(base))],
                  fill=BLACK)
        # face éclairée (gauche) : rayures sombres, effet de volume
        face = Image.new("L", (w, h), 0)
        ImageDraw.Draw(face).polygon([(s(px), s(py)), (s(px - half), s(base)),
                                      (s(px - half * 0.18), s(base))], fill=255)
        stripes = Image.new("RGB", (w, h), BLACK)
        st = ImageDraw.Draw(stripes)
        for y in range(y0, y1, 20):
            st.rectangle((s(x0), s(y), s(x1), s(y + 10) - 1), fill=DARK)
        img.paste(stripes, (0, 0), face)
        if apex_gold:
            cap = 46                       # hauteur du pyramidion
            k = cap / (base - py)
            d.polygon([(s(px), s(py)), (s(px + half * k), s(py + cap)),
                       (s(px - half * k), s(py + cap))], fill=GOLD)
            # rayons : fines découpes noires qui partent du sommet
            import math
            # (arrêtés au bord haut de la zone rayée)
            for ang in (-62, -40, -18, 18, 40, 62):
                a = math.radians(ang - 90)
                length = min(520, (py - 14 - (y0 + 6)) / -math.sin(a))
                x2, y2 = px + math.cos(a) * length, py - 14 + math.sin(a) * length
                d.line((s(px), s(py - 14), s(x2), s(y2)), fill=GOLD, width=s(3))

    pyramid(1240, 590, 330)               # la plus petite, au fond à droite
    pyramid(420, 520, 400)                # moyenne, à gauche
    pyramid(860, 380, 520, apex_gold=True)  # la grande, devant le soleil

    # étoiles dorées dans le ciel rayé
    for sx, sy in ((150, 140), (330, 230), (1350, 180), (1460, 300), (560, 110),
                   (1120, 120), (240, 380), (1500, 450)):
        d.rectangle((s(sx), s(sy), s(sx + 6), s(sy + 6)), fill=GOLD)

    # colonne de droite : filet rouge et petits carrés
    d.rectangle((s(1600), s(60), s(1604), s(860)), fill=RED)
    for i in range(8):
        y = 120 + i * 95
        d.rectangle((s(1660), s(y), s(1672), s(y + 12)), fill=(220, 170, 60))

    # titre en bas à droite : NEXT SF-BOX en rouge, penché ; bandeau dessous
    font = ImageFont.truetype(title_font, s(104))
    sub = ImageFont.truetype(title_font, s(34))
    layer = Image.new("L", (w, h), 0)
    ld = ImageDraw.Draw(layer)
    ld.text((s(1135), s(884)), "NEXT SF-BOX", font=font, fill=255)
    # inclinaison (italique) autour de la ligne de base
    shear = 0.18
    layer = layer.transform((w, h), Image.AFFINE, (1, shear, -shear * s(990), 0, 1, 0),
                            resample=Image.BICUBIC)
    img.paste(Image.new("RGB", (w, h), RED), (0, 0), layer)
    d.rectangle((s(1150), s(1004), s(1880), s(1050)), fill=RED)
    d.text((s(1515), s(1027)), "SNES EMULATOR  ·  SNES9X", font=sub, fill=BLACK, anchor="mm")

    img.resize((W, H), Image.LANCZOS).save(out, optimize=True)

if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
