
from PIL import Image
import struct

img = Image.open("terrain.png").convert("RGBA")

with open("data/texture.bin", "wb") as f:
    for r, g, b, a in img.getdata():
        color = (
            ((b >> 3) << 10) |
            ((g >> 3) << 5) |
            (r >> 3)
        )

        if a >= 128:
            color |= 0x8000

        f.write(struct.pack("<H", color))

print("Textura RGBA5551 convertida!")

