#pragma once
// Poses, glTF animation playback and skinning on the CPU. Pure C++, no graphics; safe to run on job threads (each pose
// is independent).
//
//   GltfModel m; loadGltf("figure.glb", m, err);
//   Pose pose = restPose(m);
//   int walk = findAnimation(m, "walk");
//   sampleAnimation(m, walk, t, pose);            // or pose.local[n] edits for procedural posing
//   computeWorld(m, pose);                        // pose.world: 16 floats per node, model space
//   skinMatrices(m, skin, pose, palette);         // per-joint matrices for skinned primitives
//   skinPrimitive(prim, palette.data(), pos, nrm);
//
// Rigid hierarchies (a figure built from separate parts, each on its own node) need no skin: draw each node's mesh with
// pose.world. Skinned primitives are drawn in model space with the palette applied (glTF ignores the mesh node's own
// transform for skinned meshes).
#include "scene/Gltf.hpp"
#include <string_view>
#include <vector>

namespace foundry::scene {

struct NodeTrs { float t[3] = {0, 0, 0}, r[4] = {0, 0, 0, 1}, s[3] = {1, 1, 1}; };   // r: quaternion x y z w

struct Pose {
    std::vector<NodeTrs> local;   // per node, relative to its parent
    std::vector<float> world;     // 16 per node, column-major, model space (filled by computeWorld)
    const float* worldOf(int node) const { return world.data() + size_t(node) * 16; }
};

Pose restPose(const GltfModel& m);                      // the file's node transforms, world computed
void resetPose(const GltfModel& m, Pose& p);            // back to rest (local only)
// Sample animation `anim` at `time` seconds into the pose's local transforms. Channels only touch the nodes they target.
// weight < 1 blends from the pose's current values toward the sample (translation/scale lerp, rotation nlerp-slerp),
// so layering is: reset or sample a base, then sample others with weights. loop wraps time by the duration.
void sampleAnimation(const GltfModel& m, int anim, float time, Pose& p, float weight = 1.0f, bool loop = true);
void blendPoses(const Pose& a, const Pose& b, float t, Pose& out);   // local transforms only
// World matrices from local transforms. `root` (16 floats, optional) is applied above every root node.
void computeWorld(const GltfModel& m, Pose& p, const float* root = nullptr);

int findNode(const GltfModel& m, std::string_view name);         // exact name, or -1
int findAnimation(const GltfModel& m, std::string_view name);    // exact name, or -1

// Skinning palette: world(joint) * inverseBind(joint), 16 floats per joint.
void skinMatrices(const GltfModel& m, int skin, const Pose& p, std::vector<float>& out);
// Skin one primitive into model space. outPos/outNrm hold 3 floats per vertex (outNrm may be null; normals are
// renormalised). Vertices without joint data are copied unchanged.
void skinPrimitive(const GltfPrimitive& prim, const float* palette, float* outPos, float* outNrm);

// Small math helpers shared with the renderers.
void trsMatrix(const NodeTrs& x, float out[16]);
void mulMat4(const float* a, const float* b, float* out);        // out = a * b (column-major)
void quatSlerp(const float* a, const float* b, float t, float* out);
// Affine matrix (no shear) -> translation, rotation (x y z w), scale.
void decomposeMatrix(const float* m, float* t, float* q, float* s);

} // namespace foundry::scene
