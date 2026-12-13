# Rebuilds tests/data/skinned.blend (used by tests/blend_tests.cpp):
#   blender -b --factory-startup -P tests/data/make_skinned_blend.py -- tests/data/skinned.blend
# A 2-bone armature skinning a 4 m tall box column, with a "bend" action (1 s) that rotates the upper bone 90 degrees,
# plus a hidden helper object that a whole-file import must skip.
import bpy, sys, math

out = sys.argv[sys.argv.index("--") + 1]
bpy.ops.wm.read_factory_settings(use_empty=True)

bpy.ops.mesh.primitive_cube_add(size=1, location=(0, 0, 2))
col = bpy.context.object
col.name = "Column"
col.scale = (0.5, 0.5, 4.0)
bpy.ops.object.transform_apply(scale=True)
bpy.ops.object.mode_set(mode='EDIT')
bpy.ops.mesh.select_all(action='SELECT')
bpy.ops.mesh.subdivide(number_cuts=7)
bpy.ops.object.mode_set(mode='OBJECT')

bpy.ops.object.armature_add(location=(0, 0, 0))
arm = bpy.context.object
arm.name = "Rig"
bpy.ops.object.mode_set(mode='EDIT')
b0 = arm.data.edit_bones[0]
b0.name = "lower"; b0.head = (0, 0, 0); b0.tail = (0, 0, 2)
b1 = arm.data.edit_bones.new("upper")
b1.head = (0, 0, 2); b1.tail = (0, 0, 4); b1.parent = b0; b1.use_connect = True
bpy.ops.object.mode_set(mode='OBJECT')

col.select_set(True); arm.select_set(True)
bpy.context.view_layer.objects.active = arm
bpy.ops.object.parent_set(type='ARMATURE_AUTO')

act = bpy.data.actions.new("bend")
arm.animation_data_create(); arm.animation_data.action = act
pb = arm.pose.bones["upper"]
pb.rotation_mode = 'XYZ'
for frame, angle in ((1, 0.0), (25, math.radians(90))):
    pb.rotation_euler = (angle, 0, 0)
    pb.keyframe_insert("rotation_euler", frame=frame)
bpy.context.scene.frame_start, bpy.context.scene.frame_end = 1, 25
bpy.context.scene.render.fps = 24

bpy.ops.mesh.primitive_ico_sphere_add(location=(5, 0, 0))
helper = bpy.context.object
helper.name = "HiddenHelper"
helper.hide_set(True); helper.hide_render = True

bpy.ops.wm.save_as_mainfile(filepath=out, compress=True)
