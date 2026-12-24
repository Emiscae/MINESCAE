# Cria no terrain.png os tiles em cinza que recebem a cor do bioma.
# Depois rode: python3 convert_texture.py
from PIL import Image

img = Image.open("terrain.png").convert("RGBA")

def tile(x, y):
    return img.crop((x * 16, y * 16, x * 16 + 16, y * 16 + 16))

def gray(src, target):
    """Cinza com brilho médio `target`, mantendo a transparência.
    Tiles que já são cinza (atlas clássico) ficam como estão."""
    if all(max(p[:3]) - min(p[:3]) <= 8 for p in src.getdata() if p[3] >= 128):
        return src.copy()
    lum = [(0.299 * r + 0.587 * g + 0.114 * b, a) for r, g, b, a in src.getdata()]
    opaque = [l for l, a in lum if a >= 128]
    k = target / (sum(opaque) / len(opaque))
    out = Image.new("RGBA", (16, 16))
    out.putdata([(min(255, int(l * k)),) * 3 + (a,) for l, a in lum])
    return out

top = gray(tile(0, 0), 150)
overlay = gray(tile(6, 2), 150)
leaves = gray(tile(5, 3), 150)

# Terra só onde a franja é transparente: os dois quads nunca disputam o mesmo pixel.
dirt = tile(2, 0).copy()
dirt.putdata([(r, g, b, 0 if o[3] >= 128 else 255)
              for (r, g, b, a), o in zip(dirt.getdata(), overlay.getdata())])

# Só escreve em slot vazio, para nunca apagar uma textura do atlas.
slots = [tile(x, y).tobytes() for y in range(16) for x in range(16)]
placeholder = max(set(slots), key=slots.count)

for (x, y), t in {(12, 10): top, (13, 10): overlay, (14, 10): leaves, (15, 10): dirt}.items():
    old = tile(x, y)
    empty = old.tobytes() in (placeholder, t.tobytes()) or old.getchannel("A").getextrema()[1] < 128
    if not empty:
        raise SystemExit(f"O slot ({x}, {y}) já está em uso; escolha outro aqui e no render.cpp.")
    img.paste(t, (x * 16, y * 16))
img.save("terrain.png")
