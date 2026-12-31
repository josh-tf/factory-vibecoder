"""Draws the Vibe Terminal's own colours and prints (assets/T_VibeTerminalParts_*.png), the screen shown in its icons, and the Vibe
Phone's skin (assets/T_VibePhoneParts_*.png) and app (assets/T_VibePhoneScreen.png).

    ../.toolchains/py/bin/python scripts/make-icon-atlas.py

make-models.py runs it, and reads CELLS from it to place the UVs. The game's shared factory material has no beige, so the "light"
slot is a small atlas: plain colours, prints, one glowing cell and the VIBE key's glowing letters. Only the glow differs between the On and Off materials.
The phone is all atlas: what is in the hand can't use the factory material (make-assets.py), and is seen close up, so it has wear.
"""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SIZE = 1024
GLOW = {"On": (90, 255, 140), "Off": (22, 40, 30)}  # sRGB
SWATCHES = {"beige": (201, 184, 146), "tan": (158, 139, 104), "cream": (232, 222, 198), "yellow": (250, 196, 30), "coffee": (52, 27, 13), "ink": (18, 19, 18),
            "glow": GLOW["On"], "beak": (235, 100, 20),
            "brown": (92, 72, 52), "red": (176, 38, 26), "white": (240, 240, 235)}
KEYS = ("1234567890", "QWERTYUIOP", "ASDFGHJKL;", "ZXCVBNM,./")
# Pixels, from the top left: x, y, width, height.
PRINTS = {**{"key" + c: (i * 80, 256 + j * 80, 80, 80) for j, row in enumerate(KEYS) for i, c in enumerate(row)},
          "mug": (800, 256, 224, 160), "sticky": (800, 416, 160, 160), "stop": (0, 576, 160, 80), "yolo": (160, 576, 160, 80), "disk": (320, 576, 160, 160),
          "badge": (480, 576, 512, 80), "drive": (0, 976, 1000, 48), "warning": (0, 736, 400, 240), "vibe": (400, 736, 320, 176)}

# The phone's, as PRINTS: plain colours first, then what is drawn to fit one part.
PHONE = 2048
PHONE_CELLS = {"shell": (1024, 0, 256, 256), "orange": (1280, 0, 256, 256), "bumper": (1536, 0, 256, 256), "metal": (1792, 0, 256, 256),
               "gunmetal": (1024, 256, 128, 128), "black": (1152, 256, 128, 128), "lit": (1280, 256, 128, 128), "stop_red": (1408, 256, 128, 128), "flash": (1536, 256, 128, 128),
               "corner": (1024, 384, 1024, 192), "grip": (1024, 576, 1024, 192), "back": (0, 0, 960, 1920), "front": (1024, 1088, 480, 960),
               "face": (1504, 1088, 544, 288), "name": (1504, 1376, 544, 100), "lens": (1504, 1504, 256, 256)}
# Colour, metallic, roughness.
PHONE_LOOK = {"shell": (SWATCHES["beige"], 0, 135), "orange": ((214, 98, 22), 0, 140), "bumper": ((36, 37, 39), 0, 205), "metal": ((168, 168, 170), 255, 75), "gunmetal": ((58, 60, 64), 200, 100),
              "black": ((7, 8, 9), 0, 40), "lit": (GLOW["On"], 0, 120), "stop_red": (SWATCHES["red"], 0, 130), "flash": ((250, 244, 220), 0, 60)}
PHONE_LOOK.update(corner=PHONE_LOOK["orange"], grip=PHONE_LOOK["bumper"], back=PHONE_LOOK["shell"], front=PHONE_LOOK["shell"], face=PHONE_LOOK["black"], name=PHONE_LOOK["black"], lens=PHONE_LOOK["black"])

CORNER_EDGES = (.165, .263, .737, .835)  # down the "corner" strip, where make-models.py's wrap() puts the corners' four edges


def cells():
    """Name: (u0, v0, u1, v1) from the bottom left, as the parts kit has them. Colours are kept well inside, against mip bleed."""
    made = {}
    for i, name in enumerate(SWATCHES):
        x, y = i % 8 * 128, i // 8 * 128
        made[name] = ((x + 24) / SIZE, 1 - (y + 104) / SIZE, (x + 104) / SIZE, 1 - (y + 24) / SIZE)
    for name, (x, y, w, h) in PRINTS.items():
        made[name] = ((x + 2) / SIZE, 1 - (y + h - 2) / SIZE, (x + w - 2) / SIZE, 1 - (y + 2) / SIZE)
    return made


def phone_cells():
    inset = lambda name: 12 if name in list(PHONE_CELLS)[:9] else 2
    return {name: ((x + i) / PHONE, 1 - (y + h - i) / PHONE, (x + w - i) / PHONE, 1 - (y + i) / PHONE) for name, (x, y, w, h) in PHONE_CELLS.items() for i in (inset(name),)}


MONO = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf"


def face(pen, x, y, size, fill):
    """The >_< face, its middle at (x, y) and size wide."""
    s = size / 724
    for way in (1, -1):
        a, b = x - way * 362 * s, x - way * 172 * s
        pen.line(((a, y - 130 * s), (b, y), (a, y + 130 * s)), fill=fill, width=round(48 * s), joint="curve")
        for p in ((a, y - 130 * s), (b, y), (a, y + 130 * s)):
            pen.ellipse((p[0] - 24 * s, p[1] - 24 * s, p[0] + 24 * s, p[1] + 24 * s), fill=fill)
    pen.rectangle((x - 110 * s, y + 110 * s, x + 110 * s, y + 158 * s), fill=fill)


def draw_phone():
    import numpy as np
    from PIL import Image, ImageDraw, ImageFilter, ImageFont
    dice = np.random.default_rng(7)
    big = str(ROOT / "assets/vendor/BigShoulders/BigShoulders.ttf")

    def font(size, path=big):
        made = ImageFont.truetype(path, size)
        if path == big:
            made.set_variation_by_axes([800])
        return made

    def noise(w, h, grain):
        """0 to 1, in blobs about grain pixels wide."""
        small = Image.fromarray(dice.integers(0, 256, (h // grain + 2, w // grain + 2), dtype=np.uint8))
        return np.asarray(small.resize((w, h), Image.BICUBIC), dtype=np.float32) / 255

    colour = np.zeros((PHONE, PHONE, 3), np.float32)
    metal, rough, glow, height = (np.zeros((PHONE, PHONE), np.float32) for _ in range(4))
    for name, (x, y, w, h) in PHONE_CELLS.items():
        (rgb, shine, matt), at = PHONE_LOOK[name], (slice(y, y + h), slice(x, x + w))
        colour[at], metal[at], rough[at] = rgb, shine, matt
        plain = name in ("black", "lit", "flash", "face", "lens")
        if name == "lit":
            glow[at] = 255
        if plain:
            continue
        # Handled for years: grime in blobs, scuffs, and fine scratches.
        dirt = noise(w, h, 130) * .7 + noise(w, h, 24) * .3
        colour[at] *= (1.04 - .12 * dirt)[..., None]
        rough[at] += 30 * (dirt - .5)
        cut = Image.new("L", (w, h), 0)
        pen = ImageDraw.Draw(cut)
        for _ in range(w * h // 9000):
            a, b = dice.random() * w, dice.random() * h
            turn, long = dice.normal(.6, .7), dice.exponential(26) + 5
            pen.line((a, b, a + long * np.cos(turn), b + long * np.sin(turn)), fill=int(dice.integers(30, 150)), width=1)
        cut = np.asarray(cut.filter(ImageFilter.GaussianBlur(.6)), dtype=np.float32) / 255
        light = np.array((128, 128, 128) if name in ("bumper", "grip", "gunmetal") else (240, 232, 215), np.float32)
        colour[at] += (light - colour[at]) * (cut * .5)[..., None]
        rough[at] += 50 * cut
        height[at] -= cut * 1.2
        if name in ("bumper", "grip"):  # moulded grain
            height[at] += noise(w, h, 3) * 1.6
        # Worn edges: rubbed pale first, then chipped through to the dark under it.
        edge = None
        if name in ("back", "front"):  # 84 x 168 mm less a bevel, with round corners
            scale = w / 84
            out = [np.maximum(abs(np.arange(n) - n / 2) / scale - (n / scale / 2 - 1.4 - 12.6), 0) for n in (w, h)]
            edge = abs(np.hypot(out[0][None], out[1][:, None]) - 12.6) * scale
        if name == "corner":  # its edges run along the strip, where wrap() puts the profile's corners
            rows = np.arange(h)[:, None] / h
            edge = np.min([abs(rows - v) for v in CORNER_EDGES], axis=0) * h * np.ones((1, w))
        if edge is not None:
            reach = {"back": 22, "front": 9, "corner": 11}[name]
            patch = noise(w, h, 150) * .6 + noise(w, h, 45) * .25 + noise(w, h, 8) * .15  # long rubs, not spots
            rub = np.clip(1.15 - edge / reach, 0, 1) * np.clip(patch * 1.9 - .45, 0, 1)
            colour[at] += (np.array((244, 220, 190), np.float32) - colour[at]) * (np.clip(rub * 1.2 - .25, 0, .5))[..., None]
            chip = np.clip((rub - .78) * 12, 0, 1)
            colour[at] += (np.array((74, 70, 66), np.float32) - colour[at]) * chip[..., None]
            rough[at] += 40 * chip
            height[at] -= 3 * chip

    ink = Image.new("RGBA", (PHONE, PHONE), (0, 0, 0, 0))  # prints, over all that; a little of the wear shows through
    pen = ImageDraw.Draw(ink)
    dark, orange = SWATCHES["ink"], PHONE_LOOK["orange"][0]
    mm = 960 / 84  # the back is 84 x 168 mm, seen from behind
    place = lambda x, z: (480 + x * mm, 960 - z * mm)
    pen.text(place(22.5, 61), "VIBE", font=font(172), fill=dark, anchor="mm")
    pen.text(place(22.5, 48), "PHONE", font=font(130), fill=dark, anchor="mm")
    pen.rectangle((*place(10, 41.2), *place(35, 40)), fill=orange)
    pen.text(place(22.5, 35.6), "RATED FOR DROPS", font=font(44), fill=dark, anchor="mm")
    pen.text(place(22.5, 31.2), "AND OPINIONS", font=font(44), fill=dark, anchor="mm")
    x0, y0 = map(round, place(-21, -67.5))
    x1, y1 = map(round, place(21, -76))
    stripes = Image.new("RGB", (x1 - x0, y1 - y0), SWATCHES["yellow"])
    bar = ImageDraw.Draw(stripes)
    for i in range(-3, 12):
        bar.polygon([(i * 64, y1 - y0), (i * 64 + 32, y1 - y0), (i * 64 + 32 + 97, 0), (i * 64 + 97, 0)], fill=dark)
    ink.paste(stripes, (x0, y0))
    x, y, w, h = PHONE_CELLS["name"]
    pen.text((x + w / 2, y + h / 2), "VIBE PHONE", font=font(92), fill=SWATCHES["cream"], anchor="mm")
    x, y, w, h = PHONE_CELLS["lens"]
    for r, rgb in ((124, (10, 11, 13)), (100, (24, 26, 30)), (92, (7, 9, 16)), (70, (20, 30, 62)), (52, (9, 13, 30)), (34, (3, 4, 8))):
        pen.ellipse((x + w / 2 - r, y + h / 2 - r, x + w / 2 + r, y + h / 2 + r), fill=rgb)
    pen.ellipse((x + 78, y + 72, x + 108, y + 98), fill=(120, 150, 210))
    pen.ellipse((x + 150, y + 154, x + 162, y + 166), fill=(90, 70, 130))
    over = np.asarray(ink, dtype=np.float32)
    worn = np.clip(1.25 - .4 * noise(PHONE, PHONE, 7) * noise(PHONE, PHONE, 60) * 2, .35, 1)
    worn[PHONE_CELLS["lens"][1]:, PHONE_CELLS["lens"][0]:] = 1
    alpha = over[..., 3:] / 255 * worn[..., None]
    colour += (over[..., :3] - colour) * alpha

    lit = Image.new("L", (PHONE, PHONE), 0)  # the face on the back glows
    x, y, w, h = PHONE_CELLS["face"]
    face(ImageDraw.Draw(lit), x + w / 2, y + h / 2 - 6, 400, 255)
    lit = np.asarray(lit, dtype=np.float32)
    colour += (np.array(GLOW["On"], np.float32) - colour) * (lit / 255)[..., None]
    glow = np.maximum(glow, lit)

    picture = lambda a: Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))
    picture(colour).save(ROOT / "assets/T_VibePhoneParts_BC.png", optimize=True)
    Image.merge("RGB", [picture(a) for a in (metal, rough, glow)]).save(ROOT / "assets/T_VibePhoneParts_Refl.png", optimize=True)
    down, right = np.gradient(height)
    normal = np.stack((-right, -down, np.full_like(height, 4)), -1)  # green down, as Unreal's
    normal /= np.linalg.norm(normal, axis=-1, keepdims=True)
    picture(normal * 127.5 + 128).save(ROOT / "assets/T_VibePhoneParts_N.png", optimize=True)
    Image.new("RGB", (16, 16), (255, 0, 0)).save(ROOT / "assets/T_VibePhoneParts_AOMasks.png")  # AO, and no paint

    # The app. At arm's length the screen is some 250 px wide, so little and large.
    screen = Image.new("RGB", (1024, 2048), (3, 14, 8))
    pen, green, dim, faint = ImageDraw.Draw(screen), GLOW["On"], (60, 180, 95), (14, 58, 32)
    say = lambda x, y, words, size, fill, anchor="ls": pen.text((x, y), words, font=font(size, MONO), fill=fill, anchor=anchor)
    pen.rectangle((0, 0, 1024, 210), fill=(8, 34, 19))
    pen.rectangle((0, 206, 1024, 212), fill=dim)
    say(64, 156, "VIBECODER", 100, green)
    pen.rectangle((834, 88, 940, 142), outline=green, width=8)
    pen.rectangle((940, 104, 952, 126), fill=green)
    pen.rectangle((850, 104, 898, 126), fill=green)
    # The viewfinder: what the camera sees, which is mostly itself.
    left, top, right, bottom = 72, 290, 952, 1240
    pen.rectangle((left, top, right, bottom), fill=(5, 24, 14))
    for i in (1, 2):
        pen.line((left + 880 * i // 3, top, left + 880 * i // 3, bottom), fill=faint, width=4)
        pen.line((left, top + 950 * i // 3, right, top + 950 * i // 3), fill=faint, width=4)
    for x, way in ((left, 1), (right, -1)):
        for y, up in ((top, 1), (bottom, -1)):
            pen.line(((x, y + up * 170), (x, y), (x + way * 170, y)), fill=green, width=22, joint="curve")
    face(pen, 512, 740, 640, green)
    pen.ellipse((left + 50, top + 52, left + 88, top + 90), fill=(255, 70, 50))
    say(left + 110, top + 94, "LOOKING", 62, dim)
    say(right - 50, bottom - 54, "x1.0", 62, dim, "rs")
    say(72, 1385, "> what is this", 74, green)
    say(72, 1500, "a belt. it is full.", 74, dim)
    say(72, 1615, "* vibing", 74, dim)
    pen.rounded_rectangle((60, 1740, 964, 1910), 28, outline=green, width=9, fill=(6, 28, 16))
    say(112, 1856, ">", 96, green)
    pen.rectangle((194, 1784, 246, 1866), fill=green)
    pen.rounded_rectangle((352, 1976, 672, 1990), 7, fill=dim)
    for y in range(0, 2048, 8):
        pen.line(((0, y), (1024, y)), fill=(2, 10, 6), width=1)
    screen.save(ROOT / "assets/T_VibePhoneScreen.png", optimize=True)


def draw():
    from PIL import Image, ImageDraw, ImageFont
    big = str(ROOT / "assets/vendor/BigShoulders/BigShoulders.ttf")

    def font(size, path=big):
        made = ImageFont.truetype(path, size)
        if path == big:
            made.set_variation_by_axes([800])
        return made
    colour = Image.new("RGB", (SIZE, SIZE), SWATCHES["beige"])
    pen = ImageDraw.Draw(colour)
    for i, rgb in enumerate(SWATCHES.values()):
        pen.rectangle((i % 8 * 128, i // 8 * 128, i % 8 * 128 + 127, i // 8 * 128 + 127), fill=rgb)

    def print_(name, back, lines):
        """lines: (words, size, colour, down to its middle as a share[, across])."""
        x, y, w, h = PRINTS[name]
        pen.rectangle((x, y, x + w - 1, y + h - 1), fill=SWATCHES.get(back, back))
        for words, size, ink, at, *across in lines:
            pen.text((x + w * (across[0] if across else .5), y + h * at), words, font=font(size), fill=SWATCHES.get(ink, ink), anchor="mm")
    for row in KEYS:
        for c in row:
            print_("key" + c, "cream", ((c, 58, "ink", .5),))
    print_("stop", "brown", (("STOP", 56, "cream", .5),))
    print_("yolo", "red", (("YOLO", 56, "white", .5),))
    print_("mug", "cream", (("10x", 130, "red", .42), ("ENGINEER", 40, "ink", .86)))
    print_("sticky", "yellow", (("IT WORKS.", 38, "ink", .3), ("DON'T", 38, "ink", .55), ("ASK WHY", 38, "ink", .8)))
    print_("disk", "white", (("FINAL", 44, "ink", .22), ("FINAL_v2", 40, "ink", .5), ("REAL", 44, "red", .78)))
    print_("badge", "ink", (("VIBE TERMINAL", 66, "cream", .5),))
    print_("drive", "ink", (("A: GOOD IDEAS", 42, "cream", .5, .24), ("B: EVERYTHING ELSE", 42, "cream", .5, .76)))
    print_("warning", "yellow", (("CAUTION", 76, "ink", .19), ("NO USER-SERVICEABLE", 42, "ink", .46), ("PARTS INSIDE.", 42, "ink", .64), ("ASK IT NICELY.", 42, "red", .84)))
    glows = Image.new("L", (SIZE, SIZE), 0)
    at = list(SWATCHES).index("glow")
    spot = (at % 8 * 128, at // 8 * 128, at % 8 * 128 + 127, at // 8 * 128 + 127)
    print_("vibe", "ink", ())
    x, y, w, h = PRINTS["vibe"]
    ImageDraw.Draw(glows).rectangle(spot, fill=255)
    ImageDraw.Draw(glows).text((x + w / 2, y + h / 2), "VIBE", font=font(170), fill=255, anchor="mm")
    for name, rgb in GLOW.items():
        colour.paste(rgb, (0, 0, SIZE, SIZE), glows)
        colour.save(ROOT / ("assets/T_VibeTerminalParts%s_BC.png" % name), optimize=True)
    plain = lambda level: Image.new("L", (SIZE, SIZE), level)
    Image.merge("RGB", (plain(0), plain(140), glows)).save(ROOT / "assets/T_VibeTerminalParts_Refl.png", optimize=True)  # metallic, roughness, light
    Image.new("RGB", (16, 16), (255, 0, 0)).save(ROOT / "assets/T_VibeTerminalParts_AOMasks.png")  # AO, and no paint
    Image.new("RGB", (16, 16), (128, 128, 255)).save(ROOT / "assets/T_VibeTerminalParts_N.png")

    # The icons' screen: a face that is also a prompt. Drawn big, as the build menu shows it at 86 px.
    screen = Image.new("RGB", (1024, 768), (3, 14, 8))
    pen, green = ImageDraw.Draw(screen), GLOW["On"]
    w = 34
    for x, d in ((150, 1), (874, -1)):
        pen.line(((x, 200), (x + d * 190, 330), (x, 460)), fill=green, width=w + 14, joint="curve")
        for p in ((x, 200), (x, 460)):
            pen.ellipse((p[0] - 24, p[1] - 24, p[0] + 24, p[1] + 24), fill=green)
    pen.rectangle((402, 440, 622, 440 + w + 14), fill=green)
    mono = font(64, "/usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf")
    pen.text((110, 610), "* vibing", font=mono, fill=(60, 180, 95), anchor="ls")
    for y in range(0, 768, 8):
        pen.line(((0, y), (1024, y)), fill=(2, 10, 6), width=2)
    screen.save(ROOT / "assets/icon-screen.png", optimize=True)


if __name__ == "__main__":
    draw()
    draw_phone()
