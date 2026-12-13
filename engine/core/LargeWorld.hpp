#pragma once
// Large worlds: positions are doubles (physics::DV3) everywhere in simulation; the GPU only ever sees positions relative
// to a render origin near the camera, so float precision is spent where the player looks.
//
//   RenderOrigin ro;                 // follows the camera
//   ro.update(cameraWorldPos);       // once per frame, before building matrices
//   Camera3D cam{ro.toLocal(cameraWorldPos), ro.toLocal(target), ...};
//   ro.model(bodyPos, bodyRot, {1, 1, 1}, m16);   // column-major model matrix for drawMeshInstanced
//
// A float has 24 bits of mantissa: at 16 km from (0,0,0) its step is ~2 mm, so geometry and camera would visibly
// jitter. Relative to the camera, positions within a few km keep sub-0.1 mm steps.
#include "physics/Physics.hpp"   // DV3, V3, Quat
#include <cmath>

namespace foundry {

struct RenderOrigin {
    physics::DV3 origin;
    // 0: the origin is exactly the camera every frame (most precise). > 0: the origin snaps to a grid of this size and
    // only moves when the camera crosses a cell (handy when cached GPU data stores origin-relative positions).
    double rebaseGrid = 0;

    // Returns true when the origin moved.
    bool update(physics::DV3 camera) {
        physics::DV3 o = camera;
        if (rebaseGrid > 0)
            o = {std::floor(camera.x / rebaseGrid + 0.5) * rebaseGrid, std::floor(camera.y / rebaseGrid + 0.5) * rebaseGrid,
                 std::floor(camera.z / rebaseGrid + 0.5) * rebaseGrid};
        const bool moved = o.x != origin.x || o.y != origin.y || o.z != origin.z;
        origin = o;
        return moved;
    }
    physics::V3 toLocal(physics::DV3 p) const { return {float(p.x - origin.x), float(p.y - origin.y), float(p.z - origin.z)}; }
    physics::DV3 toWorld(physics::V3 p) const { return {origin.x + p.x, origin.y + p.y, origin.z + p.z}; }

    // Column-major 4x4 (raylib MatrixToFloatV layout): scale, then rotate, then translate (relative to the origin).
    void model(physics::DV3 pos, physics::Quat rot, physics::V3 scale, float out[16]) const {
        const physics::V3 x = rot.rotate({scale.x, 0, 0}), y = rot.rotate({0, scale.y, 0}), z = rot.rotate({0, 0, scale.z});
        const physics::V3 t = toLocal(pos);
        out[0] = x.x; out[1] = x.y; out[2] = x.z; out[3] = 0;
        out[4] = y.x; out[5] = y.y; out[6] = y.z; out[7] = 0;
        out[8] = z.x; out[9] = z.y; out[10] = z.z; out[11] = 0;
        out[12] = t.x; out[13] = t.y; out[14] = t.z; out[15] = 1;
    }
};

} // namespace foundry
