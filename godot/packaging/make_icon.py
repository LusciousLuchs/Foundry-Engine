# Renders the game icon from the Corsair model (Blender, Cycles, transparent background), then packs it into
# project/icon.png (window icon) and packaging/flightdeck.ico (installer, shortcuts).
#   blender -b blender/models/f4u.blend --factory-startup -P packaging/make_icon.py
import bpy, math, os, subprocess
from mathutils import Vector

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(here)
png = os.path.join(here, "icon_render.png")

sc = bpy.context.scene
objs = [o for o in sc.objects if o.type == 'MESH' and o.name not in ("PropDisc",)]
for o in sc.objects:
    if o.name in ("PropDisc", "Store"): o.hide_render = True
lo = Vector((1e9,) * 3); hi = Vector((-1e9,) * 3)
for o in objs:
    for c in o.bound_box:
        w = o.matrix_world @ Vector(c); lo = Vector(map(min, lo, w)); hi = Vector(map(max, hi, w))
ctr = (lo + hi) / 2; size = (hi - lo).length
cam = bpy.data.objects.new("cam", bpy.data.cameras.new("cam")); sc.collection.objects.link(cam); sc.camera = cam
cam.data.lens = 55
d = Vector((0.55, 1.0, 0.75)).normalized()        # from ahead, above and to the right: the gull wing reads well
cam.location = ctr + d * size * 1.05
cam.rotation_euler = (-d).to_track_quat('-Z', 'Y').to_euler()
sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", 'SUN')); sc.collection.objects.link(sun)
sun.rotation_euler = (math.radians(35), math.radians(10), math.radians(40)); sun.data.energy = 4.5
w = bpy.data.worlds.new("w"); sc.world = w; w.use_nodes = True
w.node_tree.nodes["Background"].inputs[0].default_value = (0.6, 0.7, 0.85, 1); w.node_tree.nodes["Background"].inputs[1].default_value = 0.9
sc.render.engine = 'CYCLES'; sc.cycles.samples = 48; sc.cycles.device = 'CPU'
sc.render.film_transparent = True
sc.render.resolution_x = sc.render.resolution_y = 512
sc.render.filepath = png
sc.view_settings.view_transform = 'Standard'
bpy.ops.render.render(write_still=True)

# square badge: a navy-blue disc behind the aircraft, then the .ico sizes
subprocess.run(["python3", "-c", f"""
from PIL import Image, ImageDraw
src = Image.open({png!r}).convert('RGBA')
bbox = src.getbbox(); src = src.crop(bbox)
S = 512; out = Image.new('RGBA', (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(out)
d.ellipse((8, 8, S - 8, S - 8), fill=(24, 44, 78, 255), outline=(230, 200, 90, 255), width=14)
k = 0.86 * S / max(src.size); src = src.resize((int(src.size[0] * k), int(src.size[1] * k)), Image.LANCZOS)
out.alpha_composite(src, ((S - src.size[0]) // 2, (S - src.size[1]) // 2))
out.save({os.path.join(root, 'project', 'icon.png')!r})
out.save({os.path.join(here, 'flightdeck.ico')!r}, sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)])
"""], check=True)
os.remove(png)
