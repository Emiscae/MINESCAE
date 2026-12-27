
from PIL import Image
import struct

img = Image.open("terrain.png").convert("RGBA")

data = bytearray()
for r, g, b, a in img.getdata():
    color = ((b >> 3) << 10) | ((g >> 3) << 5) | (r >> 3)
    if a >= 128:
        color |= 0x8000
    data += struct.pack("<H", color)

def lz77(data):
    """LZ77 no formato da BIOS do DS (tipo 0x10)."""
    out = bytearray([0x10]) + len(data).to_bytes(3, "little")
    seen = {}
    pos = 0

    def remember(p):
        seen.setdefault(bytes(data[p:p + 3]), []).append(p)

    while pos < len(data):
        flags_at = len(out)
        out.append(0)
        for bit in range(8):
            if pos >= len(data):
                break
            best, distance = 0, 0
            for p in reversed(seen.get(bytes(data[pos:pos + 3]), [])):
                if pos - p > 4096:
                    break
                n = 0
                while n < 18 and pos + n < len(data) and data[p + n] == data[pos + n]:
                    n += 1
                if n > best:
                    best, distance = n, pos - p
                    if n == 18:
                        break
            if best >= 3:
                out[flags_at] |= 0x80 >> bit
                out.append(((best - 3) << 4) | ((distance - 1) >> 8))
                out.append((distance - 1) & 255)
            else:
                best = 1
                out.append(data[pos])
            for p in range(pos, pos + best):
                remember(p)
            pos += best
    return out

packed = lz77(data)
with open("data/texture_lz.bin", "wb") as f:
    f.write(packed)

print(f"Textura convertida: {len(data)} -> {len(packed)} bytes")
