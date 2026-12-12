# Notes for Claude

## 3D models

Make 3D models (characters, bricks, props, scenes) in Blender, not as hand-written mesh code in the engine or a web page.

- Drive Blender headless with a build script: `blender -b -P <script>.py`.
- Keep the `.blend` file and the script next to each other under `art/`.
- Export `.glb` files for the engine and for viewers.
- If Blender is missing, install the current LTS from download.blender.org and check its SHA-256 before using it.

See `art/figures/build_figures.py` for the pattern.
