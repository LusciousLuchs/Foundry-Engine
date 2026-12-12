# Usage: blender -b -P tools/blender_preview_fscene.py -- scenes/brick_kit.fscene out.png
# Blender preview of a Foundry .fscene: places each mesh with Foundry's transform order
# (scale, rotate X, Y, Z, translate; Y up) and renders from the scene's camera.
import bpy, sys, os, math
from mathutils import Matrix, Vector, Euler
path = sys.argv[sys.argv.index('--') + 1]; out = sys.argv[sys.argv.index('--') + 2]
base = os.path.dirname(os.path.abspath(path))
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
F2B = Matrix(((1,0,0,0),(0,0,-1,0),(0,1,0,0),(0,0,0,1)))   # Foundry (x,y,z) -> Blender (x,-z,y)
def kv(tokens): return dict(t.split('=',1) for t in tokens if '=' in t)
def vec(s): return [float(v) for v in s.split(',')]
cam_info = None
for line in open(path):
    t = line.split()
    if not t or t[0].startswith('#'): continue
    if t[0] == 'camera': cam_info = kv(t[1:])
    if t[0] != 'mesh': continue
    a = kv(t[2:])
    bpy.ops.wm.obj_import(filepath=os.path.join(base, a['file']), forward_axis='NEGATIVE_Z', up_axis='Y')
    o = bpy.context.selected_objects[0]
    # undo the importer's axis change so the mesh is in raw Foundry coordinates, then apply F2B * T * R * S
    o.data.transform(F2B.inverted() @ o.matrix_world); o.matrix_world = Matrix.Identity(4)
    s = vec(a['scale']); r = [math.radians(v) for v in vec(a['rot'])]; p = vec(a['pos'])
    R = Matrix.Rotation(r[2],4,'Z') @ Matrix.Rotation(r[1],4,'Y') @ Matrix.Rotation(r[0],4,'X')
    o.matrix_world = F2B @ Matrix.Translation(p) @ R @ Matrix.Diagonal((*s, 1))
    m = bpy.data.materials.new(t[1]); m.use_nodes = True
    c = [((v/255+0.055)/1.055)**2.4 for v in vec(a['color'])]
    m.node_tree.nodes['Principled BSDF'].inputs['Base Color'].default_value = (*c, 1)
    m.node_tree.nodes['Principled BSDF'].inputs['Roughness'].default_value = 0.3
    o.data.materials.clear(); o.data.materials.append(m)
    for poly in o.data.polygons: poly.use_smooth = False
sc.render.engine = 'CYCLES'; sc.cycles.samples = 32; sc.cycles.use_denoising = True
sc.render.resolution_x, sc.render.resolution_y = 1400, 1000
w = bpy.data.worlds.new('w'); sc.world = w; w.use_nodes = True
w.node_tree.nodes['Background'].inputs[0].default_value = (0.1, 0.12, 0.18, 1)
sun = bpy.data.objects.new('sun', bpy.data.lights.new('sun', 'SUN')); sun.data.energy = 3.5; sc.collection.objects.link(sun)
sun.rotation_euler = Vector((0.6, -0.45, 0.8)).to_track_quat('Z', 'Y').to_euler()
cam = bpy.data.objects.new('cam', bpy.data.cameras.new('cam')); sc.collection.objects.link(cam); sc.camera = cam
pos = F2B @ Vector(vec(cam_info['pos'])); tgt = F2B @ Vector(vec(cam_info['target']))
cam.location = pos; cam.rotation_euler = (tgt - pos).to_track_quat('-Z', 'Y').to_euler()
cam.data.sensor_fit = 'VERTICAL'; cam.data.angle = math.radians(float(cam_info['fov'])); cam.data.clip_start = 0.01
sc.render.filepath = out; bpy.ops.render.render(write_still=True)
