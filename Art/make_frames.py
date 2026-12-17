# Copyright 2026 Heyote Software. Licensed under the Apache License, Version 2.0.
"""Models the terminals and the tablet, and writes them to Art/Frames as FBX files.

blender -b --factory-startup -P Art/make_frames.py [-- <folder for preview pictures>]

Sizes are in cm. A screen faces +X, and is W wide along Y and H high along Z. Where each screen is gets
printed at the end: the plugin needs the same numbers, in BbsDevice.cpp.
"""

import math
import os
import sys

import bmesh
import bpy
from mathutils import Matrix, Vector

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "Frames")
PREVIEW = sys.argv[sys.argv.index("--") + 1] if "--" in sys.argv else None

# Name: color, metallic, roughness, glow. Unreal has its own materials for the same names.
MATERIALS = {
    "Metal": ((0.035, 0.040, 0.048), 1.0, 0.48, 0),
    "Panel": ((0.085, 0.095, 0.105), 1.0, 0.42, 0),
    "Edge": ((0.42, 0.40, 0.37), 1.0, 0.30, 0),
    "Accent": ((0.36, 0.17, 0.055), 1.0, 0.38, 0),
    "Dark": ((0.012, 0.013, 0.015), 0.0, 0.65, 0),
    "Glass": ((0.002, 0.002, 0.003), 0.0, 0.12, 0),
    "Glow": ((0.05, 0.75, 1.0), 0.0, 0.5, 6),
}
ORDER = list(MATERIALS)
parts = []
places = {}


def reset():
    bpy.ops.object.select_all(action="SELECT")
    bpy.ops.object.delete()
    parts.clear()


def materials():
    for name, (color, metallic, roughness, glow) in MATERIALS.items():
        m = bpy.data.materials.new(name)
        m.use_nodes = True
        b = m.node_tree.nodes["Principled BSDF"]
        b.inputs["Base Color"].default_value = (*color, 1)
        b.inputs["Metallic"].default_value = metallic
        b.inputs["Roughness"].default_value = roughness
        if glow:
            b.inputs["Emission Color"].default_value = (*color, 1)
            b.inputs["Emission Strength"].default_value = glow


def at(x=0, y=0, z=0, tilt=0, turn=0):
    """Tilt leans a screen back, in degrees. Turn is around Z."""
    return Matrix.Translation((x, y, z)) @ Matrix.Rotation(math.radians(turn), 4, "Z") @ Matrix.Rotation(math.radians(-tilt), 4, "Y")


def add(bm, t, mat, bevel):
    """Adds a part. Its bevelled edges get the worn Edge material."""
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    mesh = bpy.data.meshes.new("part")
    bm.to_mesh(mesh)
    bm.free()
    for name in ORDER:
        mesh.materials.append(bpy.data.materials[name])
    for p in mesh.polygons:
        p.material_index = ORDER.index(mat)
    ob = bpy.data.objects.new("part", mesh)
    bpy.context.collection.objects.link(ob)
    ob.matrix_world = t
    if bevel:
        b = ob.modifiers.new("Bevel", "BEVEL")
        b.width = bevel
        b.segments = 2
        b.limit_method = "ANGLE"
        b.angle_limit = math.radians(25)
        b.harden_normals = True
        b.material = ORDER.index("Edge" if mat in ("Metal", "Panel") else mat)
    parts.append(ob)
    return ob


def outline(w, h, cut):
    """A rectangle with its corners cut off."""
    a, b = w / 2, h / 2
    c = max(cut, 0.01)
    return [(-a + c, -b), (a - c, -b), (a, -b + c), (a, b - c), (a - c, b), (-a + c, b), (-a, b - c), (-a, -b + c)]


def loft(rings, t, mat, bevel):
    bm = bmesh.new()
    rows = [[bm.verts.new(p) for p in ring] for ring in rings]
    n = len(rows[0])
    for lower, upper in zip(rows, rows[1:]):
        for i in range(n):
            bm.faces.new((lower[i], lower[(i + 1) % n], upper[(i + 1) % n], upper[i]))
    bm.faces.new(rows[0])
    bm.faces.new(rows[-1])
    return add(bm, t, mat, bevel)


def plate(w, h, d, cut, t, mat, bevel=0.25, taper=0.0):
    """A plate on the YZ plane, d thick along X, and taper smaller on each side at the front."""
    back = [(0, y, z) for y, z in outline(w, h, cut)]
    front = [(d, y, z) for y, z in outline(w - 2 * taper, h - 2 * taper, max(cut - taper * 0.6, 0.02))]
    return loft([back, front], t, mat, bevel)


def slab(x, y, d, cut, t, mat, bevel=0.25, taper=0.0):
    """Like a plate, but lying down: x deep, y wide and d high."""
    low = [(a, b, 0) for a, b in outline(x, y, cut)]
    high = [(a, b, d) for a, b in outline(x - 2 * taper, y - 2 * taper, max(cut - taper * 0.6, 0.02))]
    return loft([low, high], t, mat, bevel)


def side(profile, width, t, mat, bevel=0.3, top=1.0):
    """An outline seen from the side, as (x, z) points, width wide. Top narrows the highest points."""
    zs = [z for _, z in profile]
    low, high = min(zs), max(zs)

    def half(z):
        return width / 2 * (1 + (top - 1) * (z - low) / (high - low))

    return loft([[(x, -half(z), z) for x, z in profile], [(x, half(z), z) for x, z in profile]], t, mat, bevel)


def frame(w, h, cut, iw, ih, icut, x0, x1, t, mat, bevel=0.25, slope=0.8):
    """A plate with a hole in it, whose inside slopes down to the screen."""
    bm = bmesh.new()

    def ring(a, b, c, x):
        return [bm.verts.new((x, y, z)) for y, z in outline(a, b, c)]

    rings = [ring(w, h, cut, x0), ring(w, h, cut, x1), ring(iw + 2 * slope, ih + 2 * slope, icut + slope * 0.6, x1), ring(iw, ih, icut, x0)]
    for k in range(4):
        a, b = rings[k], rings[(k + 1) % 4]
        for i in range(8):
            bm.faces.new((a[i], a[(i + 1) % 8], b[(i + 1) % 8], b[i]))
    return add(bm, t, mat, bevel)


def rod(radius, length, t, mat, sides=6, bevel=0.1):
    """Along +X. Six sides make a bolt."""
    ring = [(radius * math.cos(2 * math.pi * i / sides), radius * math.sin(2 * math.pi * i / sides)) for i in range(sides)]
    ob = loft([[(0, y, z) for y, z in ring], [(length, y, z) for y, z in ring]], t, mat, bevel)
    if sides > 8:
        for p in ob.data.polygons:
            p.use_smooth = len(p.vertices) == 4
    return ob


def keyboard(t, width=40, depth=14):
    """A deck that lies flat, with its back edge at the origin."""
    side([(0, -2.2), (0, 1.4), (2, 1.6), (depth, 0.2), (depth + 1.5, -0.8), (depth, -2.2)], width + 5, t, "Metal", 0.3)
    side([(1.6, 1.0), (1.6, 2.0), (depth - 0.8, 0.85), (depth - 0.8, 0)], width + 1.5, t, "Dark", 0.12)
    slope = math.degrees(math.atan2(1.15, depth - 2.4))
    columns, rows = 15, 4
    step = width / columns
    for row in range(rows):
        shift = 0.35 * (row - 1.5)
        for c in range(columns - 1):
            y = (c - (columns - 2) / 2) * step + shift
            x = 3.2 + row * 2.35
            slab(1.9, step * 0.82, 0.55, 0.2, t @ at(x, y, 2.0 - (x - 1.6) * 0.098, -slope), "Panel", 0)
    slab(1.2, width * 0.34, 0.45, 0.2, t @ at(12.0, 0, 0.98, -slope), "Glow", 0)


def sign(w, h, t):
    """A plate for the name of the board, with a strip of light around it. Notes where the text goes."""
    plate(w + 5, h + 3.4, 3.0, 2.6, t, "Metal", 0.35, 0.6)
    plate(w + 1.6, h + 1.4, 0.35, 1.2, t @ at(2.8), "Glow", 0)
    plate(w + 0.8, h + 0.6, 0.35, 0.9, t @ at(3.0), "Dark", 0)
    for sy in (-1, 1):
        rod(0.6, 0.5, t @ at(2.9, sy * (w / 2 + 1.5)), "Edge")
    places["sign"] = (t @ at(3.4), (w, h))


def head(w, h, t, border=7.0, deep=7.0):
    """The housing around a screen, with its back at the origin. Returns where the screen is."""
    ow, oh = w + 2 * border, h + 2 * border
    cut = border * 1.15
    plate(ow - 6, oh - 6, 3.5, cut, t, "Metal", 0.4)
    plate(ow, oh, deep - 2, cut, t @ at(2), "Metal", 0.5)
    frame(ow - 1.2, oh - 1.2, cut, w, h, 1.2, deep - 0.5, deep + 2.6, t, "Panel", 0.3, slope=1.6)
    plate(w + 0.6, h + 0.6, 0.4, 1.0, t @ at(deep), "Glass", 0)
    # A thin light around the screen.
    frame(w + 0.2, h + 0.2, 1.2, w - 0.7, h - 0.7, 1.0, deep + 0.2, deep + 0.75, t, "Glow", 0, slope=0)
    front = deep + 2.6
    for sy in (-1, 1):
        # Armor on the corners, held by bolts.
        for sz in (-1, 1):
            bm = bmesh.new()
            a, b = ow / 2 + 0.8, oh / 2 + 0.8
            s = border * 1.9
            shape = [(a - cut - 0.2, b), (a, b - cut - 0.2), (a, b - s - 3), (a - border * 0.62, b - s - 1), (a - border * 0.62, b - cut * 0.95), (a - cut * 0.95, b - border * 0.62), (a - s - 1, b - border * 0.62), (a - s - 3, b)]
            rings = [[bm.verts.new((x, sy * y, sz * z)) for y, z in shape] for x in (1.2, front + 0.9)]
            for i in range(8):
                bm.faces.new((rings[0][i], rings[0][(i + 1) % 8], rings[1][(i + 1) % 8], rings[1][i]))
            bm.faces.new(rings[0])
            bm.faces.new(rings[1])
            add(bm, t, "Accent", 0.3)
            rod(0.95, 0.8, t @ at(front + 0.7, sy * (a - s + 0.4), sz * (b - border * 0.31)), "Edge")
            rod(0.95, 0.8, t @ at(front + 0.7, sy * (a - border * 0.31), sz * (b - s + 0.4)), "Edge")
        # Ribs down the sides.
        count = max(3, int(h / 9))
        for i in range(count):
            z = (i - (count - 1) / 2) * 2.6
            plate(border * 0.5, 1.3, 1.0, 0.3, t @ at(front - 0.3, sy * (ow / 2 - border * 0.5), z), "Dark", 0.1)
    # A badge and two lights below the screen.
    z = -(h / 2 + border * 0.52)
    rod(border * 0.36, 0.9, t @ at(front - 0.2, 0, z), "Accent", 6, 0.12)
    rod(border * 0.20, 0.4, t @ at(front + 0.6, 0, z), "Glow", 6, 0)
    for sy in (-1, 1):
        plate(border * 1.2, 0.7, 0.5, 0.2, t @ at(front - 0.2, sy * border * 1.25, z), "Glow", 0)
    # The sign stands up from the top edge.
    sign(round(w * 0.64), 5.6, t @ at(front - 0.6, 0, oh / 2 + 1.6))
    return t @ at(deep + 0.55)


def wall_back():
    """What shows through a window that the wall mount is on. Nothing goes behind x = 0, so that it fits flat."""
    frame(62, 70, 9, 48, 56, 7, 2.6, 0, at(), "Panel", 0.4, slope=2)
    plate(52, 60, 1.5, 8, at(2.5), "Dark", 0)

    def back(y=0, z=0, x=2.5):
        return at(x, y, z, 0, 180)

    # A glowing core, with lines that run out to the sides.
    for radius, length, mat in ((10, 0.8, "Metal"), (8.6, 1.2, "Accent"), (6.6, 1.3, "Glow"), (5.9, 1.7, "Metal"), (2.6, 1.9, "Glow")):
        rod(radius, length, back(), mat, 6, 0 if mat == "Glow" else 0.2)
    for sy in (-1, 1):
        for z, length in ((-3.2, 7), (0, 10), (3.2, 7)):
            plate(length, 0.5, 0.4, 0.1, back(sy * (9 + length / 2), z), "Glow", 0)
            rod(0.9, 0.9, back(sy * (9 + length), z), "Edge", 6, 0.1)
        # Pipes up both sides, held by clamps.
        rod(1.0, 48, at(1.4, sy * 21.8, -24) @ Matrix.Rotation(math.radians(-90), 4, "Y"), "Accent", 16, 0)
        for z in (-18, 0, 18):
            plate(3.2, 2.2, 2.1, 0.4, back(sy * 21.8, z), "Metal", 0.2)
    # Cooling fins above.
    for i in range(8):
        plate(34 - abs(i - 3.5) * 0.8, 0.8, 1.9, 0.2, back(0, 13 + i * 1.75), "Panel", 0.1)
    # Coils below.
    for z in (-15, -19.5, -24):
        rod(0.9, 34, at(1.3, -17, z, 0, 90), "Accent", 16, 0)
        for i in range(9):
            rod(1.2, 1.4, at(1.3, -16.7 + i * 4, z, 0, 90), "Metal", 16, 0.1)
    for sy in (-1, 1):
        for sz in (-1, 1):
            rod(1.0, 1.0, back(sy * 15, sz * 10.2), "Edge", 6, 0.1)


def wall_mount():
    """The origin is in the middle of its back, against the wall."""
    w, h = 64, 43
    wall_back()
    for sy in (-1, 1):
        for sz in (-1, 1):
            rod(1.5, 1.2, at(2.4, sy * 25, sz * 31.6), "Edge")
        # Short stacks on top.
        rod(1.7, 14, at(3.6, sy * 17, 26) @ Matrix.Rotation(math.radians(-90), 4, "Y"), "Accent", 16, 0.15)
        rod(2.5, 3.5, at(3.6, sy * 17, 38.5) @ Matrix.Rotation(math.radians(-90), 4, "Y"), "Metal", 16, 0.3)
        # Arms for the keyboard.
        side([(2, -42), (2, -30), (9, -32), (15, -37.2), (15, -39.5)], 2.2, at(0, sy * 15), "Accent", 0.25)
    screen = head(w, h, at(4))
    keyboard(at(8, 0, -35.5, -6))
    return screen, (w, h)


def desktop():
    """The origin is on the desk, below the middle."""
    w, h = 52, 35
    slab(36, 50, 3.4, 7, at(-4), "Metal", 0.4, 1.2)
    slab(26, 38, 1.6, 5, at(-5, 0, 3.4), "Panel", 0.3, 0.8)
    for sy in (-1, 1):
        slab(20, 1.0, 0.5, 0.3, at(-4, sy * 21.6, 3.2), "Glow", 0)
        side([(-15, 4), (3, 4), (-1, 17), (-6, 23), (-13, 23)], 3, at(0, sy * 12), "Accent", 0.3)
    side([(-14, 4), (1, 4), (-4, 24), (-13, 24)], 18, at(), "Metal", 0.5, 0.8)
    for i in range(4):
        slab(0.8, 12, 1.2, 0.2, at(0.4 - i * 0.75, 0, 7 + i * 3), "Dark", 0.1)
    t = at(-9, 0, 36, 12)
    screen = head(w, h, t, 5.5, 6.5)
    # A vented hump behind.
    plate(34, 24, 7, 6, t @ at(0.5, 0, 0) @ Matrix.Rotation(math.pi, 4, "Z"), "Metal", 0.5, 3)
    for i in range(5):
        plate(20, 1.1, 0.8, 0.3, t @ at(-6.3, 0, (i - 2) * 2.6) @ Matrix.Rotation(math.pi, 4, "Z"), "Dark", 0.1)
    keyboard(at(16.5, 0, 2.3), 38, 13)
    return screen, (w, h)


def pedestal():
    """The origin is on the floor, below the middle."""
    w, h = 56, 37
    slab(58, 62, 4, 14, at(-2), "Metal", 0.5, 1.0)
    slab(46, 50, 4, 11, at(-3, 0, 4), "Panel", 0.4, 3)
    for sx in (-1, 1):
        for sy in (-1, 1):
            rod(1.7, 1.4, at(-2 + sx * 25.3, sy * 15, 3.9) @ Matrix.Rotation(math.radians(-90), 4, "Y"), "Edge")
    # The column leans forward a little, with armor on its sides.
    side([(-18, 7), (11, 7), (6, 45), (9, 92), (-6, 112), (-15, 112)], 30, at(), "Metal", 0.6, 0.85)
    for sy in (-1, 1):
        side([(-14, 10), (5, 10), (1, 46), (3, 84), (-6, 98), (-12, 98)], 3, at(0, sy * 15.0), "Accent", 0.35)
        for z in (18, 80):
            rod(1.3, 1.0, at(-6, sy * 16.4, z, 0, 90 * sy), "Edge")
        # Lights up the front.
        slab(0.8, 1.2, 30, 0.2, at(10.7, sy * 9, 10) @ Matrix.Rotation(math.radians(-7.5), 4, "Y"), "Glow", 0)
    plate(13, 22, 1.2, 3, at(8.0, 0, 27, -0) @ Matrix.Rotation(math.radians(-7.5), 4, "Y"), "Panel", 0.3)
    for i in range(4):
        plate(8, 1.2, 0.8, 0.3, at(8.9 - (i - 1.5) * 0.4, 0, 27 + (i - 1.5) * 3.4) @ Matrix.Rotation(math.radians(-7.5), 4, "Y"), "Dark", 0.1)
    for sy in (-1, 1):
        side([(2, 76), (2, 88), (14, 94), (24, 94), (24, 92)], 2.6, at(0, sy * 13), "Accent", 0.3)
    t = at(-4, 0, 119, 24)
    screen = head(w, h, t, 6, 6.5)
    plate(38, 28, 7, 7, t @ at(0.5) @ Matrix.Rotation(math.pi, 4, "Z"), "Metal", 0.5, 3.5)
    keyboard(at(12.5, 0, 95.5, -4), 40, 13)
    return screen, (w, h)


def tablet():
    """The origin is in the middle. Thin, so everything is smaller."""
    w, h = 25, 17.4
    ow, oh = w + 6.4, h + 5
    plate(ow - 1, oh - 1, 1.5, 2.6, at(-1.0), "Metal", 0.15, 0.2)
    frame(ow, oh, 3, w, h, 0.5, 0.2, 1.0, at(), "Panel", 0.12, slope=0.5)
    plate(w + 0.4, h + 0.4, 0.2, 0.5, at(0.25), "Glass", 0)
    frame(w + 0.1, h + 0.1, 0.5, w - 0.25, h - 0.25, 0.45, 0.4, 0.6, at(), "Glow", 0, slope=0)
    for sy in (-1, 1):
        for sz in (-1, 1):
            bm = bmesh.new()
            a, b = ow / 2 + 0.35, oh / 2 + 0.35
            shape = [(a - 3.1, b), (a, b - 3.1), (a, b - 6.2), (a - 1.5, b - 5.4), (a - 1.5, b - 3.1), (a - 3.1, b - 1.3), (a - 5.4, b - 1.3), (a - 6.2, b)]
            rings = [[bm.verts.new((x, sy * y, sz * z)) for y, z in shape] for x in (-1.3, 1.35)]
            for i in range(8):
                bm.faces.new((rings[0][i], rings[0][(i + 1) % 8], rings[1][(i + 1) % 8], rings[1][i]))
            bm.faces.new(rings[0])
            bm.faces.new(rings[1])
            add(bm, at(), "Accent", 0.12)
            rod(0.42, 0.3, at(1.3, sy * (a - 0.75), sz * (b - 5.0)), "Edge", 6, 0.05)
        for i in range(5):
            plate(1.5, 0.55, 0.45, 0.1, at(0.9, sy * (ow / 2 - 1.55), (i - 2) * 1.15), "Dark", 0.05)
    rod(0.85, 0.35, at(0.9, 0, -(h / 2 + 1.35)), "Accent", 6, 0.05)
    rod(0.45, 0.2, at(1.2, 0, -(h / 2 + 1.35)), "Glow", 6, 0)
    # A short antenna.
    rod(0.45, 3.4, at(-0.2, ow / 2 - 5.5, oh / 2 - 0.3) @ Matrix.Rotation(math.radians(-90), 4, "Y"), "Dark", 12, 0.1)
    # The name of the board goes on the top edge.
    plate(13.4, 1.9, 0.3, 0.4, at(0.95, 0, h / 2 + 1.35), "Dark", 0)
    places["sign"] = (at(1.3, 0, h / 2 + 1.35), (13, 1.6))
    # A plate on the back.
    plate(15, 10, 0.5, 2, at(-0.9) @ Matrix.Rotation(math.pi, 4, "Z"), "Panel", 0.1)
    rod(2.0, 0.3, at(-1.35) @ Matrix.Rotation(math.pi, 4, "Z"), "Accent", 6, 0.08)
    return at(0.55), (w, h)


def finish(name):
    """Joins the parts, gives them texture coordinates and writes the FBX file in meters."""
    bpy.ops.object.select_all(action="DESELECT")
    for ob in parts:
        ob.select_set(True)
    bpy.context.view_layer.objects.active = parts[0]
    bpy.ops.object.convert(target="MESH")
    bpy.ops.object.join()
    ob = bpy.context.view_layer.objects.active
    ob.name = ob.data.name = name
    ob.data.transform(Matrix.Scale(0.01, 4) @ ob.matrix_world)
    ob.matrix_world = Matrix()
    uv = ob.data.uv_layers.new(name="UVMap")
    for p in ob.data.polygons:
        axis = max(range(3), key=lambda i: abs(p.normal[i]))
        for loop in p.loop_indices:
            v = ob.data.vertices[ob.data.loops[loop].vertex_index].co
            uv.data[loop].uv = [(v.y, v.z), (v.x, v.z), (v.x, v.y)][axis]
    bpy.ops.export_scene.fbx(filepath=os.path.join(OUT, name + ".fbx"), use_selection=True, object_types={"MESH"}, mesh_smooth_type="FACE", add_leaf_bones=False, bake_anim=False)
    return ob


def picture(ob, name, size, side=1):
    scene = bpy.context.scene
    scene.render.engine = "CYCLES"
    scene.cycles.samples = 48
    scene.cycles.use_denoising = True
    scene.render.resolution_x, scene.render.resolution_y = 1000, 1000
    scene.view_settings.exposure = 0.4
    world = scene.world or bpy.data.worlds.new("World")
    scene.world = world
    world.use_nodes = True
    world.node_tree.nodes["Background"].inputs[0].default_value = (0.35, 0.42, 0.5, 1)
    world.node_tree.nodes["Background"].inputs[1].default_value = 0.5
    box = [ob.matrix_world @ Vector(c) for c in ob.bound_box]
    middle = sum(box, Vector()) / 8
    camera = bpy.data.objects.new("Camera", bpy.data.cameras.new("Camera"))
    camera.location = middle + Vector((side, 0.62, 0.42)).normalized() * size * 2.6
    camera.rotation_euler = (middle - camera.location).to_track_quat("-Z", "Y").to_euler()
    camera.data.lens = 60
    bpy.context.collection.objects.link(camera)
    scene.camera = camera
    for place, power, color in (((1.6, 2.0, 2.2), 70, (1, 0.93, 0.85)), ((1.5, -2.4, 0.8), 45, (0.7, 0.85, 1)), ((-1.5, 0.5, 2.5), 60, (1, 1, 1))):
        data = bpy.data.lights.new("Light", "AREA")
        data.energy = power * size * size * 2
        data.size = size
        data.color = color
        light = bpy.data.objects.new("Light", data)
        light.location = middle + Vector((place[0] * side, *place[1:])) * size
        light.rotation_euler = (middle - light.location).to_track_quat("-Z", "Y").to_euler()
        bpy.context.collection.objects.link(light)
    scene.render.filepath = os.path.join(PREVIEW, name + ".png")
    bpy.ops.render.render(write_still=True)


os.makedirs(OUT, exist_ok=True)
materials()
for name, build in (("SM_Terminal_Wall", wall_mount), ("SM_Terminal_Desktop", desktop), ("SM_Terminal_Pedestal", pedestal), ("SM_Tablet", tablet)):
    reset()
    screen, size = build()
    ob = finish(name)
    place = screen.to_translation()
    tilt = math.degrees(math.atan2(screen[2][0], screen[0][0]))
    print(f"FRAME {name}: screen at {place.x:.2f}, {place.z:.2f}, tilt {tilt:.1f}, size {size[0]} x {size[1]}; {len(ob.data.polygons)} faces; bounds {[round(d * 100, 1) for d in ob.dimensions]}")
    place, size = places["sign"][0].to_translation(), places["sign"][1]
    print(f"FRAME {name}: sign at {place.x:.2f}, {place.z:.2f}, size {size[0]} x {size[1]}")
    if PREVIEW:
        picture(ob, name, max(ob.dimensions))
        if build is wall_mount:
            picture(ob, name + "_Back", max(ob.dimensions), -1)
