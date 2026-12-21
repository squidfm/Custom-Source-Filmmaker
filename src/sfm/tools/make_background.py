"""Makes the loading background of mod_sfm (materials/console/background01*.vtf).

Needs Pillow. Run from the repository root: python src/sfm/tools/make_background.py
"""
import os
import struct
from PIL import Image, ImageDraw, ImageFont

OUT = "game/mod_sfm/materials/console"


def write_vtf(path, image):
    """VTF 7.2, BGR888, no mipmaps"""
    w, h = image.size
    header = b"VTF\0" + struct.pack("<3I", 7, 2, 80)
    flags = 0x0004 | 0x0008 | 0x0100 | 0x0200  # clamp s, clamp t, no mipmaps, no lod
    header += struct.pack("<2H I 2H", w, h, flags, 1, 0)
    header += b"\0" * 4 + struct.pack("<3f", 0.1, 0.1, 0.1) + b"\0" * 4
    header += struct.pack("<f i B i 2B H", 1.0, 3, 1, -1, 0, 0, 1)
    header = header.ljust(80, b"\0")
    r, g, b = image.convert("RGB").split()
    with open(path, "wb") as f:
        f.write(header + Image.merge("RGB", (b, g, r)).tobytes())


def background(aspect):
    # Stored square, the engine stretches it to the window
    w, h = int(1024 * aspect), 1024
    im = Image.new("RGB", (w, h), (32, 32, 32))
    d = ImageDraw.Draw(im)
    try:
        font = ImageFont.truetype("DejaVuSans.ttf", 44)
    except OSError:
        font = ImageFont.load_default()
    text = "Source Filmmaker"
    box = d.textbbox((0, 0), text, font=font)
    d.text(((w - box[2]) / 2, h / 2 - 40), text, fill=(210, 210, 210), font=font)
    d.rectangle((w / 2 - 150, h / 2 + 34, w / 2 + 150, h / 2 + 36), fill=(255, 176, 64))
    return im.resize((1024, 1024), Image.LANCZOS)


def loading():
    """The small sign in the corner while the engine starts"""
    im = Image.new("RGB", (256, 32), (32, 32, 32))
    try:
        font = ImageFont.truetype("DejaVuSans.ttf", 18)
    except OSError:
        font = ImageFont.load_default()
    ImageDraw.Draw(im).text((8, 5), "Loading...", fill=(150, 150, 150), font=font)
    return im


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    write_vtf(OUT + "/background01.vtf", background(4 / 3))
    write_vtf(OUT + "/background01_widescreen.vtf", background(16 / 9))
    write_vtf(OUT + "/startup_loading.vtf", loading())
