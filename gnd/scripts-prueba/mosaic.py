"""Mosaico de las capturas del banco de pruebas: por cada variante, la primera captura con sprites."""
import sys, os
from PIL import Image, ImageDraw
d = os.path.dirname(os.path.abspath(__file__))
names = sys.argv[2:]
out = sys.argv[1]
tiles = []
for n in names:
    pick = None
    for k in ['', '_1', '_2', '_3', '_4', '_5', '_6']:
        f = os.path.join(d, 'b_%s%s.png' % (n, k))
        if not os.path.exists(f):
            continue
        im = Image.open(f).convert('RGB')
        # zona de los sprites (ventana 982x776; juego 640x480 escalado)
        c = im.crop((0, 230, 880, 640))
        if sum(1 for p in c.resize((88, 41)).getdata() if max(p) > 60) > 40:
            pick = c
            break
    if pick is None:
        pick = Image.new('RGB', (880, 410))
    dr = ImageDraw.Draw(pick)
    dr.rectangle((0, 0, 200, 22), fill=(0, 0, 0))
    dr.text((4, 4), n, fill=(255, 255, 0))
    tiles.append(pick)
W, H = 880, 410
cols = 2
rows = (len(tiles) + 1) // 2
m = Image.new('RGB', (W * cols, H * rows))
for i, t in enumerate(tiles):
    m.paste(t, ((i % cols) * W, (i // cols) * H))
m.save(out)
print(out, m.size)
