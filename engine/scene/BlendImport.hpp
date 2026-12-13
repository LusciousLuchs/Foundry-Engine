#pragma once
// Importing Blender files (.blend). Like Unity, Foundry does not parse .blend itself: it runs Blender in the background
// to export glTF, caches the result next to the source, and loads that. The cached file is rebuilt only when the
// .blend (or the export settings) change, so after the first import loading costs the same as a .glb.
//
//   std::string glb, err;
//   if (scene::importBlend("art/bricks/bricks.blend#brick_2x4", glb, err)) loadGltf(glb, model, err);
//
// Every loader already does this for you: LoadModel("x.blend"), scene files (`model file=x.blend#Part`), the editor's
// asset list, loadGltf and loadMeshFile all accept .blend paths.
//
// Path syntax: `file.blend` exports every visible object; `file.blend#Name` exports one object and its children (or a
// collection called Name), moved so the object's origin is the model origin. Modifiers (including Geometry Nodes) are
// applied; armatures, skins and actions export as glTF skins/animations. Units are Blender's, as with Blender's own
// glTF export (a scene modelled in millimetres gives a model in millimetres).
//
// Blender is found through FOUNDRY_BLENDER (path to the executable), then PATH, then the usual install folders
// (C:\Program Files\Blender Foundation\Blender x.y, Steam). Blender 4.2 LTS or newer.
// Cache: <folder of the .blend>/.foundry_import/<name>[#Part].glb, plus a .log with Blender's output on failure.
#include <string>

namespace foundry::scene {

struct BlendImportOptions {
    std::string blender;          // executable; empty = findBlender()
    bool force = false;           // re-export even if the cache is fresh
    int timeoutSeconds = 600;
};

// True if `path` names a .blend file (optionally with a #Part suffix).
bool isBlendPath(const std::string& path);
// Resolves a .blend path to an up-to-date cached .glb (exporting if needed). Paths that are not .blend are returned as-is.
bool importBlend(const std::string& path, std::string& glbPath, std::string& error, const BlendImportOptions& opt = {});
// Locates a Blender executable, or returns an empty string.
std::string findBlender();

} // namespace foundry::scene
