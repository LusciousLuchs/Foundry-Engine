# Figure concepts

Three original figure designs for the brick sandbox, modelled in Blender at real brick scale.

| Figure | Height | Stands on | Joints |
|---|---|---|---|
| A · Jointed (recommended) | 5.2 bricks (49.6 mm) | 2 studs, one per foot | 13 |
| B · Chunky | 4.3 bricks (41.6 mm) | 2×2 studs | 3 |
| C · Slim | 5.9 bricks (56.3 mm) | 2 studs, one per foot | 13 |

## Files

- `figures.blend`: open in Blender. Each part's origin sits on its joint, so you pose a figure by selecting a part and rotating it.
- `export/A_jointed.glb`, `export/B_chunky.glb`, `export/C_slim.glb`: one figure each, centred on the origin.
- `export/lineup.glb`: all three on a baseplate, with a 6-brick ruler and a 2×4 brick for scale.
- `renders/`: Cycles preview renders.
- `viewer/`: a 3D comparison page. It loads `lineup.json`, a JSON glTF copy of the lineup, because the artifact host does not serve `.glb`. Serve the folder over HTTP to view it locally.
- `build_figures.py`: rebuilds all of the above with `blender -b -P art/figures/build_figures.py`.

## Conventions

- Units: 1 Blender unit = 1 mm. The `.glb` files are in millimetres with Y up, so scale by 0.001 for a metres-based scene.
- Brick standard: 8 mm stud pitch, 9.6 mm brick, 3.2 mm plate, 4.8 × 1.7 mm studs, 0.1 mm side clearance.
- Feet have a 4.9 mm stud recess underneath. Fists have a 3.3 mm grip socket that takes 3.2 mm bars.

## Keeping clear of the classic minifigure

- Rounded-square heads with no top stud.
- Visible ball joints.
- A two-piece V-shaped torso with a separate pelvis.
- Closed fists with a socket and a wrapped thumb, not open C-hands.
- Separate feet.
- Varied skin tones.

The models were built from scratch, never from a minifigure reference, and this folder's git history keeps a dated record of the design.

This is general information, not legal advice. Have an IP lawyer review the final design before release.
