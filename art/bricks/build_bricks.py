"""Builds the brick kit in Blender.

    blender -b -P art/bricks/build_bricks.py

The heart of it is one Geometry Nodes group, "Brick", which you can add to any
object in Blender (Add Modifier > Geometry Nodes > Brick) and stretch with
its inputs:

    Studs X, Studs Y    footprint in studs (1..48)
    Height (plates)     1 = plate, 3 = brick, 6 = double-height brick ...
    Studs on top        off = smooth tile
    Slope rows          rows at the front (-Y) that slope down instead of carrying studs
    Slope lip           height in mm of the vertical face left at the bottom of a slope

Every size comes out at the standard dimensions:
    8.0 mm stud pitch, 0.1 mm clearance per side (8n - 0.2 mm wide)
    3.2 mm per plate (a brick is 3 plates, 9.6 mm)
    studs 4.8 mm diameter x 1.7 mm
    walls 1.2 mm, top 1.0 mm
    tubes 6.51 / 4.8 mm under 2-wide and wider parts, 3.2 mm pins under 1-wide parts

Outputs:
    art/bricks/bricks.blend      the node group plus a catalog of common parts
    art/bricks/export/glb/*.glb  one per part, millimetres, Y up
    art/bricks/export/obj/*.obj  one per part, metres, Y up (loads in Foundry's `mesh` entity)
    art/bricks/renders/catalog.png
"""
import bpy, math, os

HERE = os.path.dirname(os.path.abspath(__file__))
GLB = os.path.join(HERE, "export", "glb")
OBJ = os.path.join(HERE, "export", "obj")
OBJ_LOD = os.path.join(HERE, "export", "obj_lod")  # same parts without stud logos, for distant bricks
RENDERS = os.path.join(HERE, "renders")
for d in (GLB, OBJ, OBJ_LOD, RENDERS):
    os.makedirs(d, exist_ok=True)

PITCH, PLATE, GAP = 8.0, 3.2, 0.1
STUD_R, STUD_H = 2.4, 1.7
WALL, TOP = 1.2, 1.0
TUBE_OUT, TUBE_IN, PIN_R = 3.255, 2.4, 1.6
LOGO_SIZE, LOGO_H = 1.8, 0.12  # raised lettering on each stud

bpy.ops.wm.read_factory_settings(use_empty=True)
scene = bpy.context.scene
scene.unit_settings.system = 'METRIC'
scene.unit_settings.length_unit = 'MILLIMETERS'
scene.unit_settings.scale_length = 0.001

# ---------------------------------------------------------------- node-building helpers

ng = bpy.data.node_groups.new("Brick", 'GeometryNodeTree')
ng.is_modifier = True
nodes, links = ng.nodes, ng.links

def socket(name, typ, default=None, lo=None, hi=None, out=False):
    s = ng.interface.new_socket(name, in_out='OUTPUT' if out else 'INPUT', socket_type=typ)
    if default is not None:
        s.default_value = default
    if lo is not None:
        s.min_value = lo
    if hi is not None:
        s.max_value = hi
    return s

socket("Geometry", 'NodeSocketGeometry', out=True)
socket("Studs X", 'NodeSocketInt', 2, 1, 48)
socket("Studs Y", 'NodeSocketInt', 4, 1, 48)
socket("Height (plates)", 'NodeSocketInt', 3, 1, 36)
socket("Studs on top", 'NodeSocketBool', True)
socket("Logo on studs", 'NodeSocketBool', True)
socket("Logo text", 'NodeSocketString', "OAB")
socket("Slope rows", 'NodeSocketInt', 0, 0, 47)
socket("Slope lip", 'NodeSocketFloat', 1.7, 0.5, 20.0)
socket("Material", 'NodeSocketMaterial')

gi = nodes.new('NodeGroupInput')
go = nodes.new('NodeGroupOutput')
I = gi.outputs

def N(kind, **props):
    n = nodes.new(kind)
    for k, v in props.items():
        setattr(n, k, v)
    return n

def put(sock, v):
    if isinstance(v, bpy.types.NodeSocket):
        links.new(v, sock)
    else:
        sock.default_value = v

def M(op, a, b=None, c=None):
    n = N('ShaderNodeMath', operation=op)
    for i, v in enumerate((a, b, c)):
        if v is not None:
            put(n.inputs[i], v)
    return n.outputs[0]

def xyz(x=0.0, y=0.0, z=0.0):
    n = N('ShaderNodeCombineXYZ')
    for i, v in enumerate((x, y, z)):
        put(n.inputs[i], v)
    return n.outputs[0]

def cube(size):
    n = N('GeometryNodeMeshCube')
    put(n.inputs['Size'], size)
    return n.outputs['Mesh']

def cyl(r, depth, verts=32):
    n = N('GeometryNodeMeshCylinder')
    put(n.inputs['Vertices'], verts)
    put(n.inputs['Radius'], r)
    put(n.inputs['Depth'], depth)
    return n.outputs['Mesh']

def move(geo, t=None, rot=None):
    n = N('GeometryNodeTransform')
    put(n.inputs['Geometry'], geo)
    if t is not None:
        put(n.inputs['Translation'], t)
    if rot is not None:
        e = N('FunctionNodeEulerToRotation')
        put(e.inputs['Euler'], rot)
        links.new(e.outputs['Rotation'], n.inputs['Rotation'])
    return n.outputs['Geometry']

def minus(a, *bs):
    n = N('GeometryNodeMeshBoolean', operation='DIFFERENCE')
    put(n.inputs['Mesh 1'], a)
    for b in bs:
        links.new(b, n.inputs['Mesh 2'])
    return n.outputs['Mesh']

def switch(cond, if_false, if_true, kind='GEOMETRY'):
    n = N('GeometryNodeSwitch', input_type=kind)
    put(n.inputs['Switch'], cond)
    put(n.inputs['False'], if_false)
    put(n.inputs['True'], if_true)
    return n.outputs['Output']

def join(*geos):
    n = N('GeometryNodeJoinGeometry')
    for g in reversed(geos):
        links.new(g, n.inputs['Geometry'])
    return n.outputs['Geometry']

def grid(sx, sy, vx, vy):
    n = N('GeometryNodeMeshGrid')
    for k, v in (('Size X', sx), ('Size Y', sy), ('Vertices X', vx), ('Vertices Y', vy)):
        put(n.inputs[k], v)
    return n.outputs['Mesh']

def instance(points, geo, selection=None):
    n = N('GeometryNodeInstanceOnPoints')
    put(n.inputs['Points'], points)
    put(n.inputs['Instance'], geo)
    if selection is not None:
        put(n.inputs['Selection'], selection)
    r = N('GeometryNodeRealizeInstances')
    links.new(n.outputs['Instances'], r.inputs['Geometry'])
    return r.outputs['Geometry']

# ---------------------------------------------------------------- the brick

X, Y, P = I['Studs X'], I['Studs Y'], I['Height (plates)']
S = M('MINIMUM', I['Slope rows'], M('SUBTRACT', Y, 1))   # keep at least one stud row
W = M('SUBTRACT', M('MULTIPLY', X, PITCH), 2 * GAP)
D = M('SUBTRACT', M('MULTIPLY', Y, PITCH), 2 * GAP)
H = M('MULTIPLY', P, PLATE)
inner_h = M('SUBTRACT', H, TOP)
sloped = M('GREATER_THAN', S, 0.5)

# body: outer box minus the hollow underneath
outer = move(cube(xyz(W, D, H)), xyz(z=M('MULTIPLY', H, 0.5)))
cav_h = M('ADD', inner_h, 1.0)  # pokes 1 mm below the floor for a clean cut
cavity = move(cube(xyz(M('SUBTRACT', W, 2 * WALL), M('SUBTRACT', D, 2 * WALL), cav_h)),
              xyz(z=M('SUBTRACT', M('MULTIPLY', cav_h, 0.5), 1.0)))

# slope: a big box rotated to the slope angle removes everything above the slope plane.
# The plane runs from the top edge of the last stud row down to the lip at the front.
run = M('SUBTRACT', M('MULTIPLY', S, PITCH), GAP)
theta = M('ARCTAN2', M('SUBTRACT', H, I['Slope lip']), run)
sin_t, cos_t = M('SINE', theta), M('COSINE', theta)
y_s = M('SUBTRACT', M('MULTIPLY', S, PITCH), M('MULTIPLY', Y, PITCH / 2))
BIG = 400.0
def cutter(offset):
    # centre = P0 + n * (BIG/2 - offset), n = (0, -sin, cos), P0 = (0, y_s, H)
    k = BIG / 2 - offset
    c = xyz(0.0, M('SUBTRACT', y_s, M('MULTIPLY', sin_t, k)), M('ADD', H, M('MULTIPLY', cos_t, k)))
    return move(cube(xyz(BIG, BIG, BIG)), c, xyz(x=theta))
cut_outer, cut_inner = cutter(0.0), cutter(WALL)
outer = switch(sloped, outer, minus(outer, cut_outer))
cavity = switch(sloped, cavity, minus(cavity, cut_inner))
body = minus(outer, cavity)

# studs on the rows that are not sloped
rows = M('SUBTRACT', Y, S)
# the logo: text -> filled outline -> raised LOGO_H, centred on the stud top, reading from the front
txt = N('GeometryNodeStringToCurves', align_x='CENTER', align_y='MIDDLE')
put(txt.inputs['String'], I['Logo text'])
put(txt.inputs['Size'], LOGO_SIZE)
realized = N('GeometryNodeRealizeInstances')
links.new(txt.outputs['Curve Instances'], realized.inputs['Geometry'])
res = N('GeometryNodeSetSplineResolution')
links.new(realized.outputs['Geometry'], res.inputs['Geometry'])
put(res.inputs['Resolution'], 2)  # keeps the letters light: two points per curve segment
fill = N('GeometryNodeFillCurve', mode='TRIANGLES')
links.new(res.outputs['Geometry'], fill.inputs['Curve'])
ext = N('GeometryNodeExtrudeMesh', mode='FACES')
links.new(fill.outputs['Mesh'], ext.inputs['Mesh'])
links.new(xyz(z=1.0), ext.inputs['Offset'])  # must be linked: unlinked, it falls back to the face normal
put(ext.inputs['Offset Scale'], LOGO_H)
logo = move(ext.outputs['Mesh'], xyz(z=STUD_H / 2))
stud = switch(I['Logo on studs'], cyl(STUD_R, STUD_H, 32), join(cyl(STUD_R, STUD_H, 32), logo))
studs = instance(
    move(grid(M('MULTIPLY', M('SUBTRACT', X, 1), PITCH), M('MULTIPLY', M('SUBTRACT', rows, 1), PITCH), X, rows),
         xyz(0.0, M('MULTIPLY', S, PITCH / 2), M('ADD', H, STUD_H / 2))),
    stud, I['Studs on top'])

# underside: tubes between studs on 2-wide parts, pins on 1-wide parts, nothing on 1x1
ux, uy = M('MAXIMUM', M('SUBTRACT', X, 1), 1), M('MAXIMUM', M('SUBTRACT', Y, 1), 1)
tube = minus(cyl(TUBE_OUT, inner_h, 32), cyl(TUBE_IN, M('ADD', inner_h, 2.0), 32))
pin = cyl(PIN_R, inner_h, 24)
wide = M('GREATER_THAN', M('MINIMUM', X, Y), 1.5)
under = instance(
    move(grid(M('MULTIPLY', M('SUBTRACT', ux, 1), PITCH), M('MULTIPLY', M('SUBTRACT', uy, 1), PITCH), ux, uy),
         xyz(z=M('MULTIPLY', inner_h, 0.5))),
    switch(wide, pin, tube), M('GREATER_THAN', M('ADD', X, Y), 2.5))
under = switch(sloped, under, minus(under, cut_inner))

part = join(body, studs, under)
mat_n = N('GeometryNodeSetMaterial')
links.new(part, mat_n.inputs['Geometry'])
links.new(I['Material'], mat_n.inputs['Material'])
smooth = N('GeometryNodeSetShadeSmooth', domain='FACE')
links.new(mat_n.outputs['Geometry'], smooth.inputs['Geometry'])
put(smooth.inputs['Shade Smooth'], True)
sharp = N('GeometryNodeSetShadeSmooth', domain='EDGE')
links.new(smooth.outputs['Geometry'], sharp.inputs['Geometry'])
put(sharp.inputs['Selection'], M('GREATER_THAN', N('GeometryNodeInputMeshEdgeAngle').outputs['Unsigned Angle'], math.radians(30)))
put(sharp.inputs['Shade Smooth'], False)
links.new(sharp.outputs['Geometry'], go.inputs['Geometry'])

# tidy the node editor a little: lay nodes out left to right in creation order
for i, n in enumerate(nodes):
    n.location = ((i % 12) * 220, -(i // 12) * 260)
gi.location, go.location = (-300, 0), (12 * 220, 0)

# ---------------------------------------------------------------- materials

def lin(c):
    return c / 12.92 if c <= 0.04045 else ((c + 0.055) / 1.055) ** 2.4

def mat(name, hexcol):
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    h = hexcol.lstrip('#')
    rgb = [lin(int(h[i:i + 2], 16) / 255) for i in (0, 2, 4)]
    b = m.node_tree.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value = (*rgb, 1)
    b.inputs["Roughness"].default_value = 0.28
    m.diffuse_color = (*rgb, 1)
    return m

COLORS = {k: mat(k, v) for k, v in {
    "white": "#f2f0ea", "grey": "#a4adb8", "dark": "#3b4150", "red": "#d94a5a", "orange": "#ff7a3d",
    "yellow": "#f6c945", "green": "#5f9e6a", "teal": "#23a99c", "blue": "#3f6ad8", "tan": "#d8bf91",
}.items()}

# ---------------------------------------------------------------- catalog

def part(name, x, y, plates, studs=True, slope=0, color="grey"):
    me = bpy.data.meshes.new(name)
    o = bpy.data.objects.new(name, me)
    scene.collection.objects.link(o)
    md = o.modifiers.new("Brick", 'NODES')
    md.node_group = ng
    vals = {"Studs X": x, "Studs Y": y, "Height (plates)": plates, "Studs on top": studs,
            "Slope rows": slope, "Material": COLORS[color]}
    for item in ng.interface.items_tree:
        if item.item_type == 'SOCKET' and item.in_out == 'INPUT' and item.name in vals:
            md[item.identifier] = vals[item.name]
    o.data.materials.append(COLORS[color])
    return o

CATALOG = []
def add(group, specs, plates, studs=True, color="grey", slope=None):
    for x, y, *rest in specs:
        kw = {}
        if slope is not None:
            kw['slope'] = rest[0] if rest else slope
        name = f"{group}_{x}x{y}"
        CATALOG.append(part(name, x, y, plates, studs, color=color, **kw))

add("brick", [(1, 1), (1, 2), (1, 3), (1, 4), (1, 6), (1, 8), (2, 2), (2, 3), (2, 4), (2, 6), (2, 8)], 3, color="red")
add("plate", [(1, 1), (1, 2), (1, 3), (1, 4), (1, 6), (1, 8), (2, 2), (2, 3), (2, 4), (2, 6), (2, 8),
              (4, 4), (4, 6), (4, 8), (6, 6), (6, 8), (8, 8)], 1, color="blue")
add("tile", [(1, 1), (1, 2), (1, 4), (2, 2), (2, 4)], 1, studs=False, color="tan")
add("slope", [(1, 2, 1), (2, 2, 1), (4, 2, 1), (1, 3, 2), (2, 3, 2), (2, 4, 2)], 3, color="orange", slope=1)
add("brick_tall", [(1, 2), (2, 2)], 15, color="teal")  # 5 bricks: pillars and door frames

# lay the catalog out on the ground in rows by group
x_at, row_y, last = 0.0, 0.0, None
for o in CATALOG:
    group = o.name.rsplit('_', 1)[0]
    md = o.modifiers["Brick"]
    w = 8 * [md[i.identifier] for i in ng.interface.items_tree if getattr(i, 'name', '') == "Studs X"][0]
    d = 8 * [md[i.identifier] for i in ng.interface.items_tree if getattr(i, 'name', '') == "Studs Y"][0]
    if last is not None and (group != last or x_at + w > 300):
        x_at, row_y = 0.0, row_y + (70 if group == last else 90)
    o.location = (x_at + w / 2, row_y, 0)
    x_at += w + 8
    last = group

bpy.ops.wm.save_as_mainfile(filepath=os.path.join(HERE, "bricks.blend"))

# ---------------------------------------------------------------- export

for o in CATALOG:
    keep = o.location.copy()
    o.location = (0, 0, 0)
    bpy.context.view_layer.update()
    bpy.ops.object.select_all(action='DESELECT')
    o.select_set(True)
    bpy.context.view_layer.objects.active = o
    bpy.ops.export_scene.gltf(filepath=os.path.join(GLB, f"{o.name}.glb"), export_format='GLB',
                              use_selection=True, export_apply=True, export_yup=True)
    bpy.ops.wm.obj_export(filepath=os.path.join(OBJ, f"{o.name}.obj"), export_selected_objects=True,
                          apply_modifiers=True, global_scale=0.001, forward_axis='NEGATIVE_Z', up_axis='Y',
                          export_materials=False, export_uv=False)
    logo_id = next(i.identifier for i in ng.interface.items_tree if getattr(i, 'name', '') == "Logo on studs")
    o.modifiers["Brick"][logo_id] = False
    o.data.update()
    bpy.context.view_layer.update()
    bpy.ops.wm.obj_export(filepath=os.path.join(OBJ_LOD, f"{o.name}.obj"), export_selected_objects=True,
                          apply_modifiers=True, global_scale=0.001, forward_axis='NEGATIVE_Z', up_axis='Y',
                          export_materials=False, export_uv=False)
    o.modifiers["Brick"][logo_id] = True
    o.data.update()
    o.location = keep
bpy.context.view_layer.update()

# report triangle counts so heavy parts stand out
dg = bpy.context.evaluated_depsgraph_get()
for o in CATALOG:
    me = o.evaluated_get(dg).to_mesh()
    me.calc_loop_triangles()
    print(f"PART {o.name:16s} {len(me.loop_triangles):6d} tris")
    o.evaluated_get(dg).to_mesh_clear()

if os.environ.get("BRICK_NO_RENDER"):
    raise SystemExit

# ---------------------------------------------------------------- catalog render

scene.render.engine = 'CYCLES'
scene.cycles.device = 'CPU'
scene.cycles.samples = int(os.environ.get("BRICK_SAMPLES", "48"))
scene.cycles.use_denoising = True
scene.render.resolution_x, scene.render.resolution_y = 1600, 1400
world = bpy.data.worlds.new("sky")
scene.world = world
world.use_nodes = True
world.node_tree.nodes['Background'].inputs[0].default_value = (0.8, 0.85, 0.95, 1)
world.node_tree.nodes['Background'].inputs[1].default_value = 0.7
sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", 'SUN'))
sun.data.energy, sun.data.angle = 3.2, math.radians(8)
sun.rotation_euler = (math.radians(50), 0, math.radians(25))
scene.collection.objects.link(sun)
floor = bpy.data.objects.new("floor", bpy.data.meshes.new("floor"))
floor.data.from_pydata([(-200, -200, 0), (600, -200, 0), (600, 600, 0), (-200, 600, 0)], [], [(0, 1, 2, 3)])
floor.data.materials.append(mat("floor", "#e9ecf2"))
scene.collection.objects.link(floor)

from mathutils import Vector
cam = bpy.data.objects.new("camera", bpy.data.cameras.new("camera"))
scene.collection.objects.link(cam)
scene.camera = cam
cam.data.clip_start, cam.data.clip_end = 1, 5000
lo = Vector((min(o.location.x for o in CATALOG) - 25, min(o.location.y for o in CATALOG) - 25, 0))
hi = Vector((max(o.location.x for o in CATALOG) + 40, max(o.location.y for o in CATALOG) + 25, 0))
target = (lo + hi) / 2
view = Vector((0.25, -0.75, 1.0)).normalized()
cam.location = target + view * 800
cam.rotation_euler = (-view).to_track_quat('-Z', 'Y').to_euler()
cam.data.type = 'ORTHO'
cam.data.ortho_scale = max(hi.x - lo.x, (hi.y - lo.y) * 1.2) * 1.05
scene.render.filepath = os.path.join(RENDERS, "catalog.png")
bpy.ops.render.render(write_still=True)

# underside check: a few parts seen from below (floor hidden)
floor.hide_render = True
picks = [bpy.data.objects[n] for n in ("brick_2x4", "brick_1x4", "plate_2x2", "slope_2x3", "slope_1x2", "brick_1x1")]
for i, o in enumerate(picks):
    o.location = (300 + (i % 3) * 45, -140 + (i // 3) * 40, 0)
    o.rotation_euler = (0, 0, 0)
c = Vector((345, -120, 0))
cam.location = c + Vector((30, -120, -150))
cam.rotation_euler = (c - cam.location).to_track_quat('-Z', 'Y').to_euler()
cam.data.type, cam.data.lens = 'PERSP', 50
scene.render.resolution_x, scene.render.resolution_y = 1400, 900
scene.render.filepath = os.path.join(RENDERS, "underside.png")
bpy.ops.render.render(write_still=True)

# stud logo close-up
cam.data.type, cam.data.lens = 'PERSP', 60
logo_part = bpy.data.objects["brick_2x2"]
logo_part.location = (500, 0, 0)
c = Vector((500, 0, 10.5))
cam.location = c + Vector((10, -38, 30))
cam.rotation_euler = (c - cam.location).to_track_quat('-Z', 'Y').to_euler()
scene.render.resolution_x, scene.render.resolution_y = 1400, 1000
scene.render.filepath = os.path.join(RENDERS, "stud_logo.png")
bpy.ops.render.render(write_still=True)
