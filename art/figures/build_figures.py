"""Builds the three original figure concepts in Blender.

    blender -b -P art/figures/build_figures.py

Writes art/figures/figures.blend (open and edit it in Blender), one .glb per
figure plus the lineup scene in art/figures/export/, and preview renders in
art/figures/renders/.

Units: 1 Blender unit = 1 mm. Z is up and the figures face -Y.
Brick standard: 8 mm stud pitch, 3.2 mm plate, 9.6 mm brick, 4.8 mm studs.
Every figure stands on studs: each foot has a stud recess on its underside.

Each figure is a hierarchy of separate parts whose origins sit on their
joints (hip, knee, ankle, waist, neck, shoulder, elbow, wrist), so in Blender
you pose it by selecting a part and rotating it.
"""
import bpy, math, os
from mathutils import Vector, Matrix

HERE = os.path.dirname(os.path.abspath(__file__))
EXPORT = os.path.join(HERE, "export")
RENDERS = os.path.join(HERE, "renders")
os.makedirs(EXPORT, exist_ok=True)
os.makedirs(RENDERS, exist_ok=True)

PITCH, PLATE, BRICK = 8.0, 3.2, 9.6
STUD_R, STUD_H, GAP = 2.4, 1.7, 0.1
BAR_HOLE_R = 1.65  # grips a standard 3.2 mm bar

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.unit_settings.system = 'METRIC'
scene.unit_settings.length_unit = 'MILLIMETERS'
scene.unit_settings.scale_length = 0.001

# ---------------------------------------------------------------- helpers

def lin(c):
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4

MATS = {}
def mat(name, hexcol, rough=0.3):
    if name in MATS:
        return MATS[name]
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    h = hexcol.lstrip('#')
    rgb = [lin(int(h[i:i + 2], 16) / 255) for i in (0, 2, 4)]
    bsdf = m.node_tree.nodes["Principled BSDF"]
    bsdf.inputs["Base Color"].default_value = (*rgb, 1)
    bsdf.inputs["Roughness"].default_value = rough
    m.diffuse_color = (*rgb, 1)
    MATS[name] = m
    return m

def active():
    return bpy.context.view_layer.objects.active

def sel(*objs):
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        o.select_set(True)
    bpy.context.view_layer.objects.active = objs[0]

def empty(name, loc):
    bpy.ops.object.empty_add(type='PLAIN_AXES', radius=6, location=loc)
    o = active()
    o.name = name
    return o

def rbox(name, size, loc, r, taper=(1, 1), seg=4):
    """Rounded box; taper scales the top face (x, y)."""
    bpy.ops.mesh.primitive_cube_add(size=1, location=loc)
    o = active()
    o.name = name
    for v in o.data.vertices:
        v.co.x *= size[0]; v.co.y *= size[1]; v.co.z *= size[2]
        if v.co.z > 0:
            v.co.x *= taper[0]; v.co.y *= taper[1]
    if r > 0:
        b = o.modifiers.new("round", 'BEVEL')
        b.width, b.segments, b.limit_method = r, seg, 'NONE'
    return o

def ball(name, r, loc, scale=(1, 1, 1)):
    bpy.ops.mesh.primitive_uv_sphere_add(radius=r, segments=28, ring_count=15, location=loc)
    o = active()
    o.name = name
    o.scale = scale
    return o

def capsule(name, r, p0, p1):
    p0, p1 = Vector(p0), Vector(p1)
    d = p1 - p0
    bpy.ops.mesh.primitive_uv_sphere_add(radius=r, segments=24, ring_count=13, location=(0, 0, 0))
    o = active()
    o.name = name
    half = d.length / 2
    for v in o.data.vertices:
        v.co.z += half if v.co.z > 0 else -half
    o.rotation_mode = 'QUATERNION'
    o.rotation_quaternion = Vector((0, 0, 1)).rotation_difference(d.normalized())
    o.location = (p0 + p1) / 2
    return o

CUTTERS = []
def cut(o, r, depth, loc, axis='Z'):
    rot = {'Z': (0, 0, 0), 'Y': (math.pi / 2, 0, 0), 'X': (0, math.pi / 2, 0)}[axis]
    bpy.ops.mesh.primitive_cylinder_add(radius=r, depth=depth, vertices=32, location=loc, rotation=rot)
    c = active()
    c.name = "cutter"
    b = o.modifiers.new("cut", 'BOOLEAN')
    b.operation, b.object, b.solver = 'DIFFERENCE', c, 'EXACT'
    CUTTERS.append(c)

def finish(o, m, angle=None):
    """Apply modifiers and transforms, set material and shading."""
    sel(o)
    for md in list(o.modifiers):
        bpy.ops.object.modifier_apply(modifier=md.name)
    bpy.ops.object.transform_apply(location=False, rotation=True, scale=True)
    o.rotation_mode = 'XYZ'
    o.data.materials.append(m)
    if angle:
        bpy.ops.object.shade_smooth_by_angle(angle=math.radians(angle))
    else:
        bpy.ops.object.shade_smooth()
    return o

def pivot(o, p):
    scene.cursor.location = p
    sel(o)
    bpy.ops.object.origin_set(type='ORIGIN_CURSOR')

def parent(child, par):
    child.parent = par
    child.matrix_parent_inverse = par.matrix_world.inverted()

def join(name, *objs):
    sel(*objs)
    bpy.ops.object.join()
    o = active()
    o.name = name
    return o

def pose(parts, angles):
    for k, (x, y, z) in angles.items():
        parts[k].rotation_euler = (math.radians(x), math.radians(y), math.radians(z))

# ---------------------------------------------------------------- bricks

def brick(name, nx, ny, h, center, z0, m):
    """Brick or plate with studs; center is the footprint centre."""
    W, D = nx * PITCH - 2 * GAP, ny * PITCH - 2 * GAP
    cx, cy = center
    bpy.ops.mesh.primitive_cube_add(size=1, location=(cx, cy, z0 + h / 2))
    o = active()
    o.name = name
    o.scale = (W, D, h)
    sel(o)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    import bmesh
    bm = bmesh.new()
    bm.from_mesh(o.data)
    for i in range(nx):
        for j in range(ny):
            sx = cx - nx * PITCH / 2 + PITCH / 2 + i * PITCH - cx
            sy = cy - ny * PITCH / 2 + PITCH / 2 + j * PITCH - cy
            bmesh.ops.create_cone(bm, cap_ends=True, cap_tris=False, segments=24,
                                  radius1=STUD_R, radius2=STUD_R, depth=STUD_H,
                                  matrix=Matrix.Translation((sx, sy, h / 2 + STUD_H / 2)))
    bm.to_mesh(o.data)
    bm.free()
    b = o.modifiers.new("edge", 'BEVEL')
    b.width, b.segments = 0.2, 2
    return finish(o, m, 30)

# ---------------------------------------------------------------- jointed humanoid (A and C)

def humanoid(tag, P, C, ox, oy):
    def at(x, y, z):
        return Vector((ox + x, oy + y, z))
    M = {k: mat(f"{tag}_{k}", v) for k, v in C.items()}
    parts = {}
    root = empty(tag, at(0, 0, 0))
    parts['root'] = root

    fw, fd, fh = P['foot']
    ank = fh
    knee = ank + P['shin']
    hip = knee + P['thigh']
    pw, pd, ph = P['pelvis']
    ptop = hip + ph * 0.75

    pelvis = finish(rbox(f"{tag}_pelvis", (pw, pd, ph), at(0, 0, hip + ph * 0.25), 1.6), M['pants'], 40)
    pivot(pelvis, at(0, 0, hip))
    parent(pelvis, root)
    parts['pelvis'] = pelvis

    for side, sx in (('L', 1), ('R', -1)):
        x = 4 * sx  # feet sit on two neighbouring studs
        foot = rbox(f"{tag}_foot_{side}", (fw, fd, fh), at(x, -P['toe'], fh / 2), 1.3)
        cut(foot, STUD_R + 0.05, 2 * (STUD_H + 0.2), at(x, 0, 0))
        finish(foot, M['shoes'], 40)
        pivot(foot, at(x, 0, ank))
        shin = finish(capsule(f"{tag}_shin_{side}", P['shin_r'], at(x, 0, ank + P['shin_r'] * 0.7), at(x, 0, knee)), M['pants'])
        kb = finish(ball(f"{tag}_knee_{side}", P['knee_r'], at(x, 0, knee)), M['pants'])
        pivot(shin, at(x, 0, knee))
        thigh = finish(capsule(f"{tag}_thigh_{side}", P['thigh_r'], at(x, 0, knee), at(x, 0, hip)), M['pants'])
        hb = finish(ball(f"{tag}_hipball_{side}", P['hip_r'], at(x, 0, hip)), M['pants'])
        pivot(thigh, at(x, 0, hip))
        parent(foot, shin); parent(kb, shin); parent(shin, thigh); parent(hb, thigh); parent(thigh, pelvis)
        parts.update({f'foot_{side}': foot, f'shin_{side}': shin, f'thigh_{side}': thigh})

    wz = ptop + P['waist_r'] * 0.3
    wb = finish(ball(f"{tag}_waist", P['waist_r'], at(0, 0, wz)), M['pants'])
    bw, bd = P['chest_bot']
    tw, td = P['chest_top']
    ch = P['chest_h']
    chest = finish(rbox(f"{tag}_chest", (bw, bd, ch), at(0, 0, wz + ch / 2), 2.0, taper=(tw / bw, td / bd)), M['shirt'], 40)
    pivot(chest, at(0, 0, wz))
    parent(wb, chest); parent(chest, pelvis)
    parts['chest'] = chest
    ctop = wz + ch

    # head
    nz = ctop + P['neck_r'] * 0.5
    nb = finish(ball(f"{tag}_neck", P['neck_r'], at(0, 0, nz)), M['skin'])
    hw, hd, hh = P['head']
    chin = P['chin']
    hz0 = nz + P['neck_r'] * 0.4
    head = finish(rbox(f"{tag}_head", (hw * chin, hd * chin, hh), at(0, 0, hz0 + hh / 2),
                       P['head_round'], taper=(1 / chin, 1 / chin), seg=5), M['skin'], 50)
    def face_y(t):  # front surface of the tapered head at height fraction t
        return -(hd / 2) * (chin + t * (1 - chin))
    ez = hz0 + hh * 0.52
    eyes = [finish(capsule(f"{tag}_eye_{s}", 0.85, at(sx * hw * 0.21, face_y(0.52) + 0.3, ez - 0.5),
                           at(sx * hw * 0.21, face_y(0.52) + 0.3, ez + 0.5)), M['face'])
            for s, sx in (('L', 1), ('R', -1))]
    mz = hz0 + hh * 0.28
    mouth = finish(capsule(f"{tag}_mouth", 0.35, at(-1.1, face_y(0.28) + 0.2, mz), at(1.1, face_y(0.28) + 0.2, mz)), M['face'])
    htop = hz0 + hh
    cap = finish(rbox(f"{tag}_hair_cap", (hw + 0.9, hd + 0.9, hh * 0.42), at(0, 0.15, htop + 0.7 - hh * 0.21), 2.8), M['hair'], 50)
    back = finish(rbox(f"{tag}_hair_back", (hw + 0.9, hd * 0.45, hh * 0.78), at(0, hd * 0.3, htop + 0.7 - hh * 0.39), 2.4), M['hair'], 50)
    hair = join(f"{tag}_hair", cap, back)
    pivot(head, at(0, 0, nz))
    for o in (nb, *eyes, mouth, hair):
        parent(o, head)
    parent(head, chest)
    parts['head'] = head

    # arms
    sz = ctop - P['sh_r'] * 1.1
    for side, sx in (('L', 1), ('R', -1)):
        x = P['arm_x'] * sx
        sb = finish(ball(f"{tag}_shoulder_{side}", P['sh_r'], at(x, 0, sz)), M['shirt'])
        ua = finish(capsule(f"{tag}_upperarm_{side}", P['ua_r'], at(x, 0, sz), at(x, 0, sz - P['ua'])), M['shirt'])
        ez2 = sz - P['ua']
        eb = finish(ball(f"{tag}_elbow_{side}", P['el_r'], at(x, 0, ez2)), M['skin'])
        fa = finish(capsule(f"{tag}_forearm_{side}", P['fa_r'], at(x, 0, ez2), at(x, 0, ez2 - P['fa'])), M['skin'])
        wr = ez2 - P['fa']
        aw, ad, ah = P['hand']
        hcen = wr - ah / 2 + P['fa_r'] * 0.3
        hc = hcen - ah * 0.12  # grip hole sits low in the fist
        hand = rbox(f"{tag}_hand_{side}", (aw, ad, ah), at(x, 0, hcen), min(aw, ad) * 0.38, taper=(0.85, 0.9))
        # grip socket opens at the front of the fist and stops 1.2 mm short of the back
        cut(hand, BAR_HOLE_R, ad + 0.8, at(x, -1.6, hc), 'Y')
        for k in (-1, 0, 1):  # finger grooves across the back of the fist
            cut(hand, 0.32, ah, at(x + sx * (aw / 2 + 0.05), k * ad * 0.24, hc), 'Z')
        finish(hand, M['skin'], 45)
        # mitten thumb wraps over the front of the grip, so the fist reads closed
        thumb = finish(capsule(f"{tag}_thumb_{side}", 1.05,
                               at(x - sx * (aw / 2 - 0.4), -ad / 2 + 0.9, hc + BAR_HOLE_R + 1.15),
                               at(x + sx * (aw / 2 - 1.3), -ad / 2 + 0.6, hc + BAR_HOLE_R + 1.05)), M['skin'])
        pivot(ua, at(x, 0, sz)); pivot(fa, at(x, 0, ez2)); pivot(hand, at(x, 0, wr))
        parent(sb, ua); parent(eb, fa); parent(thumb, hand)
        parent(hand, fa); parent(fa, ua); parent(ua, chest)
        parts.update({f'ua_{side}': ua, f'fa_{side}': fa, f'hand_{side}': hand})
        parts[f'grip_{side}'] = at(x, 0, hc)
    return parts

# ---------------------------------------------------------------- chunky figure (B)

def chunky(tag, C, ox, oy):
    def at(x, y, z):
        return Vector((ox + x, oy + y, z))
    M = {k: mat(f"{tag}_{k}", v) for k, v in C.items()}
    parts = {}
    root = empty(tag, at(0, 0, 0))
    parts['root'] = root

    body = finish(ball(f"{tag}_body", 1, at(0, 0, 12.6), scale=(8.6, 7.4, 9.6)), M['body'])
    pivot(body, at(0, 0, 4))
    parent(body, root)
    for side, sx in (('L', 1), ('R', -1)):
        foot = rbox(f"{tag}_foot_{side}", (7.2, 15.0, 4.0), at(4 * sx, 0, 2.0), 1.8)
        for sy in (-4, 4):  # 2x2 footprint
            cut(foot, STUD_R + 0.05, 2 * (STUD_H + 0.2), at(4 * sx, sy, 0))
        finish(foot, M['shoes'], 40)
        parent(foot, body)

    # head
    neck = finish(capsule(f"{tag}_neck", 3.2, at(0, 0, 21.2), at(0, 0, 22.6)), M['skin'])
    head = finish(rbox(f"{tag}_head", (15.4, 13.0, 13.2), at(0, 0, 29.4), 4.6, seg=6), M['skin'], 50)
    hat = finish(ball(f"{tag}_hat", 1, at(0, 0.3, 33.2), scale=(8.25, 7.2, 5.6)), M['hat'])
    pom = finish(ball(f"{tag}_pom", 2.3, at(0, 0.3, 39.2)), M['pom'])
    fy = -6.5
    eyes = [finish(capsule(f"{tag}_eye_{s}", 1.15, at(sx * 3.3, fy + 0.4, 29.1), at(sx * 3.3, fy + 0.4, 30.3)), M['face'])
            for s, sx in (('L', 1), ('R', -1))]
    cheeks = [finish(ball(f"{tag}_cheek_{s}", 1, at(sx * 5.0, fy + 0.35, 26.9), scale=(1.4, 0.5, 0.9)), M['cheek'])
              for s, sx in (('L', 1), ('R', -1))]
    mouth = finish(capsule(f"{tag}_mouth", 0.4, at(-1.0, fy + 0.15, 26.4), at(1.0, fy + 0.15, 26.4)), M['face'])
    pivot(head, at(0, 0, 21.8))
    for o in (neck, hat, pom, mouth, *eyes, *cheeks):
        parent(o, head)
    parent(head, body)
    parts['head'] = head

    for side, sx in (('L', 1), ('R', -1)):
        arm = finish(capsule(f"{tag}_arm_{side}", 2.5, at(8.0 * sx, 0, 17.4), at(11.0 * sx, 0, 11.8)), M['body'])
        hand = ball(f"{tag}_hand_{side}", 1, at(11.9 * sx, 0, 9.9), scale=(3.2, 3.7, 3.6))
        cut(hand, BAR_HOLE_R, 7.9, at(11.9 * sx, -1.75, 9.4), 'Y')
        finish(hand, M['skin'])
        thumb = finish(ball(f"{tag}_thumb_{side}", 1.35, at(11.4 * sx, -2.6, 12.0)), M['skin'])
        pivot(arm, at(8.0 * sx, 0, 17.4))
        parent(thumb, hand); parent(hand, arm); parent(arm, body)
        parts[f'arm_{side}'] = arm
    return parts

# ---------------------------------------------------------------- build the lineup

A = humanoid("A_jointed",
    dict(foot=(6.6, 9.2, 4.2), toe=0.9, shin=8.0, shin_r=2.2, knee_r=2.35, thigh=8.0, thigh_r=2.6,
         hip_r=2.7, pelvis=(13.0, 7.6, 5.0), waist_r=3.0, chest_bot=(11.0, 7.2), chest_top=(15.6, 8.2),
         chest_h=11.0, sh_r=2.5, arm_x=9.6, ua=6.4, ua_r=2.15, el_r=2.15, fa=6.0, fa_r=2.0,
         hand=(5.8, 7.0, 6.6), neck_r=2.3, head=(11.6, 10.4, 11.0), chin=0.82, head_round=3.2),
    dict(skin="#c98e6b", shirt="#23a99c", pants="#363b52", shoes="#ecebe6", hair="#2b1d16", face="#1b1b1f"),
    -48, -4)

B = chunky("B_chunky",
    dict(body="#ff7a3d", skin="#f1c7a6", shoes="#30343f", hat="#3f6ad8", pom="#f4f4f0",
         face="#1b1b1f", cheek="#f29a9a"),
    -16, 0)

C = humanoid("C_slim",
    dict(foot=(6.0, 9.6, 3.6), toe=1.2, shin=11.5, shin_r=1.9, knee_r=2.0, thigh=11.0, thigh_r=2.3,
         hip_r=2.4, pelvis=(12.0, 6.6, 4.6), waist_r=2.5, chest_bot=(10.0, 6.4), chest_top=(14.2, 7.4),
         chest_h=13.5, sh_r=2.2, arm_x=9.2, ua=9.0, ua_r=1.85, el_r=1.85, fa=8.0, fa_r=1.7,
         hand=(5.2, 6.4, 6.0), neck_r=2.0, head=(9.0, 9.4, 10.0), chin=0.8, head_round=2.8),
    dict(skin="#8a5a3c", shirt="#d94a5a", pants="#2c5d8f", shoes="#c9a27a", hair="#1a1210", face="#141416"),
    16, -4)

# A holds a hammer by its 3.2 mm handle, to show the hand grip
g = A['grip_R']
metal = mat("A_tool_metal", "#9aa1aa", 0.25)
wood = mat("A_tool_handle", "#c08a4e", 0.5)
handle = finish(capsule("A_jointed_hammer_handle", 1.6, g + Vector((0, 0.8, 0)), g + Vector((0, -12, 0))), wood)
hhead = finish(rbox("A_jointed_hammer_head", (3.6, 3.8, 9.0), g + Vector((0, -13.5, 1.2)), 0.6), metal, 40)
hammer = join("A_jointed_hammer", handle, hhead)
parent(hammer, A['hand_R'])

for c in CUTTERS:
    bpy.data.objects.remove(c, do_unlink=True)

pose(A, {'ua_R': (-38, 6, 0), 'fa_R': (-52, 0, 0), 'ua_L': (6, -7, 0), 'head': (0, 0, 14)})
pose(B, {'arm_R': (0, 110, 0), 'arm_L': (0, -10, 0), 'head': (0, 6, -8)})
pose(C, {'ua_L': (4, -8, 0), 'ua_R': (4, 8, 0), 'fa_L': (-14, 0, 0), 'fa_R': (-10, 0, 0), 'head': (0, 0, -10)})

ground = mat("baseplate", "#5f9e6a", 0.45)
baseplate = brick("baseplate", 24, 10, PLATE, (0, 0), -PLATE, ground)
ruler = [brick(f"ruler_{i}", 1, 1, BRICK, (44, -4), i * BRICK,
               mat("ruler_light" if i % 2 == 0 else "ruler_dark", "#ece8df" if i % 2 == 0 else "#a4adb8"))
         for i in range(6)]
brick("brick_2x4", 4, 2, BRICK, (72, 0), 0, mat("brick_blue", "#3f6ad8"))

bpy.ops.wm.save_as_mainfile(filepath=os.path.join(HERE, "figures.blend"))

# ---------------------------------------------------------------- export

def descendants(o):
    out = [o]
    for c in o.children:
        out += descendants(c)
    return out

def export(path, objs):
    sel(*objs)
    bpy.ops.export_scene.gltf(filepath=path, export_format='GLB', use_selection=True,
                              export_apply=True, export_yup=True)

for parts in (A, B, C):
    root = parts['root']
    keep = root.location.copy()
    root.location = (0, 0, 0)
    bpy.context.view_layer.update()
    export(os.path.join(EXPORT, f"{root.name}.glb"), descendants(root))
    root.location = keep
bpy.context.view_layer.update()
lineup = [o for o in scene.objects if o.type in ('MESH', 'EMPTY')]
export(os.path.join(EXPORT, "lineup.glb"), lineup)

def glb_to_gltf(src, dst):
    """Repack a .glb as JSON glTF with the binary buffer embedded (lossless)."""
    import base64, json, struct
    data = open(src, 'rb').read()
    n = struct.unpack_from('<I', data, 12)[0]
    doc = json.loads(data[20:20 + n])
    off = 20 + n
    blen = struct.unpack_from('<I', data, off)[0]
    doc['buffers'][0]['uri'] = 'data:application/octet-stream;base64,' + base64.b64encode(data[off + 8:off + 8 + blen]).decode()
    with open(dst, 'w') as f:
        json.dump(doc, f, separators=(',', ':'))

# the web viewer loads the same scene as JSON glTF, because the artifact host does not serve .glb
os.makedirs(os.path.join(HERE, "viewer"), exist_ok=True)
glb_to_gltf(os.path.join(EXPORT, "lineup.glb"), os.path.join(HERE, "viewer", "lineup.json"))
if os.environ.get("FIG_NO_RENDER"):
    raise SystemExit

# ---------------------------------------------------------------- preview renders

scene.render.engine = 'CYCLES'
scene.cycles.device = 'CPU'
scene.cycles.samples = int(os.environ.get("FIG_SAMPLES", "48"))
scene.cycles.use_denoising = True
scene.render.resolution_x, scene.render.resolution_y = 1600, 900
world = bpy.data.worlds.new("sky")
scene.world = world
world.use_nodes = True
world.node_tree.nodes['Background'].inputs[0].default_value = (0.78, 0.84, 0.95, 1)
world.node_tree.nodes['Background'].inputs[1].default_value = 0.7
sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", 'SUN'))
sun.data.energy, sun.data.angle = 3.2, math.radians(8)
sun.rotation_euler = (math.radians(48), 0, math.radians(30))
scene.collection.objects.link(sun)

cam = bpy.data.objects.new("camera", bpy.data.cameras.new("camera"))
scene.collection.objects.link(cam)
scene.camera = cam
cam.data.clip_start, cam.data.clip_end = 1, 5000

def shoot(name, loc, target, lens=None, ortho=None):
    cam.location = loc
    cam.rotation_euler = (Vector(target) - Vector(loc)).to_track_quat('-Z', 'Y').to_euler()
    if ortho:
        cam.data.type, cam.data.ortho_scale = 'ORTHO', ortho
    else:
        cam.data.type, cam.data.lens = 'PERSP', lens
    scene.render.filepath = os.path.join(RENDERS, name)
    bpy.ops.render.render(write_still=True)

shoot("lineup.png", (70, -205, 95), (10, -4, 20), lens=55)
shoot("front.png", (12, -400, 26), (12, 0, 26), ortho=150)
shoot("closeup.png", (-20, -78, 32), (-21, -4, 14), lens=50)
