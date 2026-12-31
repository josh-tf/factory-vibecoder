"""Builds the Vibe Terminal, the Vibe Phone and their icons. Headless Blender 4.3:

    blender -b --factory-startup --python scripts/make-models.py [-- preview-dir [view ...]]

Output: assets/SM_VibeTerminal.obj, assets/SM_VibePhone.obj, assets/lods/, assets/models.json (all read by make-assets.py; the window and the building take
their numbers from models.json too), the atlas (make-icon-atlas.py) and assets/icons/. With preview-dir it writes previews there
instead of the icons and LODs; the phone's views start with "phone". Authoring only: the results are committed, so a build needs none of this. It needs the shared parts kit
(../tools/blender-parts, in the satisfactory folder).

Built in cm in Blender's axes with the front at -Y, which Unreal's OBJ import mirrors to the design's +Y; models.json is in Unreal's
axes. Slots: "factory" (the game's shared factory material by its atlas cells; "primary" and "secondary" take paint) and "light"
(our own atlas: beige, prints and the glow).

The phone is built in mm, ten times its size, as the kit's gaps are for buildings, and standing with its screen to -Y; phone() then
shrinks and turns it to the code's axes: the screen to -X, the cameras to +X. Slots: "light" (its own atlas) and "screen" (the app).
"""
import importlib.util
import json
import math
import subprocess
import sys
from pathlib import Path

import bmesh
import bpy
from mathutils import Matrix, Vector

ROOT = Path(__file__).resolve().parents[1]
TOP = next(p for p in ROOT.parents if (p / "tools/blender-parts").exists())  # the satisfactory folder, from a worktree too
sys.dont_write_bytecode = True
sys.path.insert(0, str(TOP / "tools/blender-parts"))
from icons import shoot  # noqa: E402
from parts import *  # noqa: E402,F403

_spec = importlib.util.spec_from_file_location("atlas", ROOT / "scripts/make-icon-atlas.py")
atlas = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(atlas)
OURS, PHONE = atlas.cells(), atlas.phone_cells()
assert not PHONE.keys() & (OURS.keys() | CELLS.keys())  # one table for all
CELLS.update({**OURS, **PHONE})

# The live display, in Unreal's axes: its middle, size and lean back in degrees. The bezel's opening is a little smaller, with round
# corners, so it hides the display's square ones; the dark face behind the display is BEHIND it, along its normal.
SCREEN, WIDE, HIGH, LEAN, CORNER, BEHIND = (0, 0, 114), 64, 48, 10, 5, 1
DESK = 68  # the height of its top
WIRE = (-51, -32, 90)  # where a power line ends, on the insulator
# Simple collision (centre, size), for the build gun, the Use key and the player.
BOXES = [((0, -5, 31), (88, 66, 62)), ((0, 2, 65), (120, 96, 6)), ((-12, 32, 72), (90, 32, 9)), ((0, -20, 112), (90, 58, 72))]

# The phone's, in Unreal's axes and cm: the glass faces -X, sunk under a black rim whose opening is OVER smaller on each side.
GLASS, GLASS_WIDE, GLASS_HIGH, GLASS_CORNER, OVER = (-.87, 0, 0), 6.8, 13.6, .6, .03


def meshes():
    return [o for o in bpy.data.objects if o.type == "MESH"]


def turned(objects, matrix):
    for obj in objects:
        obj.data.transform(matrix)
    return objects


def since(before):
    return [o for o in meshes() if o not in before]


def rounded(w, h, r, x=0, z=0, steps=3):
    """A rectangle with round corners, as points round (x, z)."""
    out = []
    for cx, cz, start in ((w / 2 - r, h / 2 - r, 0), (-w / 2 + r, h / 2 - r, 90), (-w / 2 + r, -h / 2 + r, 180), (w / 2 - r, -h / 2 + r, 270)):
        for i in range(steps + 1):
            a = math.radians(start + 90 * i / steps)
            out.append((x + cx + r * math.cos(a), z + cz + r * math.sin(a)))
    return out


def loft(sections, cell, axis=1, closed=False, smooth=False):
    """A skin over (outline, depth) sections with as many points each. The outline is in the two axes other than axis, in order.
    closed: the last section joins the first, which makes a frame; otherwise both ends are capped."""
    def at(p, d):
        return (d, *p) if axis == 0 else (p[0], d, p[1]) if axis == 1 else (*p, d)
    bm = bmesh.new()
    loops = [[bm.verts.new(at(p, d)) for p in line] for line, d in sections]
    n = len(loops[0])
    for a, b in zip(loops, loops[1:] + loops[:1] if closed else loops[1:]):
        for i in range(n):
            bm.faces.new((a[i], a[(i + 1) % n], b[(i + 1) % n], b[i]))
    if not closed:
        bm.faces.new(loops[0])
        bm.faces.new(loops[-1])
    obj = add(bm, cell, smooth=smooth)
    if smooth:
        obj.data.set_sharp_from_angle(angle=math.radians(35))
    return obj


def slab(w, h, r, low, high, cell, axis=2, x=0, z=0, bevel=1.0):
    """A rounded plate from low to high along axis, its edges taken off."""
    line, small = rounded(w, h, r, x, z), rounded(w - 2 * bevel, h - 2 * bevel, max(.1, r - bevel), x, z)
    return loft([(small, low), (line, low + bevel), (line, high - bevel), (small, high)], cell, axis)


def tube(points, radius, cell, sides=8, steps=4):
    """A cable or handle through the points, bent smoothly (Catmull-Rom)."""
    p = [Vector(q) for q in points]
    p = [2 * p[0] - p[1], *p, 2 * p[-1] - p[-2]]
    line = []
    for a, b, c, d in zip(p, p[1:], p[2:], p[3:]):
        for i in range(steps):
            t = i / steps
            line.append(.5 * (2 * b + (c - a) * t + (2 * a - 5 * b + 4 * c - d) * t * t + (3 * b - a - 3 * c + d) * t ** 3))
    line.append(p[-2])
    bm = bmesh.new()
    loops, side = [], None
    for i, at in enumerate(line):
        along = (line[min(i + 1, len(line) - 1)] - line[max(i - 1, 0)]).normalized()
        side = (along.orthogonal() if side is None else side - along * side.dot(along)).normalized()
        up = along.cross(side)
        loops.append([bm.verts.new(at + radius * (math.cos(a) * side + math.sin(a) * up)) for a in (j * math.tau / sides for j in range(sides))])
    for a, b in zip(loops, loops[1:]):
        for i in range(sides):
            bm.faces.new((a[i], a[(i + 1) % sides], b[(i + 1) % sides], b[i]))
    bm.faces.new(loops[0])
    bm.faces.new(loops[-1])
    obj = add(bm, cell, smooth=True)
    obj.data.set_sharp_from_angle(angle=math.radians(50))
    return obj


def printed(name, w, h, thick, edge):
    """A plate on the origin, facing +Z with its top to +Y, with a print of ours on its face. edge: the sides' colour."""
    obj = box((0, 0, thick / 2), (w, h, thick), edge, 0)
    u0, v0, u1, v1 = OURS[name]
    uv = obj.data.uv_layers[0].data
    for face in obj.data.polygons:
        for loop in face.loop_indices if face.normal.z > .5 else ():
            at = obj.data.vertices[obj.data.loops[loop].vertex_index].co
            uv[loop].uv = u0 + (at.x / w + .5) * (u1 - u0), v0 + (at.y / h + .5) * (v1 - v0)
    return obj


STAND = Matrix.Rotation(math.pi / 2, 4, "X")  # from lying face up to standing with its face to -Y


def on_front(obj, x, y, z, tilt=0):
    return turned([obj], Matrix.Translation((x, y, z)) @ Matrix.Rotation(math.radians(tilt), 4, "Y") @ STAND)[0]


def on_back(obj, x, y, z):
    return turned([obj], Matrix.Translation((x, y, z)) @ Matrix.Rotation(math.pi, 4, "Z") @ STAND)[0]


def screw(x, y, z, facing=(0, -1, 0), radius=1.0):
    place = Matrix.Translation((x, y, z)) @ Vector(facing).to_track_quat("Z", "Y").to_matrix().to_4x4()
    turned([lathe(0, 0, [(0, -.3), (radius, -.3), (radius, .35), (0, .6)], "chrome", 6, False)], place)


def cabinet():
    """The pedestal: a foot, a beige cabinet with two disk drives and an orange door, vents in its sides, the fan at the back."""
    slab(96, 76, 6, 0, 3.5, "steel", 2, 0, 5)
    slab(84, 64, 4, 3, 8, "secondary", 2, 0, 5)
    for x in (-43, 43):
        for y in (-26, 36):
            screw(x, y, 3.4, (0, 0, 1), 1.5)
    slab(82, 58, 5, 7.5, DESK - 6, "beige", 2, 0, 5, 1.4)
    front, back = -24, 34
    # Dual drives in a dark panel.
    slab(72, 20, 2.5, front - 2, front + 2, "secondary", 1, 0, 48, .8)
    for side in (-1, 1):
        x = side * 17.5
        slab(32, 14, 1.2, front - 3.6, front - 1, "steel", 1, x, 49.5, .5)
        box((x, front - 3.7, 51), (27, .8, 1.6), "ink", 0)
        slab(8, 5.5, 1, front - 5.4, front - 3, "beige", 1, x, 50.1, .5)  # the lever over the slot
        box((x - 12, front - 3.8, 45.5), (2.6, 1, 1.3), "glow", .2)
    # A disk left in drive B.
    on_front(printed("disk", 9, .8, 6, "ink"), 25, front - 3, 51)
    on_front(printed("drive", 68, 3.3, .5, "ink"), 0, front - 1.8, 40.4)
    # The orange door, its louvres and handle.
    slab(72, 26, 2.5, front - 1.8, front + 2, "primary", 1, 0, 22, .8)
    for i in range(6):
        obj = box((0, 0, 0), (40, 1.6, 2), "secondary", 0)
        turned([obj], Matrix.Translation((-10, front - 2.1, 13 + i * 3.6)) @ Matrix.Rotation(math.radians(-24), 4, "X"))
    slab(9, 16, 1.5, front - 2.4, front - 1, "steel", 1, 25, 22, .4)
    tube([(25, front - 2, 16.5), (25, front - 5, 17.5), (25, front - 5, 26.5), (25, front - 2, 27.5)], .9, "chrome")
    for x in (-33.6, 33.6):
        for z in (11.5, 32.5):
            screw(x, front - 1.8, z)
    # The sides' louvres.
    for side in (-1, 1):
        slab(38, 30, 2, side * 41 - .8, side * 41 + .8, "secondary", 0, 5, 27, .4)
        for i in range(7):
            obj = box((0, 0, 0), (1.4, 33, 2), "beige", 0)
            turned([obj], Matrix.Translation((side * 41.9, 5, 15 + i * 4)) @ Matrix.Rotation(math.radians(side * 24), 4, "Y"))
        for y in (-12.4, 22.4):
            for z in (14, 40):
                screw(side * 41.8, y, z, (side, 0, 0), .9)
    # The back: a panel with the fan, the caution plate, and where the cables go in.
    slab(72, 48, 3, back - 2, back + 1.6, "secondary", 1, 0, 34.5, .8)
    lie = Matrix.Translation((-17, back + 1.4, 34)) @ Matrix.Rotation(-math.pi / 2, 4, "X")
    fan = [ring(0, 0, 12.4, 15, 0, 2.2, "steel", 24, .6), lathe(0, 0, [(0, 0), (12.6, 0), (12.6, .5), (0, .5)], "ink", 24, False),
           ring(0, 0, 8.4, 9.4, 1, 1.9, "chrome", 24, .2), ring(0, 0, 4.4, 5.4, 1, 1.9, "chrome", 24, .2), lathe(0, 0, [(0, .4), (2.4, .4), (2.4, 2), (0, 2.4)], "steel", 12)]
    for i in range(4):
        fan.append(box((0, 0, 1.2), (25, 1, 1), "chrome", 0, i * math.pi / 4 + .2))
    for i in range(5):
        a = i * math.tau / 5
        blade = box((0, 0, 0), (7, 5, .4), "steel", 0)
        fan += turned([blade], Matrix.Rotation(a, 4, "Z") @ Matrix.Translation((7, 0, .7)) @ Matrix.Rotation(.1, 4, "X"))
    turned(fan, lie)
    on_back(printed("warning", 25, 15, .4, "yellow"), 17, back + 1.5, 23)
    slab(28, 12, 1.5, back + 1, back + 3, "steel", 1, 17, 47, .4)
    for x in (8, 17, 26):
        turned([ring(0, 0, 1.6, 3, 0, 1.8, "chrome", 12, .3)], Matrix.Translation((x, back + 2.8, 47)) @ Matrix.Rotation(-math.pi / 2, 4, "X"))
    for x in (-33, 33):
        for z in (14, 55):
            screw(x, back + 1.6, z, (0, 1, 0))


def key(x, y, w, d, rise, print_name=None, cell="cream", shrink=1.2, lip=.6):
    """A thick keycap standing at z 0."""
    base, top = rounded(w, d, .5, x, y, 1), rounded(w - shrink, d - shrink, .6, x, y, 1)
    obj = loft([(base, 0), (base, rise * .3), (top, rise)], cell, 2)
    if print_name:
        u0, v0, u1, v1 = OURS[print_name]
        uv = obj.data.uv_layers[0].data
        face = max(obj.data.polygons, key=lambda f: f.center.z)
        for loop in face.loop_indices:
            at = obj.data.vertices[obj.data.loops[loop].vertex_index].co
            uv[loop].uv = u0 + ((at.x - x) / (w - shrink) + .5) * (u1 - u0), v0 + ((at.y - y) / (d - shrink) + .5) * (v1 - v0)
    return obj


def desk():
    """The top with its orange edge, the brackets under it, and the insulator a power line ends on."""
    middle = -2  # it reaches further out in front, for the keyboard
    slab(116, 92, 6, DESK - 9.5, DESK - 5.5, "secondary", 2, 0, middle)
    slab(120, 96, 7, DESK - 6, DESK - 2.4, "primary", 2, 0, middle, .9)
    slab(118, 94, 6.5, DESK - 3, DESK, "beige", 2, 0, middle, 1.2)
    low, high = DESK - 25, DESK - 9
    for x in (-38.4, 38.4):  # under the overhang, either side of the drives
        loft([([(-46, high), (-23, high), (-23, low), (-26, low)], at) for at in (x - 2.4, x + 2.4)], "primary", 0)
    for side in (-1, 1):
        for y in (-14, 24):
            loft([([(side * 57, high), (side * 40, high), (side * 40, low), (side * 43, low)], at) for at in (y - 2.4, y + 2.4)], "primary", 1)
    x, y = WIRE[0], -WIRE[1]
    slab(15, 15, 2, DESK - .5, DESK + 2.5, "steel", 2, x, y, .6)
    lathe(x, y, [(0, DESK + 2), (4.8, DESK + 2), (4.8, WIRE[2] - 14.5), (4, WIRE[2] - 13.7), (0, WIRE[2] - 13.7)], "primary", 16)
    for i in range(3):
        z = WIRE[2] - 14 + i * 3.4
        ring(x, y, 0, 4.4, z, z + 1.6, "grey", 16, .6)
        ring(x, y, 0, 2.8, z + 1.4, z + 3.6, "grey", 16, .2)
    lathe(x, y, [(0, WIRE[2]), (1.8, WIRE[2] - .4), (2.6, WIRE[2] - 1.6), (2.6, WIRE[2] - 4.2), (0, WIRE[2] - 4.2)], "chrome", 16)
    for a, b in ((-1, -1), (-1, 1), (1, -1), (1, 1)):
        screw(x + a * 5.4, y + b * 5.4, DESK + 2.4, (0, 0, 1), .9)


def keyboard():
    """Thick keys on a wedge, and the only one anyone needs."""
    before = set(meshes())
    middle, wide, deep = -12, 90, 32
    loft([([(-deep / 2, -4), (deep / 2, -8), (deep / 2, 0), (deep / 2 - 1.4, 1.2), (-deep / 2 + 1.4, 1.2), (-deep / 2, 0)], x) for x in (-wide / 2, wide / 2)], "beige", 0)
    box((-11.5, 0, 1), (62, 29.6, 1.2), "tan", 0)  # not dark: far off, the keys are gone and this stands for them
    box((32.5, 0, 1), (22, 29.6, 1.2), "ink", 0)
    pitch = 5.9
    for j, row in enumerate(atlas.KEYS):
        for i, c in enumerate(row):
            key(-11.5 + (i - 4.5) * pitch, 11.6 - j * 5.7, 5.4, 5.2, 3.2, "key" + c, "cream")
    y = 11.6 - 4 * 5.7
    key(-11.5 - 4 * pitch, y, 11, 5.2, 3.2, "stop", "brown")
    key(-11.5, y, 35, 5.2, 3.2, None, "cream")
    key(-11.5 + 4 * pitch, y, 11, 5.2, 3.2, "yolo", "red")
    # The VIBE key: orange, on a glowing collar.
    slab(21, 21.4, 2, 1.4, 2.8, "glow", 2, 32.5, 3.2, .4)
    big, top = rounded(19.4, 19.8, 1.8, 32.5, 3.2), rounded(16.6, 17, 2.2, 32.5, 3.2)
    loft([(big, 2), (big, 4), (top, 7.4), (rounded(15.8, 16.2, 1.9, 32.5, 3.2), 7.9)], "primary", 2)
    turned([printed("vibe", 14.6, 8, 1, "ink")], Matrix.Translation((32.5, 3.2, 7.4)))
    for i in range(3):  # lamps under it
        box((26.5 + i * 6, -11.6, 2), (3.4, 2, 1.6), "glow" if i == 0 else "red", .3)
    turned(since(before), Matrix.Translation((middle, -32.3, DESK + 5.2)) @ Matrix.Rotation(math.radians(7), 4, "X"))
    tube([(-50, -18, DESK + 3), (-50, -13, DESK + 2), (-48, -4, DESK + .8), (-36, 6, DESK + .8), (-24, 12, DESK + .8)], .9, "rubber")


def monitor():
    """The deep tube on its foot. Built with the display's middle at the origin, then leant back about it."""
    before = set(meshes())
    drop = -1  # the chin makes the frame hang lower than the display
    w, h = 90, 70
    outer = lambda by, r=8: rounded(w - by, h - by, r, 0, drop)
    opening = rounded(WIDE - 1, HIGH - 1, CORNER)
    loft([(outer(0), 2.8), (outer(0), -6.5), (outer(3, 7), -9), (rounded(74, 57, 6), -9), (rounded(73, 56, 5.5), -7), (rounded(73, 56, 5.5), 2.8)], "beige", 1, True)
    # Dark, sloping in to the glass.
    loft([(rounded(73.4, 56.4, 5.6), 2.4), (rounded(73.4, 56.4, 5.6), -7.6), (rounded(71, 54, 5), -7.6), (opening, -.8), (opening, 2.4)], "ink", 1, True)
    box((0, BEHIND + .5, 0), (WIDE + 4, 1, HIGH + 4), "ink", 0)
    # The chin: name plate, lamps, a knob.
    y, z = -9, drop - h / 2 + 4.4
    on_front(printed("badge", 26, 4.1, .6, "ink"), -20, y + .1, z)
    for i in range(3):
        box((2 + i * 4, y - .2, z), (2.6, 1.2, 1.8), "glow" if i < 2 else "red", .3)
    for x in (22, 31):
        turned([lathe(0, 0, [(0, -.5), (2.6, -.5), (2.6, .6), (2.1, .9), (1.8, 2.8), (0, 2.8)], "steel", 16), box((0, 1, 2.9), (.6, 1.6, .5), "cream", 0)],
               Matrix.Translation((x, y, z)) @ Matrix.Rotation(-.6 if x < 25 else .9, 4, "Y") @ STAND)
    for x in (-1, 1):
        for up in (-1, 1):
            screw(x * (w / 2 - 4.4), y, drop + up * (h / 2 - 4.4))
    # The case behind it: a groove, an orange collar, then beige narrowing round the tube to a dark cap.
    loft([(outer(6), 2.4), (outer(6), 5)], "secondary")
    slab(w - 1, h - 1, 8, 4, 13, "primary", 1, 0, drop, 1.2)
    loft([(outer(5), 12), (outer(5), 31), (outer(9), 34), (rounded(58, 45, 7, 0, drop), 48), (rounded(54, 41, 6, 0, drop), 50)], "beige")
    loft([(rounded(48, 35, 5, 0, drop), 49), (rounded(48, 35, 5, 0, drop), 54), (rounded(44, 31, 5, 0, drop), 56)], "secondary")
    top = drop + (h - 5) / 2
    box((0, 22, top), (62, 15, .8), "ink", 0)
    for i in range(13):
        box((-28.8 + i * 4.8, 22, top + .5), (2, 15.6, 1.6), "beige", 0)
    for side in (-1, 1):  # vents and an orange flash on the sides
        at = side * (w - 5) / 2
        box((at, 22, 8), (.8, 15, 26), "ink", 0)
        for i in range(6):
            box((at + side * .5, 22, -2.6 + i * 4.3), (1.6, 15.6, 1.8), "beige", 0)
        box((at, 22, -16), (1.6, 15, 4), "primary", .4)
    for i in range(6):  # the cap's vents, and its socket
        box((-7, 56.2, drop + 11 - i * 4), (24, 1, 1.8), "rubber", 0)
    slab(12, 12, 1.5, 55, 57.5, "steel", 1, 15, drop - 6, .4)
    # A note that has been there for years.
    on_front(printed("sticky", 8, 8, .25, "yellow"), 40.6, y - .1, 6, -6)
    # The duck one explains bugs to.
    duck(26, -1, drop + h / 2)
    turned(since(before), Matrix.Translation((SCREEN[0], -SCREEN[1], SCREEN[2])) @ Matrix.Rotation(math.radians(-LEAN), 4, "X"))
    # The foot it turns on.
    slab(56, 40, 8, DESK - .4, DESK + 2.6, "secondary", 2, 0, 20, .8)
    lathe(0, 20, [(0, DESK + 2), (17, DESK + 2), (15, DESK + 4.5), (13, 86), (0, 86)], "steel", 24)
    tube([(15, 55, 98), (15, 58, 96), (15, 58, 80), (16, 55, 62), (17, 46, 49), (17, 36, 47)], 1.5, "rubber")
    tube([(8, 36, 47), (7, 43, 47.5), (0, 48, 54), (-14, 50, 60), (-40, 49, 62), (-51, 48, 67), (-51, 43, DESK + 4.6), (-51, 36, DESK + 4.8)], 1.2, "rubber")
    box((-51, 36.8, DESK + 4.8), (3.4, 3, 3.4), "steel", .4)


def duck(x, y, z):
    before = set(meshes())

    def ball(at, size, cell, sides=14, rings=7):
        profile = [(0 if i in (0, rings) else math.sin(math.pi * i / rings), -math.cos(math.pi * i / rings)) for i in range(rings + 1)]
        return turned([lathe(0, 0, profile[::-1], cell, sides)], Matrix.Translation(at) @ Matrix.Diagonal((*size, 1)))
    ball((0, 1.4, 2.6), (4, 5.4, 3), "yellow")
    ball((0, -2.2, 7), (2.9, 2.9, 2.8), "yellow")
    ball((0, -5, 6.5), (1.7, 1.7, .6), "beak", 8, 4)
    for side in (-1, 1):
        ball((side * 1.4, -4.35, 7.9), (.55, .5, .65), "ink", 8, 4)
        ball((side * 3.5, 2, 3.2), (1, 3, 1.7), "yellow", 8, 4)
    turned([lathe(0, 0, [(0, 3), (1.6, 0), (0, 0)], "yellow", 8)], Matrix.Translation((0, 5.4, 3.4)) @ Matrix.Rotation(-.7, 4, "X"))
    turned(since(before), Matrix.Translation((x, y, z - .2)) @ Matrix.Rotation(math.radians(-22), 4, "Z") @ Matrix.Scale(1.15, 4))


def clutter():
    """The mug and the disks, on the desk's top."""
    top = DESK
    x, y, r, tall = 48.6, -32, 5.2, 11.5
    lathe(x, y, [(0, top + .2), (7.4, top + .2), (7.4, top - .3), (0, top - .3)][::-1], "brown", 16, False)
    lathe(x, y, [(r - .6, top), (r, top + .8), (r, top + tall - .4), (r - .3, top + tall), (r - .7, top + tall - .3), (r - .7, top + .1)], "cream", 24)
    lathe(x, y, [(0, top + tall - 2), (r - .5, top + tall - 2), (r - .5, top + tall - 2.6), (0, top + tall - 2.6)], "coffee", 24, False)
    tube([(x + r - .3, y, top + 9.4), (x + r + 2.6, y, top + 9.6), (x + r + 3.6, y, top + 6.2), (x + r + 2.2, y, top + 3), (x + r - .3, y, top + 2.8)], .85, "cream", 8, 4)
    # Its print, bent round the front.
    bm, uv0 = bmesh.new(), OURS["mug"]
    n, spread, low, high = 8, math.radians(100), top + 2, top + 9.9
    rows = [[bm.verts.new((x + (r + .12) * math.sin(a), y - (r + .12) * math.cos(a), z)) for a in ((i / n - .5) * spread - .25 for i in range(n + 1))] for z in (low, high)]
    faces = [bm.faces.new((rows[0][i], rows[0][i + 1], rows[1][i + 1], rows[1][i])) for i in range(n)]
    obj = add(bm, "cream", True)
    uv = obj.data.uv_layers[0].data
    for face in obj.data.polygons:
        if Vector((face.center.x - x, face.center.y - y, 0)).dot(face.normal) < 0:
            face.flip()
        for loop in face.loop_indices:
            v = obj.data.loops[loop].vertex_index
            uv[loop].uv = uv0[0] + v % (n + 1) / n * (uv0[2] - uv0[0]), uv0[1] + v // (n + 1) * (uv0[3] - uv0[1])
    for i, (dx, dy, spin) in enumerate(((0, 0, .15), (.8, -.5, -.2), (-.5, .4, .5), (.3, .6, -.05))):
        place = Matrix.Translation((53 + dx, -8 + dy, top + i * .9)) @ Matrix.Rotation(spin, 4, "Z")
        turned([printed("disk", 9.6, 9.6, .8, "ink")] if i == 3 else [box((0, 0, .4), (10, 10, .8), ("ink", "red", "beige")[i], .1)], place)


def build():
    before = set(meshes())
    cabinet()
    desk()
    keyboard()
    monitor()
    clutter()
    return since(before)


def corner(sx, sz, r, down, along, start=0, end=90, steps=5):
    """The case's outline round one corner as (point, outward normal): down its side, round, and along its end."""
    cx, cz = 42 - r, 84 - r
    line = [((42, cz - down), (1, 0))] if down else []
    for i in range(steps + 1):
        a = math.radians(start + (end - start) * i / steps)
        line.append(((cx + r * math.cos(a), cz + r * math.sin(a)), (math.cos(a), math.sin(a))))
    line += [((cx - along, 84), (0, 1))] if along else []
    return [((x * sx, z * sz), (nx * sx, nz * sz)) for (x, z), (nx, nz) in line]


def wrap(line, profile, cell):
    """A solid bar along an outline: profile is (outward, depth) points, open at the inside. The cell's print runs along it, its
    height from the profile's first point to its last."""
    bm = bmesh.new()
    loops = [[bm.verts.new((x + nx * d, y, z + nz * d)) for d, y in profile] for (x, z), (nx, nz) in line]
    n = len(profile)
    for a, b in zip(loops, loops[1:]):
        for i in range(n):
            bm.faces.new((a[i], a[(i + 1) % n], b[(i + 1) % n], b[i]))
    bm.faces.new(loops[0])
    bm.faces.new(loops[-1])
    bm.verts.index_update()
    obj = add(bm, cell, smooth=True)
    obj.data.set_sharp_from_angle(angle=math.radians(35))
    far = lambda points: [sum(math.dist(p, q) for p, q in zip(points[:i], points[1:i + 1])) for i in range(len(points))]
    down, along = far(profile), far([p for p, _ in line])
    u0, v0, u1, v1 = CELLS[cell]
    uv = obj.data.uv_layers[0].data
    wide = min(1, along[-1] / 60)  # not stretched on a short one
    for loop in obj.data.loops:
        i, j = divmod(loop.vertex_index, n)
        uv[loop.index].uv = u0 + along[i] / along[-1] * wide * (u1 - u0), v0 + down[j] / down[-1] * (v1 - v0)
    return obj


def paint(obj, name, way, size=None, z=0):
    """Puts a print on the faces towards the screen's side (way -1) or the back (1), upright. size: what it covers, else the object."""
    points = [v.co for v in obj.data.vertices]
    low, high = ([f(p[i] for p in points) for i in (0, 2)] for f in (min, max))
    mid = [(a + b) / 2 for a, b in zip(low, high)]
    w, h = size or (high[0] - low[0], high[1] - low[1])
    u0, v0, u1, v1 = CELLS[name]
    uv = obj.data.uv_layers[0].data
    for face in obj.data.polygons:
        if face.normal.y * way > .6:
            for loop in face.loop_indices:
                at = obj.data.vertices[obj.data.loops[loop].vertex_index].co
                uv[loop].uv = u0 + ((at.x - mid[0]) * -way / w + .5) * (u1 - u0), v0 + ((at.z - mid[1]) / h + .5) * (v1 - v0)
    return obj


def handset():
    """The phone in its case, in mm, its screen to -Y. From behind, +X is on the left."""
    before = set(meshes())
    oval = lambda w, h, r: rounded(w, h, r, steps=5)
    outer, mouth = oval(84, 168, 14), oval(75.4, 148.4, 8.5)
    # The hard shell: a front frame and a back, with a seam between.
    frame = loft([(outer, -.4), (outer, -9.2), (oval(81.6, 165.6, 12.8), -10.4), (oval(77, 150, 9.3), -10.4), (mouth, -9.6), (mouth, -.4)], "shell", 1, True, True)
    paint(frame, "front", -1, (84, 168))
    back = loft([(oval(81, 165, 12.5), -.5), (outer, .4), (outer, 8.4), (oval(81.2, 165.2, 12.6), 9.8)], "shell", 1, smooth=True)
    paint(back, "back", 1, (84, 168))
    # The phone: a metal band, black glass, the screen and the rim that rounds its corners.
    loft([(oval(73.8, 146.8, 8), 0), (oval(73.8, 146.8, 8), -7.9), (oval(72.6, 145.6, 7.4), -8.4)], "metal", 1, smooth=True)
    w, h, y = GLASS_WIDE * 10, GLASS_HIGH * 10, GLASS[0] * 10
    loft([(oval(71.8, 144.8, 7), -8), (oval(71.8, 144.8, 7), y + .5)], "black", 1)
    bm = bmesh.new()
    bm.faces.new([bm.verts.new((x, y, z)) for x, z in ((-w / 2, -h / 2), (w / 2, -h / 2), (w / 2, h / 2), (-w / 2, h / 2))])
    app = add(bm, "screen")
    for loop in app.data.loops:
        at = app.data.vertices[loop.vertex_index].co
        app.data.uv_layers[0].data[loop.index].uv = at.x / w + .5, at.z / h + .5
    if app.data.polygons[0].normal.y > 0:
        app.data.flip_normals()
    hole = oval(w - OVER * 20, h - OVER * 20, GLASS_CORNER * 10)
    loft([(oval(71.8, 144.8, 7), y + .2), (oval(71.8, 144.8, 7), y - .2), (oval(71, 144, 6.6), y - .5), (hole, y - .5), (hole, y + .2)], "black", 1, True, True)
    box((0, y - .55, 70.2), (15, .5, 1.2), "gunmetal", .1)  # the earpiece and the camera beside it
    turned([lathe(0, 0, [(0, 0), (1.1, 0), (1.1, .25), (0, .3)], "metal", 12)], Matrix.Translation((13, y - .45, 70.2)) @ STAND)
    # The rubber: a band down each side with a ribbed grip, and across each end.
    rubber = [(-3.4, -10.9), (1, -10.9), (2.6, -9), (2.6, 9), (1, 10.6), (-3, 10.6)]
    rib = [(0, -10.2), (2, -10.2), (3.7, -8.2), (3.7, 8.2), (2, 9.9), (0, 9.9)]
    for s in (-1, 1):
        wrap([((s * 42, z), (s, 0)) for z in (-54, 54)], rubber, "grip")
        for i in range(12):
            wrap([((s * 42, z), (s, 0)) for z in (-49 + i * 4.6, -46.6 + i * 4.6)], rib, "bumper")
        wrap([((x, s * 84), (0, s)) for x in (-20, 20)], rubber, "grip")
    # The corners: fat, orange, ribbed where they land.
    fat = [(-4.4, -11.2), (1.6, -11.2), (4, -8.6), (4, 8.6), (1.6, 11.2), (-4.4, 11.2)]
    ridge = [(1.6, -11.6), (2.2, -11.6), (4.9, -8.8), (4.9, 8.8), (2.2, 11.6), (1.6, 11.6)]
    for sx in (-1, 1):
        for sz in (-1, 1):
            wrap(corner(sx, sz, 14, 20, 11), fat, "corner")
            for a in (17, 39, 61):
                wrap(corner(sx, sz, 14, 0, 0, a, a + 12, 2), ridge, "bumper")
            for y, way, r in ((-11.2, -1, 1.9), (11.2, 1, 1.9)):
                bolt(sx * 36.8, y, sz * 78.8, way, r)
    # Its right side has the button, its left the volume.
    slab(17, 15, 2, 43, 46.9, "gunmetal", 0, 0, 26, .5)
    slab(11, 11.5, 2, 44, 48, "orange", 0, 0, 26, .7)
    slab(11, 32, 2, -46.2, -43, "gunmetal", 0, 0, 27, .5)
    for z in (19.6, 34.4):
        slab(8.4, 12, 2, -47.6, -44, "bumper", 0, 0, z, .7)
    # Port flaps at both ends, each with a tab to pull and pins to turn on.
    for s in (-1, 1):
        low, high = sorted((s * 85.6, s * 88.4))
        slab(28, 13, 2.6, low, high, "bumper", 2, 0, 0, .8)
        box((0, -7.6, s * 87.4), (10, 3.4, 1.7), "orange", .4)
        for x in (-16.4, 16.4):
            box((x, 2, s * 86.9), (2.4, 9, 1.8), "metal", .5)
    # The chin's name, and a lamp and the loudspeaker over the screen.
    paint(slab(24, 4.4, .8, -10.9, -10, "black", 1, 0, -78, .12), "name", -1)
    for x in (-6, -2, 2, 6):
        box((x, -10.4, 78.4), (2.6, .7, 1.4), "black", .15)
    box((14, -10.45, 78.4), (3, .9, 1.4), "lit", .2)
    # The cameras: an island in a well cut out of the case.
    cx, cz = 17.5, 48
    well = lambda by, r: rounded(41 - by, 45 - by, r, cx, cz, 5)
    loft([(well(0, 11), 9.4), (well(0, 11), 12.2), (well(2.4, 9.8), 13.6), (well(5, 8.5), 13.6), (well(6, 8), 12.6), (well(6, 8), 9.4)], "orange", 1, True, True)
    slab(35.4, 39.4, 8, 9, 11.4, "gunmetal", 1, cx, cz, .3)
    for x, z in ((8.2, 9.8), (8.2, -9.8), (-8.4, 0)):
        lens(cx + x, 11.3, cz + z)
    turned([lathe(0, 0, [(0, 0), (3, 0), (3, .9), (2.6, 1.2), (0, 1.2)], "flash", 12)], Matrix.Translation((cx - 9, 11.3, cz + 13.4)) @ BEHIND_IT)
    turned([ring(0, 0, 2.9, 3.8, 0, 1.4, "metal", 12, .3)], Matrix.Translation((cx - 9, 11.3, cz + 13.4)) @ BEHIND_IT)
    turned([lathe(0, 0, [(0, 0), (1.3, 0), (1.3, .4), (0, .4)], "black", 10)], Matrix.Translation((cx - 9, 11.3, cz - 13.4)) @ BEHIND_IT)
    # The face, on a plate of its own; ribs for the fingers under it; and what holds the back on.
    loft([(rounded(54, 30, 5, 0, 1, 4), 9.4), (rounded(54, 30, 5, 0, 1, 4), 11), (rounded(52.4, 28.4, 4.2, 0, 1, 4), 11.7), (rounded(49, 25, 3, 0, 1, 4), 11.7), (rounded(49, 25, 3, 0, 1, 4), 9.4)], "bumper", 1, True, True)
    paint(slab(49.6, 25.6, 3, 9.4, 11, "black", 1, 0, 1, .1), "face", 1)
    for i in range(6):
        slab(50 - abs(i - 2.5) * 3, 3.4, 1.6, 9.3, 11.4, "bumper", 1, 0, -26 - i * 6.2, .7)
    for s in (-1, 1):
        for z in (-16, 18):
            bolt(s * 34, 9.8, z, 1, 2.3)
    return since(before)


BEHIND_IT = Matrix.Rotation(-math.pi / 2, 4, "X")  # from facing up to facing the phone's back


def bolt(x, y, z, way, r):
    """A screw with a slot, its head standing off a face at y."""
    place = Matrix.Translation((x, y, z)) @ (BEHIND_IT if way > 0 else STAND) @ Matrix.Rotation(x * 1.7 + z, 4, "Z")
    turned([lathe(0, 0, [(0, -.3), (r, -.3), (r, .4), (r * .75, .7), (0, .7)], "metal", 8, False), box((0, 0, .8), (r * 1.3, r * .3, .4), "black", 0)], place)


def lens(x, y, z):
    glass = lathe(0, 0, [(0, .6), (6, .6), (6, 1.5), (0, 1.5)], "black", 20)
    parts = [ring(0, 0, 5.7, 7.9, 0, 1.9, "metal", 20, .5), ring(0, 0, 5.6, 6.6, 1, 2.3, "black", 20, .2), glass]
    turned(parts, Matrix.Translation((x, y, z)) @ BEHIND_IT)
    paint(glass, "lens", 1)


def phone(place=True):
    ours = handset()
    settle(ours)
    if place:  # to cm, and from facing -Y to facing -X, which leaves its right on Unreal's +Y
        turned(ours, Matrix.Scale(.1, 4) @ Matrix.Rotation(-math.pi / 2, 4, "Z"))
    return ours


def our_material(state="On", skin="Terminal", normal=False):
    """The light slot, as it looks in the game: our atlas, with its glowing cell lit."""
    material = bpy.data.materials.new("ours_look")
    material.use_nodes = True
    nodes, link = material.node_tree.nodes, material.node_tree.links.new
    shader, colour, masks, split = nodes["Principled BSDF"], nodes.new("ShaderNodeTexImage"), nodes.new("ShaderNodeTexImage"), nodes.new("ShaderNodeSeparateColor")
    colour.image = bpy.data.images.load(str(ROOT / ("assets/T_Vibe%sParts%s_BC.png" % (skin, state))))
    masks.image = bpy.data.images.load(str(ROOT / ("assets/T_Vibe%sParts_Refl.png" % skin)))
    masks.image.colorspace_settings.name = "Non-Color"
    link(colour.outputs[0], shader.inputs["Base Color"])
    link(colour.outputs[0], shader.inputs["Emission Color"])
    link(masks.outputs[0], split.inputs[0])
    link(split.outputs[1], shader.inputs["Roughness"])
    if state != "Off":
        link(split.outputs[2], shader.inputs["Emission Strength"])
    if normal:
        link(split.outputs[0], shader.inputs["Metallic"])
        bumps, turn, apply = nodes.new("ShaderNodeTexImage"), nodes.new("ShaderNodeRGBCurve"), nodes.new("ShaderNodeNormalMap")
        bumps.image = bpy.data.images.load(str(ROOT / ("assets/T_Vibe%sParts_N.png" % skin)))
        bumps.image.colorspace_settings.name = "Non-Color"
        green = turn.mapping.curves[1].points  # Unreal's points down
        green[0].location, green[1].location = (0, 1), (1, 0)
        turn.mapping.update()
        link(bumps.outputs[0], turn.inputs["Color"])
        link(turn.outputs[0], apply.inputs["Color"])
        link(apply.outputs[0], shader.inputs["Normal"])
    return material


def picture_material(file, strength):
    """A display showing a picture."""
    material = bpy.data.materials.new("display")
    material.use_nodes = True
    nodes = material.node_tree.nodes
    shader, image = nodes["Principled BSDF"], nodes.new("ShaderNodeTexImage")
    image.image = bpy.data.images.load(str(ROOT / file))
    shader.inputs["Base Color"].default_value, shader.inputs["Specular IOR Level"].default_value = (0, 0, 0, 1), .1
    material.node_tree.links.new(image.outputs[0], shader.inputs["Emission Color"])
    shader.inputs["Emission Strength"].default_value = strength
    return material


def phone_look(ours):
    skin, app = our_material("", "Phone", True), picture_material("assets/T_VibePhoneScreen.png", 1.1)
    for obj in ours:
        obj.data.materials[0] = app if obj.data.materials[0].name == "screen" else skin
    return ours


def look(ours, state="On"):
    """Shades the model as in the game, with the icons' picture on the display. Returns it with the display."""
    exports = TOP / "hypermachines/vanilla/Exports/FactoryGame/Content/FactoryGame"
    factory, mine = game_material("factory_look", exports=exports if exports.exists() else None), our_material(state)
    for obj in ours:
        obj.data.materials[0] = mine if obj.data.materials[0].name in OURS else factory
    mesh = bpy.data.meshes.new("display")
    w, h = WIDE / 2, HIGH / 2
    mesh.from_pydata([(-w, 0, -h), (w, 0, -h), (w, 0, h), (-w, 0, h)], [], [(0, 1, 2, 3)])
    uv = mesh.uv_layers.new(name="UVMap")
    for loop, at in zip(uv.data, ((0, 0), (1, 0), (1, 1), (0, 1))):
        loop.uv = at
    display = bpy.data.objects.new("display", mesh)
    display.data.transform(Matrix.Translation((SCREEN[0], -SCREEN[1], SCREEN[2])) @ Matrix.Rotation(math.radians(-LEAN), 4, "X"))
    bpy.context.scene.collection.objects.link(display)
    mesh.materials.append(picture_material("assets/icon-screen.png", 1.1 if state == "On" else 0))
    return ours + [display]


def start():
    bpy.ops.wm.read_factory_settings(use_empty=True)


arguments = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
subprocess.run([str(TOP / ".toolchains/py/bin/python"), str(ROOT / "scripts/make-icon-atlas.py")], check=True)
start()
ours = build()
ours.sort(key=lambda o: o.data.materials[0].name in OURS)  # the factory slot first
print("settled", settle(ours), "faces")
glow = bpy.data.materials.get("glow")  # export() sends what is named so to the light slot
for obj in ours:
    if obj.data.materials[0].name in OURS:
        obj.data.materials[0] = glow
model = ROOT / "assets/SM_VibeTerminal.obj"
low, high = export(model, ours)
bounds = [[round(v, 2) for v in (low.x, -high.y, low.z)], [round(v, 2) for v in (high.x, -low.y, high.z)]]
if max(-low.x, high.x) > 60.5 or low.z < -.01 or high.z > 165 or -low.y > 50 or high.y > 64:
    raise RuntimeError("The model is bigger than the design's: %s" % bounds)
start()
ours = phone()
ours.sort(key=lambda o: o.data.materials[0].name == "screen")
(app,) = [o for o in ours if o.data.materials[0].name == "screen"]
want = [Vector((GLASS[0], y * GLASS_WIDE / 2, z * GLASS_HIGH / 2)) for y in (-1, 1) for z in (-1, 1)]
if any(min((v.co - p).length for v in app.data.vertices) > .001 for p in want) or app.data.polygons[0].normal.x > -.999:
    raise RuntimeError("The phone's screen is not where models.json says")
glow, glass = bpy.data.materials.new("glow"), bpy.data.materials.new("glass")  # export() knows no "screen" slot
for obj in ours:
    obj.data.materials[0] = glass if obj == app else glow
phone_model = ROOT / "assets/SM_VibePhone.obj"
low, high = export(phone_model, ours)
for file in (phone_model, phone_model.with_suffix(".mtl")):
    file.write_text(file.read_text().replace("mtl glass", "mtl screen"))
phone_bounds = [[round(v, 2) for v in (low.x, -high.y, low.z)], [round(v, 2) for v in (high.x, -low.y, high.z)]]
lean = math.radians(LEAN)
(ROOT / "assets/models.json").write_text(json.dumps({
    "note": "Unreal's axes, cm: origin at the middle of the foot, front +Y, Z up. Written by scripts/make-models.py.",
    "assets": {"mesh": "/FactoryVibecoder/Models/SM_VibeTerminal", "light_on": "/FactoryVibecoder/Models/MI_VibeTerminalLightOn", "light_off": "/FactoryVibecoder/Models/MI_VibeTerminalLightOff",
               "icon_256": "/FactoryVibecoder/Icons/T_VibeTerminal_256", "icon_512": "/FactoryVibecoder/Icons/T_VibeTerminal_512"},
    "slots": ["factory", "light"], "lights": atlas.GLOW,
    "screen": {"centre": SCREEN, "width": WIDE, "height": HIGH, "tilt": LEAN, "normal": [0, round(math.cos(lean), 5), round(math.sin(lean), 5)],
               "rotator": {"pitch": LEAN, "yaw": 90, "roll": 0}, "corner_radius": CORNER, "safe_margin": 3},
    "power_connection": WIRE, "clearance": {"min": [-60, -60, 0], "max": [60, 50, 159]}, "models": {"Terminal": {"bounds": bounds, "boxes": BOXES}},
    "phone": {
        "note": "Unreal's axes, cm: origin at the middle of the body, cameras to +X, screen to -X, +Y the holder's right, Z up. The 1P materials are for the player who holds it.",
        "assets": {"mesh": "/FactoryVibecoder/Models/SM_VibePhone", "light": "/FactoryVibecoder/Models/MI_VibePhoneLight", "light_1p": "/FactoryVibecoder/Models/MI_VibePhoneLight1P",
                   "screen": "/FactoryVibecoder/Models/MI_VibePhoneScreen", "screen_1p": "/FactoryVibecoder/Models/MI_VibePhoneScreen1P",
                   "icon_256": "/FactoryVibecoder/Icons/T_VibePhone_256", "icon_512": "/FactoryVibecoder/Icons/T_VibePhone_512"},
        "slots": ["light", "screen"], "light": atlas.GLOW["On"],
        "screen": {"centre": GLASS, "width": GLASS_WIDE, "height": GLASS_HIGH, "normal": [-1, 0, 0], "rotator": {"pitch": 0, "yaw": 180, "roll": 0},
                   "corner_radius": GLASS_CORNER, "safe_margin": .3, "pixels": [1024, 2048], "rim_in_front": .05},
        "bounds": phone_bounds, "boxes": [[[round((a + b) / 2, 2) for a, b in zip(*phone_bounds)], [round(b - a, 2) for a, b in zip(*phone_bounds)]]]}}, indent=1) + "\n")

VIEWS = {"eye": (.35, -1, .55), "front": (0, -1, .1), "left": (-.8, -1, .4), "right": (.8, -1, .4), "back": (.6, 1, .4), "backleft": (-.7, 1, .15), "side": (1, 0, .05), "top": (.1, -.5, 1), "low": (.4, -1, -.25)}
PHONE_VIEWS = {"phonefront": (0, -1, 0), "phoneback": (0, 1, 0), "phonequarter": (-.75, -1, .3), "phonebackquarter": (.75, 1, .3), "phoneside": (1, -.25, .1), "phoneend": (.4, -.8, -1), "phonehand": None, "phoneicon": None}


def phone_icon(files, samples=192):
    """Leaning, so that it fills the square, with its screen to the left as the game's fronts are."""
    start()
    shoot(phone_look(turned(phone(False), Matrix.Rotation(math.radians(14), 4, "Y"))), files, 28, 14, samples)


def in_hand(file, whole):
    """Roughly as its holder sees it: 35 cm off, low and to the right, 90 degrees wide."""
    render_look(file, (PHONE_VIEWS["phonefront"],), 64, whole)
    scene = bpy.context.scene
    camera, scene.render.resolution_x, scene.render.resolution_y = scene.camera, 1600, 900
    camera.data.lens_unit, camera.data.angle = "FOV", math.radians(90)
    camera.location, camera.rotation_euler, camera.data.clip_start = (-140, -350, 90), (math.pi / 2, 0, 0), 10
    bpy.ops.render.render(write_still=True)


if arguments:
    folder = Path(arguments[0])
    folder.mkdir(parents=True, exist_ok=True)
    names = arguments[1:] or [*VIEWS, *PHONE_VIEWS]  # or "media"
    for views, made in ((VIEWS, lambda: look(build())), (PHONE_VIEWS, lambda: phone_look(phone(False)))):
        start()
        whole = made() if set(names) & set(views) else []
        for name in (n for n in names if views.get(n)):
            way = -1 if "phoneback" in name else 1  # turned, not walked round: the sun stays behind the camera
            turned(whole, Matrix.Diagonal((way, way, 1, 1)))
            render_look(folder / name, (Vector(views[name]) * Vector((way, way, 1)),), 1000, whole, 1.5 if views is PHONE_VIEWS else 1.15)
            turned(whole, Matrix.Diagonal((way, way, 1, 1)))
    if "phonehand" in names:
        in_hand(folder / "phonehand", whole)
    if "phoneicon" in names:
        phone_icon({512: folder / "phoneicon_0.png"}, 48)
    if "media" in names:  # big and clear, for make-media.mjs
        for name, made, round_, up in (("render-terminal", lambda: look(build()), 30, 17), ("render-terminal-back", lambda: turned(look(build()), Matrix.Diagonal((-1, -1, 1, 1))), 30, 17),
                                       ("render-phone", lambda: phone_look(phone(False)), -28, 10), ("render-phone-back", lambda: turned(phone_look(phone(False)), Matrix.Diagonal((-1, -1, 1, 1))), 28, 10)):
            start()
            shoot(made(), {1200: folder / (name + ".png")}, round_, up, 128)
else:
    subprocess.run([bpy.app.binary_path, "-b", "--factory-startup", "--python", str(TOP / "tools/blender-parts/lods.py"), "--", str(ROOT / "assets/lods"), str(model), str(phone_model)], check=True)
    (ROOT / "assets/icons").mkdir(exist_ok=True)
    start()
    shoot(look(build()), {size: ROOT / ("assets/icons/T_VibeTerminal_%d.png" % size) for size in (512, 256)}, 30, 17)
    phone_icon({size: ROOT / ("assets/icons/T_VibePhone_%d.png" % size) for size in (512, 256)})
