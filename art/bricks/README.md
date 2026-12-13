# Brick kit

One stretchable brick, made in Blender with Geometry Nodes, plus a catalog of common parts exported from it.

## The stretchable brick

Open `bricks.blend` and select any part. In the Modifier panel, the **Brick** modifier has these inputs:

| Input | What it does |
|---|---|
| Studs X, Studs Y | Footprint in studs, 1 to 48 each |
| Height (plates) | 1 = plate, 3 = brick, 6 = double brick, 15 = 5-brick pillar |
| Studs on top | Off makes a smooth tile |
| Logo on studs | Raised lettering on every stud, 0.12 mm high, readable from the front |
| Logo text | The lettering, "OAB" by default |
| Slope rows | How many front rows (-Y) slope down instead of carrying studs |
| Slope lip | Height in mm of the small vertical face at the bottom of the slope (1.7 mm gives 45° on one row) |
| Material | Colour |

Change a number and the whole part rebuilds: body, studs, and the hollow underside. You can also put the modifier on any new object to make a part that isn't in the catalog.

## Standard dimensions

| | |
|---|---|
| Stud pitch | 8.0 mm |
| Width | 8 mm × studs − 0.2 mm (0.1 mm clearance per side) |
| Plate / brick height | 3.2 mm / 9.6 mm |
| Studs | 4.8 mm diameter, 1.7 mm high, plus the 0.12 mm OAB logo |
| Walls / top | 1.2 mm / 1.0 mm |
| Underside | 6.51 / 4.8 mm tubes on parts 2+ studs wide, 3.2 mm pins on 1-wide parts, nothing on 1×1 |

## Catalog (41 parts)

- Bricks: 1×1, 1×2, 1×3, 1×4, 1×6, 1×8, 2×2, 2×3, 2×4, 2×6, 2×8
- Plates: those sizes, plus 4×4, 4×6, 4×8, 6×6, 6×8, 8×8
- Tiles: 1×1, 1×2, 1×4, 2×2, 2×4
- Slopes: 1×2, 2×2, 4×2 (one sloped row, 45°), and 1×3, 2×3, 2×4 (two sloped rows, about 26°)
- Tall bricks (5 bricks high): 1×2, 2×2

Names are `<kind>_<X>x<Y>`. X runs across the part. Y runs front to back, and slopes face the front.

## Files

- `bricks.blend`: the Brick node group and the catalog.
- `export/obj/*.obj`: metres, Y up, footprint centred, sitting on y = 0. These load in Foundry today with the scene `mesh` entity. See `scenes/brick_kit.fscene`, which uses a scale of 20 so the bricks read at room scale.
- `export/obj_lod/*.obj`: the same parts without stud logos. Logos add about 385 triangles per stud (a 2×4 brick goes from about 1,800 to 4,900), so use these for distant bricks or large builds.
- `export/glb/*.glb`: millimetres, Y up, for viewers and future glTF loading.
- `renders/`: catalog, underside and stud-logo previews.
- `build_bricks.py`: rebuilds everything with `blender -b -P art/bricks/build_bricks.py`.

`tests/brick_tests.cpp` loads every `.obj` in both sets with Foundry's loader and checks it against the dimensions above. To preview any Foundry scene file without a GPU, run `blender -b -P tools/blender_preview_fscene.py -- scene.fscene out.png`.
