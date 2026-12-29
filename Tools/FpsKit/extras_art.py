"""Draws the art of the kit's Extras: the note, the coins, the keypad, the monitor, the
security camera, the checkpoint, the glass pane, the reloading pistol's icon, and the
box models (crate, platform, jump pad). The icon is Freedoom's pistol recoloured and the
models wear Freedoom's textures (BSD-3-Clause, see Assets/Freedoom/COPYING.txt).

usage: python extras_art.py <Assets folder>        Needs Pillow.
Writes only to Assets/Extras/Art and Assets/Extras/Models.
"""
import os
import sys

from PIL import Image, ImageDraw

assets = sys.argv[1]
art, models = os.path.join(assets, "Extras/Art"), os.path.join(assets, "Extras/Models")
os.makedirs(art, exist_ok=True)
os.makedirs(models, exist_ok=True)


def new(w, h, color=(0, 0, 0, 0)):
    image = Image.new("RGBA", (w, h), color)
    return image, ImageDraw.Draw(image)


def save(image, name):
    image.save(os.path.join(art, name + ".png"))


DARK, STEEL, LIGHT = (28, 30, 34, 255), (74, 78, 86, 255), (120, 126, 136, 255)

# ── Note: a sheet of paper ──
image, d = new(16, 20)
d.polygon([(1, 1), (14, 0), (15, 18), (2, 19)], fill=(222, 210, 170, 255), outline=(120, 104, 70, 255))
for y in range(4, 17, 3):
    d.line([(4, y), (12 - (y % 2) * 2, y)], fill=(96, 80, 60, 255))
save(image, "Note")

# ── Coins ──
image, d = new(20, 14)
for x, y in ((1, 8), (9, 8), (5, 4), (4, 1)):
    d.ellipse([x, y, x + 9, y + 5], fill=(236, 184, 44, 255), outline=(120, 82, 12, 255))
    d.line([(x + 3, y + 2), (x + 6, y + 2)], fill=(255, 236, 140, 255))
save(image, "Coins")


# ── Keypad ──
def keypad(lamp):
    image, d = new(20, 28, STEEL)
    d.rectangle([0, 0, 19, 27], outline=DARK)
    d.line([(1, 1), (18, 1)], fill=LIGHT)
    d.rectangle([3, 3, 16, 8], fill=lamp, outline=DARK)
    for row in range(4):
        for column in range(3):
            x, y = 3 + column * 5, 11 + row * 4
            d.rectangle([x, y, x + 3, y + 2], fill=(186, 190, 196, 255))
    return image


save(keypad((190, 40, 30, 255)), "Keypad")
save(keypad((60, 210, 80, 255)), "Keypad Open")

# ── Terminal and monitor: a screen in a steel case ──
image, d = new(40, 34, STEEL)
d.rectangle([0, 0, 39, 33], outline=DARK)
d.rectangle([3, 3, 36, 26], fill=(8, 26, 14, 255), outline=DARK)
for i, width in enumerate((24, 16, 28, 11, 20)):
    d.line([(6, 7 + i * 4), (6 + width, 7 + i * 4)], fill=(70, 220, 100, 255))
d.rectangle([30, 29, 34, 30], fill=(80, 230, 100, 255))
save(image, "Terminal")

image, d = new(48, 36, STEEL)
d.rectangle([0, 0, 47, 35], outline=DARK)
for column in range(2):
    for row in range(2):
        x, y = 3 + column * 22, 3 + row * 14
        d.rectangle([x, y, x + 19, y + 11], fill=(36, 52, 60, 255), outline=DARK)
        d.polygon([(x + 1, y + 10), (x + 7, y + 5), (x + 12, y + 5), (x + 18, y + 10)], fill=(78, 100, 108, 255))
        d.point((x + 17, y + 2), fill=(230, 50, 40, 255))
d.rectangle([20, 32, 27, 33], fill=(230, 60, 40, 255))
save(image, "Security Monitor")

# ── Security camera, seen from the front ──
image, d = new(16, 16)
d.rectangle([6, 0, 9, 5], fill=STEEL)
d.rectangle([1, 5, 14, 14], fill=LIGHT, outline=DARK)
d.ellipse([4, 6, 11, 13], fill=DARK)
d.point((7, 8), fill=(150, 190, 220, 255))
d.point((13, 6), fill=(255, 40, 30, 255))
save(image, "Security Camera")


# ── Checkpoint: a post with a lamp ──
def checkpoint(lamp, core):
    image, d = new(16, 52)
    d.rectangle([2, 48, 13, 51], fill=STEEL, outline=DARK)
    d.rectangle([6, 14, 9, 48], fill=LIGHT, outline=DARK)
    d.rectangle([2, 1, 13, 14], fill=lamp, outline=DARK)
    d.rectangle([5, 4, 10, 11], fill=core)
    return image


save(checkpoint((70, 60, 50, 255), (110, 90, 70, 255)), "Checkpoint")
save(checkpoint((40, 170, 230, 255), (200, 245, 255, 255)), "Checkpoint Used")

# ── Glass pane: a steel frame, streaks and see-through glass ──
image, d = new(64, 64, (150, 200, 215, 70))
for x, wide in ((8, 3), (15, 1), (38, 2)):
    d.polygon([(x, 62), (x + wide, 62), (x + 18 + wide, 2), (x + 18, 2)], fill=(190, 222, 236, 255))
d.rectangle([0, 0, 63, 63], outline=DARK)
d.rectangle([1, 1, 62, 62], outline=LIGHT)
save(image, "Glass")

# ── Glass shards and wood splinters for the debris ──
image, d = new(8, 8)
d.polygon([(1, 7), (4, 0), (7, 5)], fill=(200, 235, 245, 230))
save(image, "Shard")
image, d = new(8, 8)
d.polygon([(0, 5), (6, 0), (7, 2), (2, 7)], fill=(134, 92, 50, 255))
save(image, "Splinter")

# ── The reloading pistol: the pistol, in blue steel ──
image = Image.open(os.path.join(assets, "Sprites/Pickups/Pistol/A.png")).convert("RGBA")
pixels = image.load()
for y in range(image.height):
    for x in range(image.width):
        r, g, b, a = pixels[x, y]
        grey = (r + g + b) // 3
        pixels[x, y] = (grey * 7 // 10, grey * 9 // 10, min(255, grey * 14 // 10 + 14), a)
save(image, "Service Pistol")


# ── Box models: a side texture and a top texture ──
def box(name, w, h, d, side, top):
    x, z = w / 2, d / 2
    corners = [(-x, 0, -z), (x, 0, -z), (x, 0, z), (-x, 0, z), (-x, h, -z), (x, h, -z), (x, h, z), (-x, h, z)]
    faces = [("side", (1, 0, 4, 5), (0, 0, -1)), ("side", (2, 1, 5, 6), (1, 0, 0)), ("side", (3, 2, 6, 7), (0, 0, 1)),
             ("side", (0, 3, 7, 4), (-1, 0, 0)), ("top", (4, 7, 6, 5), (0, 1, 0)), ("top", (0, 1, 2, 3), (0, -1, 0))]
    lines = [f"mtllib {name}.mtl", f"o {name}"]
    lines += ["v %g %g %g" % c for c in corners] + ["vt 0 0", "vt 1 0", "vt 1 1", "vt 0 1"]
    lines += ["vn %g %g %g" % normal for _, _, normal in faces]
    for i, (material, corner, _) in enumerate(faces, 1):
        lines += [f"usemtl {material}", "f " + " ".join(f"{c + 1}/{t}/{i}" for t, c in enumerate(corner, 1))]
    open(os.path.join(models, name + ".obj"), "w", newline="\n").write("\n".join(lines) + "\n")
    text = ""
    for material, texture in (("side", side), ("top", top)):
        file = f"{name} {material}.png"
        source, crop = texture
        picture = Image.open(os.path.join(assets, source)).convert("RGBA")
        (picture.crop(crop) if crop else picture).save(os.path.join(models, file))
        text += f"newmtl {material}\nKa 1 1 1\nKd 1 1 1\nmap_Kd {file}\n\n"
    open(os.path.join(models, name + ".mtl"), "w", newline="\n").write(text)


crate = ("Textures/Crates/CRATE1.png", None)
box("Crate", 64, 64, 64, crate, crate)
steel = "Textures/Technology/COMPSPAN.png"
box("Platform", 128, 12, 128, (steel, (0, 0, 32, 16)), ("Textures/Crates/CRATOP1.png", None))
image, d = new(64, 64, STEEL)
d.rectangle([0, 0, 63, 63], outline=DARK, width=3)
for i in range(3):
    y = 14 + i * 14
    d.polygon([(32, y - 6), (52, y + 8), (52, y + 14), (32, y), (12, y + 14), (12, y + 8)], fill=(250, 190, 40, 255))
save(image, "Jump Pad")
box("Jump Pad", 64, 6, 64, (steel, (0, 0, 32, 16)), ("Extras/Art/Jump Pad.png", None))
print("OK")
