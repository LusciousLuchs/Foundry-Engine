// raylib-style models on Foundry: glTF hierarchy, materials, textures, skins and animation (scene/Animation does the
// math), plus .obj files and LoadModelFromMesh.
#include "compat/raylib.hpp"
#include "compat/internal.hpp"
#include "scene/Animation.hpp"
#include "scene/BlendImport.hpp"
#include "scene/Gltf.hpp"
#include "scene/Obj.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#ifdef LoadImage
#undef LoadImage   // windows.h (via the renderer) maps it to LoadImageA
#endif

namespace foundry::compat {
using scene::GltfModel;
using scene::GltfPrimitive;

namespace {

struct MeshInfo {
    int node = -1;                     // node whose world matrix places the mesh (-1: model space)
    int skin = -1;                     // skinned: vertices are rewritten from `prim` on pose changes
    const GltfPrimitive* prim = nullptr;
    unsigned texture = 0;              // base-colour texture (own UVs), 0 = none
    Vector3 lo{0, 0, 0}, hi{0, 0, 0};  // mesh-local bounds (skinned: of the bind pose)
};

struct ModelData {
    std::shared_ptr<GltfModel> gltf;   // null for .obj / LoadModelFromMesh
    scene::Pose pose;
    bool dirty = true;                 // world matrices / skins need recomputing
    std::vector<MeshInfo> info;        // per Model::meshes entry
    std::vector<Texture2D> textures;
    std::vector<std::string> names;
    std::vector<float> palette, skinPos, skinNrm;
};

struct AnimData { std::shared_ptr<GltfModel> gltf; int index = -1; };

ModelData* data(const Model& m) { return static_cast<ModelData*>(m.internal); }

template <class T> T* allocArray(size_t n) { return static_cast<T*>(std::calloc(n ? n : 1, sizeof(T))); }

Transform toTransform(const scene::NodeTrs& x) {
    return {{x.t[0], x.t[1], x.t[2]}, {x.r[0], x.r[1], x.r[2], x.r[3]}, {x.s[0], x.s[1], x.s[2]}};
}
Transform worldTransform(const float* w) {
    float t[3], q[4], s[3];
    scene::decomposeMatrix(w, t, q, s);
    return {{t[0], t[1], t[2]}, {q[0], q[1], q[2], q[3]}, {s[0], s[1], s[2]}};
}

void fillBones(const GltfModel& g, BoneInfo* bones) {
    for (size_t i = 0; i < g.nodes.size(); ++i) {
        std::strncpy(bones[i].name, g.nodes[i].name.c_str(), sizeof bones[i].name - 1);
        bones[i].parent = g.nodes[i].parent;
    }
}

// Skin every skinned mesh from the current pose and refresh its GPU copy.
void refresh(Model& m) {
    ModelData* d = data(m);
    if (!d || !d->gltf || !d->dirty) return;
    const GltfModel& g = *d->gltf;
    scene::computeWorld(g, d->pose);
    int lastSkin = -1;
    for (int i = 0; i < m.meshCount; ++i) {
        const MeshInfo& mi = d->info[size_t(i)];
        if (mi.skin < 0 || !mi.prim) continue;
        if (mi.skin != lastSkin) { scene::skinMatrices(g, mi.skin, d->pose, d->palette); lastSkin = mi.skin; }
        const GltfPrimitive& p = *mi.prim;
        const size_t nv = p.positions.size() / 3;
        d->skinPos.resize(nv * 3); d->skinNrm.resize(nv * 3);
        scene::skinPrimitive(p, d->palette.data(), d->skinPos.data(), d->skinNrm.data());
        Mesh& mesh = m.meshes[i];
        const bool hasN = p.normals.size() == nv * 3;
        for (size_t k = 0; k < p.indices.size(); ++k) {
            const size_t v = p.indices[k];
            std::memcpy(mesh.animVertices + k * 3, &d->skinPos[v * 3], 3 * sizeof(float));
            if (hasN) std::memcpy(mesh.animNormals + k * 3, &d->skinNrm[v * 3], 3 * sizeof(float));
        }
        if (!hasN)   // flat normals from the skinned triangles
            for (size_t k = 0; k + 2 < p.indices.size(); k += 3) {
                const float* a = mesh.animVertices + k * 3; const float* b = a + 3; const float* c = a + 6;
                Vector3 n = Vector3Normalize(Vector3CrossProduct({b[0] - a[0], b[1] - a[1], b[2] - a[2]}, {c[0] - a[0], c[1] - a[1], c[2] - a[2]}));
                for (int j = 0; j < 3; ++j) { mesh.animNormals[(k + size_t(j)) * 3] = n.x; mesh.animNormals[(k + size_t(j)) * 3 + 1] = n.y; mesh.animNormals[(k + size_t(j)) * 3 + 2] = n.z; }
            }
        std::memcpy(mesh.vertices, mesh.animVertices, size_t(mesh.vertexCount) * 3 * sizeof(float));
        std::memcpy(mesh.normals, mesh.animNormals, size_t(mesh.vertexCount) * 3 * sizeof(float));
        const int bytes = mesh.vertexCount * 3 * int(sizeof(float));
        UpdateMeshBuffer(mesh, 0, mesh.vertices, bytes, 0);
        UpdateMeshBuffer(mesh, 2, mesh.normals, bytes, 0);
    }
    d->dirty = false;
}

// One glTF primitive as an unindexed Mesh (positions, normals, UVs, colours; joints/weights for skins).
Mesh buildMesh(const GltfPrimitive& p, bool skinned, MeshInfo& mi) {
    Mesh m{};
    const size_t n = p.indices.size();
    m.vertexCount = int(n); m.triangleCount = int(n / 3);
    m.vertices = allocArray<float>(n * 3);
    m.normals = allocArray<float>(n * 3);
    const size_t nv = p.positions.size() / 3;
    if (p.uvs.size() == nv * 2) m.texcoords = allocArray<float>(n * 2);
    if (p.colors.size() == nv * 4) m.colors = allocArray<unsigned char>(n * 4);
    const bool hasN = p.normals.size() == nv * 3;
    for (size_t k = 0; k < n; ++k) {
        const size_t v = p.indices[k];
        std::memcpy(m.vertices + k * 3, &p.positions[v * 3], 3 * sizeof(float));
        if (hasN) std::memcpy(m.normals + k * 3, &p.normals[v * 3], 3 * sizeof(float));
        if (m.texcoords) std::memcpy(m.texcoords + k * 2, &p.uvs[v * 2], 2 * sizeof(float));
        if (m.colors) for (int c = 0; c < 4; ++c) m.colors[k * 4 + size_t(c)] = (unsigned char)std::clamp(p.colors[v * 4 + size_t(c)] * 255.0f + 0.5f, 0.0f, 255.0f);
    }
    if (!hasN)
        for (size_t k = 0; k + 2 < n; k += 3) {
            const float* a = m.vertices + k * 3; const float* b = a + 3; const float* c = a + 6;
            Vector3 nn = Vector3Normalize(Vector3CrossProduct({b[0] - a[0], b[1] - a[1], b[2] - a[2]}, {c[0] - a[0], c[1] - a[1], c[2] - a[2]}));
            for (int j = 0; j < 3; ++j) { m.normals[(k + size_t(j)) * 3] = nn.x; m.normals[(k + size_t(j)) * 3 + 1] = nn.y; m.normals[(k + size_t(j)) * 3 + 2] = nn.z; }
        }
    if (skinned) {
        m.animVertices = allocArray<float>(n * 3);
        m.animNormals = allocArray<float>(n * 3);
        m.boneIds = allocArray<unsigned char>(n * 4);
        m.boneWeights = allocArray<float>(n * 4);
        for (size_t k = 0; k < n; ++k) {
            const size_t v = p.indices[k];
            for (int c = 0; c < 4; ++c) {
                m.boneIds[k * 4 + size_t(c)] = (unsigned char)std::min<int>(p.joints[v * 4 + size_t(c)], 255);
                m.boneWeights[k * 4 + size_t(c)] = p.weights[v * 4 + size_t(c)];
            }
        }
    }
    mi.lo = {p.lo[0], p.lo[1], p.lo[2]}; mi.hi = {p.hi[0], p.hi[1], p.hi[2]};
    return m;
}

Material materialFor(const scene::GltfMaterial& gm) {
    Material mat = LoadMaterialDefault();
    auto c = [](float f) { return (unsigned char)std::clamp(f * 255.0f + 0.5f, 0.0f, 255.0f); };
    auto srgb = [&](float f) { return c(std::pow(std::clamp(f, 0.0f, 1.0f), 1.0f / 2.2f)); };   // glTF factors are linear
    mat.maps[MATERIAL_MAP_ALBEDO].color = {srgb(gm.baseColor[0]), srgb(gm.baseColor[1]), srgb(gm.baseColor[2]), c(gm.baseColor[3])};
    mat.maps[MATERIAL_MAP_METALNESS].value = gm.metallic;
    mat.maps[MATERIAL_MAP_ROUGHNESS].value = gm.roughness;
    mat.metallic = gm.metallic;
    mat.roughness = std::max(gm.roughness, 0.02f);
    mat.emissive = std::max({gm.emissive[0], gm.emissive[1], gm.emissive[2]}) * gm.emissiveStrength;
    return mat;
}

Model modelFromGltf(std::shared_ptr<GltfModel> g, const std::string& file) {
    Model model{};
    model.transform = MatrixIdentity();
    auto* d = new ModelData;
    d->gltf = g;
    d->pose = scene::restPose(*g);

    // textures (only those a material uses)
    std::vector<unsigned> imageTex(g->images.size(), 0);
    for (const auto& gm : g->materials) {
        const int im = gm.baseColorImage;
        if (im < 0 || imageTex[size_t(im)]) continue;
        const scene::GltfImage& gi = g->images[size_t(im)];
        Image img{};
        if (!gi.data.empty()) img = LoadImageFromMemory(".png", gi.data.data(), int(gi.data.size()));
        else if (!gi.uri.empty()) img = LoadImage(gi.uri.c_str());
        if (!img.data) { std::fprintf(stderr, "WARNING: MODEL: %s: cannot load texture %d\n", file.c_str(), im); continue; }
        Texture2D t = LoadTextureFromImage(img);
        UnloadImage(img);
        if (t.id) { GenTextureMipmaps(&t); d->textures.push_back(t); imageTex[size_t(im)] = t.id; }
    }

    // materials: [0] default, then the file's
    model.materialCount = int(g->materials.size()) + 1;
    model.materials = allocArray<Material>(size_t(model.materialCount));
    model.materials[0] = LoadMaterialDefault();
    for (size_t i = 0; i < g->materials.size(); ++i) {
        model.materials[i + 1] = materialFor(g->materials[i]);
        if (g->materials[i].baseColorImage >= 0) model.materials[i + 1].maps[MATERIAL_MAP_ALBEDO].texture.id = imageTex[size_t(g->materials[i].baseColorImage)];
    }

    // one Mesh per (node, primitive)
    std::vector<Mesh> meshes; std::vector<int> meshMat;
    for (int n : g->order) {
        const scene::GltfNode& node = g->nodes[size_t(n)];
        if (node.mesh < 0) continue;
        const bool skinned = node.skin >= 0 && size_t(node.skin) < g->skins.size();
        for (const GltfPrimitive& p : g->meshes[size_t(node.mesh)].primitives) {
            if (p.indices.empty()) continue;
            MeshInfo mi;
            const bool sk = skinned && !p.joints.empty();
            mi.node = sk ? -1 : n;
            mi.skin = sk ? node.skin : -1;
            mi.prim = sk ? &p : nullptr;
            meshes.push_back(buildMesh(p, sk, mi));
            const int mat = p.material >= 0 ? p.material + 1 : 0;
            meshMat.push_back(mat);
            mi.texture = model.materials[mat].maps[MATERIAL_MAP_ALBEDO].texture.id;
            d->info.push_back(mi);
        }
    }
    model.meshCount = int(meshes.size());
    model.meshes = allocArray<Mesh>(meshes.size());
    model.meshMaterial = allocArray<int>(meshes.size());
    for (size_t i = 0; i < meshes.size(); ++i) {
        model.meshes[i] = meshes[i];
        model.meshMaterial[i] = meshMat[i];
        UploadMesh(&model.meshes[i], d->info[i].skin >= 0);
    }

    model.boneCount = int(g->nodes.size());
    model.bones = allocArray<BoneInfo>(g->nodes.size());
    model.bindPose = allocArray<Transform>(g->nodes.size());
    fillBones(*g, model.bones);
    for (size_t i = 0; i < g->nodes.size(); ++i) model.bindPose[i] = worldTransform(d->pose.worldOf(int(i)));
    model.internal = d;
    d->dirty = true;
    refresh(model);
    return model;
}

Vector3 xformPoint(Matrix m, Vector3 p) { return Vector3Transform(p, m); }

} // namespace

// ---------------------------------------------------------------------------------------------------- loading
Model LoadModel(const char* fileName) {
    std::string path = fileName ? fileName : "", err;
    std::string ext = std::filesystem::path(path).extension().string();
    for (char& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".glb" || ext == ".gltf" || scene::isBlendPath(path)) {   // .blend: exported through Blender, cached
        auto g = std::make_shared<GltfModel>();
        if (!scene::loadGltf(path, *g, err)) { std::fprintf(stderr, "WARNING: MODEL: %s\n", err.c_str()); return Model{}; }
        return modelFromGltf(std::move(g), path);
    }
    scene::ObjMesh obj;
    if (!scene::loadObj(path, obj, err)) { std::fprintf(stderr, "WARNING: MODEL: %s\n", err.c_str()); return Model{}; }
    const size_t n = obj.positions.size() / 3;
    Mesh m{};
    m.vertexCount = int(n); m.triangleCount = int(n / 3);
    m.vertices = allocArray<float>(n * 3); std::memcpy(m.vertices, obj.positions.data(), n * 3 * sizeof(float));
    if (obj.normals.size() == n * 3) { m.normals = allocArray<float>(n * 3); std::memcpy(m.normals, obj.normals.data(), n * 3 * sizeof(float)); }
    UploadMesh(&m, false);
    return LoadModelFromMesh(m);
}

Model LoadModelFromMesh(Mesh mesh) {
    Model model{};
    model.transform = MatrixIdentity();
    model.meshCount = 1; model.materialCount = 1;
    model.meshes = allocArray<Mesh>(1); model.meshes[0] = mesh;
    model.materials = allocArray<Material>(1); model.materials[0] = LoadMaterialDefault();
    model.meshMaterial = allocArray<int>(1);
    auto* d = new ModelData;
    MeshInfo mi;
    BoundingBox b = GetMeshBoundingBox(mesh);
    mi.lo = b.min; mi.hi = b.max;
    d->info.push_back(mi);
    d->dirty = false;
    model.internal = d;
    return model;
}

bool IsModelValid(Model model) { return model.meshCount > 0 && model.meshes && model.materials; }

void UnloadModel(Model model) {
    for (int i = 0; i < model.meshCount; ++i) UnloadMesh(model.meshes[i]);
    for (int i = 0; i < model.materialCount; ++i) UnloadMaterial(model.materials[i]);
    if (ModelData* d = data(model)) { for (Texture2D t : d->textures) UnloadTexture(t); delete d; }
    std::free(model.meshes); std::free(model.materials); std::free(model.meshMaterial);
    std::free(model.bones); std::free(model.bindPose);
}

// ---------------------------------------------------------------------------------------------------- bounds
BoundingBox GetMeshBoundingBox(Mesh mesh) {
    BoundingBox b{{0, 0, 0}, {0, 0, 0}};
    if (!mesh.vertices || mesh.vertexCount <= 0) return b;
    b.min = b.max = {mesh.vertices[0], mesh.vertices[1], mesh.vertices[2]};
    for (int i = 1; i < mesh.vertexCount; ++i) {
        Vector3 p{mesh.vertices[i * 3], mesh.vertices[i * 3 + 1], mesh.vertices[i * 3 + 2]};
        b.min = {std::min(b.min.x, p.x), std::min(b.min.y, p.y), std::min(b.min.z, p.z)};
        b.max = {std::max(b.max.x, p.x), std::max(b.max.y, p.y), std::max(b.max.z, p.z)};
    }
    return b;
}

BoundingBox GetModelBoundingBox(Model model) {
    ModelData* d = data(model);
    bool any = false;
    BoundingBox out{{0, 0, 0}, {0, 0, 0}};
    if (d) refresh(model);
    for (int i = 0; i < model.meshCount; ++i) {
        Vector3 lo, hi;
        Matrix m = model.transform;
        if (d) {
            const MeshInfo& mi = d->info[size_t(i)];
            if (mi.skin >= 0) { BoundingBox b = GetMeshBoundingBox(model.meshes[i]); lo = b.min; hi = b.max; }
            else { lo = mi.lo; hi = mi.hi; }
            if (mi.node >= 0 && d->gltf) m = MatrixMultiply(foundry_internal::fromArr(d->pose.worldOf(mi.node)), m);
        } else { BoundingBox b = GetMeshBoundingBox(model.meshes[i]); lo = b.min; hi = b.max; }
        for (int c = 0; c < 8; ++c) {
            Vector3 p = xformPoint(m, {(c & 1) ? hi.x : lo.x, (c & 2) ? hi.y : lo.y, (c & 4) ? hi.z : lo.z});
            if (!any) { out.min = out.max = p; any = true; continue; }
            out.min = {std::min(out.min.x, p.x), std::min(out.min.y, p.y), std::min(out.min.z, p.z)};
            out.max = {std::max(out.max.x, p.x), std::max(out.max.y, p.y), std::max(out.max.z, p.z)};
        }
    }
    return out;
}

void DrawBoundingBox(BoundingBox b, Color c) {
    Vector3 p[8];
    for (int i = 0; i < 8; ++i) p[i] = {(i & 1) ? b.max.x : b.min.x, (i & 2) ? b.max.y : b.min.y, (i & 4) ? b.max.z : b.min.z};
    const int e[12][2] = {{0, 1}, {2, 3}, {4, 5}, {6, 7}, {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (const auto& k : e) DrawLine3D(p[k[0]], p[k[1]], c);
}

bool CheckCollisionBoxes(BoundingBox a, BoundingBox b) {
    return a.max.x >= b.min.x && a.min.x <= b.max.x && a.max.y >= b.min.y && a.min.y <= b.max.y && a.max.z >= b.min.z && a.min.z <= b.max.z;
}

RayCollision GetRayCollisionBox(Ray ray, BoundingBox box) {
    RayCollision r{};
    const float o[3] = {ray.position.x, ray.position.y, ray.position.z}, dir[3] = {ray.direction.x, ray.direction.y, ray.direction.z};
    const float lo[3] = {box.min.x, box.min.y, box.min.z}, hi[3] = {box.max.x, box.max.y, box.max.z};
    float t0 = -1e30f, t1 = 1e30f; int axis = 0; float sign = -1;
    for (int a = 0; a < 3; ++a) {
        if (std::fabs(dir[a]) < 1e-12f) { if (o[a] < lo[a] || o[a] > hi[a]) return r; continue; }
        float ta = (lo[a] - o[a]) / dir[a], tb = (hi[a] - o[a]) / dir[a];
        float s = -1;
        if (ta > tb) { std::swap(ta, tb); s = 1; }
        if (ta > t0) { t0 = ta; axis = a; sign = s; }
        t1 = std::min(t1, tb);
        if (t0 > t1) return r;
    }
    const bool inside = t0 < 0;
    const float t = inside ? t1 : t0;
    if (t < 0) return r;
    r.hit = true; r.distance = t;
    r.point = Vector3Add(ray.position, Vector3Scale(ray.direction, t));
    float n[3] = {0, 0, 0}; n[axis] = sign;
    if (inside) {   // leaving the box: normal of the exit face
        const float p[3] = {r.point.x, r.point.y, r.point.z};
        float best = 1e30f; int ax = 0; float sg = 1;
        for (int a = 0; a < 3; ++a) {
            if (std::fabs(p[a] - lo[a]) < best) { best = std::fabs(p[a] - lo[a]); ax = a; sg = -1; }
            if (std::fabs(p[a] - hi[a]) < best) { best = std::fabs(p[a] - hi[a]); ax = a; sg = 1; }
        }
        n[0] = n[1] = n[2] = 0; n[ax] = sg;
    }
    r.normal = {n[0], n[1], n[2]};
    return r;
}

// ---------------------------------------------------------------------------------------------------- drawing
void DrawModelEx(Model model, Vector3 position, Vector3 axis, float angle, Vector3 scale, Color tint) {
    if (!IsModelValid(model)) return;
    ModelData* d = data(model);
    if (d) refresh(model);
    const Matrix base = MatrixMultiply(model.transform,
        MatrixMultiply(MatrixMultiply(MatrixScale(scale.x, scale.y, scale.z), MatrixRotate(axis, angle * 3.14159265358979f / 180.0f)),
                       MatrixTranslate(position.x, position.y, position.z)));
    for (int i = 0; i < model.meshCount; ++i) {
        const int mi = model.meshMaterial ? model.meshMaterial[i] : 0;
        const Material& mat = model.materials[mi >= 0 && mi < model.materialCount ? mi : 0];
        Color c = mat.maps ? mat.maps[MATERIAL_MAP_ALBEDO].color : WHITE;
        c = {(unsigned char)(c.r * tint.r / 255), (unsigned char)(c.g * tint.g / 255), (unsigned char)(c.b * tint.b / 255), (unsigned char)(c.a * tint.a / 255)};
        Matrix t = base;
        unsigned tex = 0;
        if (d && d->gltf) {
            const MeshInfo& info = d->info[size_t(i)];
            if (info.node >= 0) t = MatrixMultiply(foundry_internal::fromArr(d->pose.worldOf(info.node)), base);
            tex = info.texture;
        }
        if (mat.shader.id != 0 || !d || !d->gltf) {
            Material m2 = mat; MaterialMap map{};
            if (mat.maps) { map = mat.maps[MATERIAL_MAP_ALBEDO]; map.color = c; m2.maps = &map; }
            DrawMesh(model.meshes[i], m2, t);
        } else internal::drawMeshUV(model.meshes[i], t, c, tex, &mat);
    }
}

void DrawModel(Model model, Vector3 position, float scale, Color tint) {
    DrawModelEx(model, position, {0, 1, 0}, 0, {scale, scale, scale}, tint);
}

// ---------------------------------------------------------------------------------------------------- animation
ModelAnimation* LoadModelAnimations(const char* fileName, int* count) {
    if (count) *count = 0;
    auto g = std::make_shared<GltfModel>();
    std::string err;
    if (!scene::loadGltf(fileName ? fileName : "", *g, err)) { std::fprintf(stderr, "WARNING: MODEL: %s\n", err.c_str()); return nullptr; }
    if (g->animations.empty()) return nullptr;
    const size_t n = g->animations.size(), nodes = g->nodes.size();
    auto* out = allocArray<ModelAnimation>(n);
    for (size_t a = 0; a < n; ++a) {
        const scene::GltfAnimation& ga = g->animations[a];
        ModelAnimation& ma = out[a];
        std::strncpy(ma.name, ga.name.c_str(), sizeof ma.name - 1);
        ma.boneCount = int(nodes);
        ma.bones = allocArray<BoneInfo>(nodes);
        fillBones(*g, ma.bones);
        ma.frameCount = int(std::ceil(ga.duration * 60.0f)) + 1;
        ma.framePoses = allocArray<Transform*>(size_t(ma.frameCount));
        scene::Pose p;
        for (int f = 0; f < ma.frameCount; ++f) {
            scene::resetPose(*g, p);
            scene::sampleAnimation(*g, int(a), float(f) / 60.0f, p, 1.0f, false);
            scene::computeWorld(*g, p);
            ma.framePoses[f] = allocArray<Transform>(nodes);
            for (size_t k = 0; k < nodes; ++k) ma.framePoses[f][k] = worldTransform(p.worldOf(int(k)));
        }
        ma.internal = new AnimData{g, int(a)};
    }
    if (count) *count = int(n);
    return out;
}

bool IsModelAnimationValid(Model model, ModelAnimation anim) {
    ModelData* d = data(model);
    auto* a = static_cast<AnimData*>(anim.internal);
    if (!d || !d->gltf || !a || !a->gltf || a->gltf->nodes.size() != d->gltf->nodes.size()) return false;
    for (size_t i = 0; i < d->gltf->nodes.size(); ++i) if (d->gltf->nodes[i].name != a->gltf->nodes[i].name) return false;
    return true;
}

void UpdateModelAnimationTime(Model model, ModelAnimation anim, float seconds, float weight, bool loop) {
    if (!IsModelAnimationValid(model, anim)) return;
    ModelData* d = data(model);
    auto* a = static_cast<AnimData*>(anim.internal);
    scene::sampleAnimation(*a->gltf, a->index, seconds, d->pose, weight, loop);   // node indices match (checked above)
    d->dirty = true;
}

void UpdateModelAnimation(Model model, ModelAnimation anim, int frame) {
    if (!IsModelAnimationValid(model, anim) || anim.frameCount <= 0) return;
    frame %= anim.frameCount; if (frame < 0) frame += anim.frameCount;
    ResetModelPose(model);
    UpdateModelAnimationTime(model, anim, float(frame) / 60.0f, 1.0f, false);
}

float GetModelAnimationDuration(ModelAnimation anim) {
    auto* a = static_cast<AnimData*>(anim.internal);
    return a && a->gltf ? a->gltf->animations[size_t(a->index)].duration : 0.0f;
}

void UnloadModelAnimation(ModelAnimation anim) {
    for (int f = 0; f < anim.frameCount; ++f) std::free(anim.framePoses ? anim.framePoses[f] : nullptr);
    std::free(anim.framePoses); std::free(anim.bones);
    delete static_cast<AnimData*>(anim.internal);
}
void UnloadModelAnimations(ModelAnimation* anims, int count) {
    if (!anims) return;
    for (int i = 0; i < count; ++i) UnloadModelAnimation(anims[i]);
    std::free(anims);
}

// ---------------------------------------------------------------------------------------------------- nodes
namespace {
bool validNode(const Model& m, int node) { ModelData* d = data(m); return d && d->gltf && node >= 0 && size_t(node) < d->gltf->nodes.size(); }
}
int GetModelNodeCount(Model model) { ModelData* d = data(model); return d && d->gltf ? int(d->gltf->nodes.size()) : 0; }
int FindModelNode(Model model, const char* name) { ModelData* d = data(model); return d && d->gltf && name ? scene::findNode(*d->gltf, name) : -1; }
const char* GetModelNodeName(Model model, int node) { return validNode(model, node) ? data(model)->gltf->nodes[size_t(node)].name.c_str() : ""; }
int GetModelNodeParent(Model model, int node) { return validNode(model, node) ? data(model)->gltf->nodes[size_t(node)].parent : -1; }
Transform GetModelNodeLocal(Model model, int node) {
    if (!validNode(model, node)) return {{0, 0, 0}, {0, 0, 0, 1}, {1, 1, 1}};
    return toTransform(data(model)->pose.local[size_t(node)]);
}
void SetModelNodeLocal(Model model, int node, Transform t) {
    if (!validNode(model, node)) return;
    scene::NodeTrs& x = data(model)->pose.local[size_t(node)];
    x.t[0] = t.translation.x; x.t[1] = t.translation.y; x.t[2] = t.translation.z;
    x.r[0] = t.rotation.x; x.r[1] = t.rotation.y; x.r[2] = t.rotation.z; x.r[3] = t.rotation.w;
    x.s[0] = t.scale.x; x.s[1] = t.scale.y; x.s[2] = t.scale.z;
    data(model)->dirty = true;
}
void SetModelNodeRotation(Model model, int node, Quaternion q) {
    if (!validNode(model, node)) return;
    scene::NodeTrs& x = data(model)->pose.local[size_t(node)];
    x.r[0] = q.x; x.r[1] = q.y; x.r[2] = q.z; x.r[3] = q.w;
    data(model)->dirty = true;
}
Matrix GetModelNodeMatrix(Model model, int node) {
    if (!validNode(model, node)) return MatrixIdentity();
    refresh(model);
    return foundry_internal::fromArr(data(model)->pose.worldOf(node));
}
void ResetModelPose(Model model) {
    ModelData* d = data(model);
    if (!d || !d->gltf) return;
    scene::resetPose(*d->gltf, d->pose);
    d->dirty = true;
}

} // namespace foundry::compat
