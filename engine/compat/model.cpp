// Models: raylib's Model API (OBJ and glTF, flattened) and Foundry's node-tree NodeModel, on the instanced lit path.
// windows.h comes in through the Vulkan Win32 header: keep it from declaring names that clash with raylib's.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#define NOUSER
#define NOGDI
#define NOMINMAX
#include "compat/raylib.hpp"
#include "compat/internal.hpp"
#include "render/Renderer.hpp"
#include "scene/Gltf.hpp"
#include "scene/Obj.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace foundry::compat {

using scene::Mat4;

namespace {

Matrix toMatrix(const Mat4& a) {
    Matrix m;
    m.m0 = a[0]; m.m1 = a[1]; m.m2 = a[2]; m.m3 = a[3];
    m.m4 = a[4]; m.m5 = a[5]; m.m6 = a[6]; m.m7 = a[7];
    m.m8 = a[8]; m.m9 = a[9]; m.m10 = a[10]; m.m11 = a[11];
    m.m12 = a[12]; m.m13 = a[13]; m.m14 = a[14]; m.m15 = a[15];
    return m;
}
Mat4 toMat4(Matrix m) {
    const float16 f = MatrixToFloatV(m);
    Mat4 a;
    std::memcpy(a.data(), f.v, sizeof f.v);
    return a;
}
// raylib order: the draw transform followed by rlPushMatrix/rlMultMatrixf.
Mat4 withModelTransform(Matrix t) {
    if (const Matrix* x = internal::modelTransform()) t = MatrixMultiply(t, *x);
    return toMat4(t);
}

// Colours are stored sRGB-encoded (the lit shader decodes with a 2.2 power); glTF factors and vertex colours are linear.
float encode(float linear) { return std::pow(std::clamp(linear, 0.0f, 1.0f), 1.0f / 2.2f); }
unsigned char encode8(float linear) { return (unsigned char)(encode(linear) * 255.0f + 0.5f); }
unsigned char unit8(float v) { return (unsigned char)(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

// Unindexed vertices for one primitive, optionally baked through `xf`. Missing normals become flat face normals.
std::vector<render::Vertex> packPrimitive(const scene::GltfPrimitive& p, const Mat4* xf) {
    Mat4 nm{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (xf) {   // cofactors of the upper 3x3 = inverse-transpose up to scale
        const Mat4& t = *xf;
        const float a = t[0], b = t[4], c = t[8], d = t[1], e = t[5], f = t[9], g = t[2], h = t[6], i = t[10];
        nm = {e * i - f * h, f * g - d * i, d * h - e * g, 0, c * h - b * i, a * i - c * g, b * g - a * h, 0,
              b * f - c * e, c * d - a * f, a * e - b * d, 0, 0, 0, 0, 1};
    }
    std::vector<render::Vertex> out(p.indices.size());
    for (size_t k = 0; k < p.indices.size(); ++k) {
        const size_t i = p.indices[k];
        render::Vertex v{};
        const float* s = &p.positions[i * 3];
        if (xf) {
            const Mat4& t = *xf;
            v.x = t[0] * s[0] + t[4] * s[1] + t[8] * s[2] + t[12];
            v.y = t[1] * s[0] + t[5] * s[1] + t[9] * s[2] + t[13];
            v.z = t[2] * s[0] + t[6] * s[1] + t[10] * s[2] + t[14];
        } else {
            v.x = s[0]; v.y = s[1]; v.z = s[2];
        }
        if (!p.normals.empty()) {
            const float* n = &p.normals[i * 3];
            float x = nm[0] * n[0] + nm[4] * n[1] + nm[8] * n[2], y = nm[1] * n[0] + nm[5] * n[1] + nm[9] * n[2],
                  z = nm[2] * n[0] + nm[6] * n[1] + nm[10] * n[2];
            const float l = std::sqrt(x * x + y * y + z * z);
            if (l > 0) { x /= l; y /= l; z /= l; }
            v.nx = x; v.ny = y; v.nz = z;
        }
        if (!p.uvs.empty()) { v.u = p.uvs[i * 2]; v.v = p.uvs[i * 2 + 1]; }
        if (!p.colors.empty()) {
            const float* c = &p.colors[i * 4];
            v.r = encode8(c[0]); v.g = encode8(c[1]); v.b = encode8(c[2]); v.a = unit8(c[3]);
        } else {
            v.r = v.g = v.b = v.a = 255;
        }
        out[k] = v;
    }
    if (p.normals.empty())
        for (size_t k = 0; k + 2 < out.size(); k += 3) {
            render::Vertex& a = out[k]; render::Vertex& b = out[k + 1]; render::Vertex& c = out[k + 2];
            const Vector3 n = Vector3Normalize(Vector3CrossProduct({b.x - a.x, b.y - a.y, b.z - a.z}, {c.x - a.x, c.y - a.y, c.z - a.z}));
            for (render::Vertex* v : {&a, &b, &c}) { v->nx = n.x; v->ny = n.y; v->nz = n.z; }
        }
    return out;
}

Texture2D loadGltfImage(const scene::GltfImage& im) {
    Image img{};
    if (!im.bytes.empty()) {
        const char* ext = im.mimeType == "image/jpeg" ? ".jpg" : ".png";
        img = LoadImageFromMemory(ext, im.bytes.data(), int(im.bytes.size()));
    } else if (!im.path.empty()) {
        img = LoadImage(im.path.c_str());
    }
    if (!img.data) {
        TraceLog(LOG_WARNING, "glTF image '%s' could not be loaded", im.name.empty() ? im.path.c_str() : im.name.c_str());
        return Texture2D{};
    }
    Texture2D t = LoadTextureFromImage(img);
    UnloadImage(img);
    return t;
}

// A compat Mesh (CPU arrays + GPU copy) from packed vertices.
Mesh meshFromVertices(const std::vector<render::Vertex>& v) {
    Mesh m{};
    m.vertexCount = int(v.size());
    m.triangleCount = int(v.size() / 3);
    m.vertices = static_cast<float*>(std::malloc(v.size() * 3 * sizeof(float)));
    m.normals = static_cast<float*>(std::malloc(v.size() * 3 * sizeof(float)));
    m.texcoords = static_cast<float*>(std::malloc(v.size() * 2 * sizeof(float)));
    m.colors = static_cast<unsigned char*>(std::malloc(v.size() * 4));
    for (size_t i = 0; i < v.size(); ++i) {
        m.vertices[i * 3] = v[i].x; m.vertices[i * 3 + 1] = v[i].y; m.vertices[i * 3 + 2] = v[i].z;
        m.normals[i * 3] = v[i].nx; m.normals[i * 3 + 1] = v[i].ny; m.normals[i * 3 + 2] = v[i].nz;
        m.texcoords[i * 2] = v[i].u; m.texcoords[i * 2 + 1] = v[i].v;
        m.colors[i * 4] = v[i].r; m.colors[i * 4 + 1] = v[i].g; m.colors[i * 4 + 2] = v[i].b; m.colors[i * 4 + 3] = v[i].a;
    }
    UploadMesh(&m, false);
    return m;
}

Vector3 vmin(Vector3 a, Vector3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
Vector3 vmax(Vector3 a, Vector3 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }

render::Instance instance(const Mat4& t, const float tint[4]) {
    render::Instance in{};
    std::memcpy(in.model, t.data(), sizeof in.model);
    std::memcpy(in.tint, tint, sizeof in.tint);
    return in;
}

} // namespace

// ================= raylib Model =================
Model LoadModelFromMesh(Mesh mesh) {
    Model m{};
    m.transform = MatrixIdentity();
    m.meshCount = 1; m.materialCount = 1;
    m.meshes = static_cast<Mesh*>(std::calloc(1, sizeof(Mesh)));
    m.meshes[0] = mesh;
    m.materials = static_cast<Material*>(std::calloc(1, sizeof(Material)));
    m.materials[0] = LoadMaterialDefault();
    m.meshMaterial = static_cast<int*>(std::calloc(1, sizeof(int)));
    return m;
}

Model LoadModel(const char* fileName) {
    Model model{};
    model.transform = MatrixIdentity();
    if (!fileName) return model;
    if (IsFileExtension(fileName, ".obj")) {
        scene::ObjMesh obj;
        std::string err;
        if (!scene::loadObj(fileName, obj, err)) { TraceLog(LOG_WARNING, "MODEL: %s", err.c_str()); return model; }
        scene::GltfPrimitive p;
        p.positions = obj.positions;
        p.normals = obj.normals;
        p.indices.resize(obj.positions.size() / 3);
        for (size_t i = 0; i < p.indices.size(); ++i) p.indices[i] = uint32_t(i);
        return LoadModelFromMesh(meshFromVertices(packPrimitive(p, nullptr)));
    }
    if (!IsFileExtension(fileName, ".gltf;.glb")) {
        TraceLog(LOG_WARNING, "MODEL: %s: unsupported format (obj, gltf, glb)", fileName);
        return model;
    }
    scene::GltfModel g;
    std::string err;
    if (!scene::loadGltf(fileName, g, err)) { TraceLog(LOG_WARNING, "MODEL: %s", err.c_str()); return model; }
    const std::vector<Mat4> world = g.worldMatrices();
    std::vector<Mesh> meshes;
    std::vector<int> meshMat;
    for (size_t n = 0; n < g.nodes.size(); ++n) {
        if (g.nodes[n].mesh < 0) continue;
        for (const scene::GltfPrimitive& p : g.meshes[size_t(g.nodes[n].mesh)].primitives) {
            meshes.push_back(meshFromVertices(packPrimitive(p, &world[n])));
            meshMat.push_back(p.material >= 0 ? p.material + 1 : 0);   // material 0 is the default
        }
    }
    model.meshCount = int(meshes.size());
    model.materialCount = int(g.materials.size()) + 1;
    model.meshes = static_cast<Mesh*>(std::calloc(meshes.size() + 1, sizeof(Mesh)));
    std::copy(meshes.begin(), meshes.end(), model.meshes);
    model.meshMaterial = static_cast<int*>(std::calloc(meshMat.size() + 1, sizeof(int)));
    std::copy(meshMat.begin(), meshMat.end(), model.meshMaterial);
    model.materials = static_cast<Material*>(std::calloc(size_t(model.materialCount), sizeof(Material)));
    model.materials[0] = LoadMaterialDefault();
    for (size_t i = 0; i < g.materials.size(); ++i) {
        const scene::GltfMaterial& s = g.materials[i];
        Material& m = model.materials[i + 1];
        m = LoadMaterialDefault();
        m.maps[MATERIAL_MAP_ALBEDO].color = {encode8(s.baseColor[0]), encode8(s.baseColor[1]), encode8(s.baseColor[2]), unit8(s.baseColor[3])};
        m.maps[MATERIAL_MAP_METALNESS].value = s.metallic;
        if (s.baseColorImage >= 0) m.maps[MATERIAL_MAP_ALBEDO].texture = loadGltfImage(g.images[size_t(s.baseColorImage)]);
    }
    return model;
}

bool IsModelValid(Model m) { return m.meshes && m.meshCount > 0 && m.materials; }

void UnloadModel(Model m) {
    for (int i = 0; i < m.meshCount; ++i) UnloadMesh(m.meshes[i]);
    for (int i = 0; i < m.materialCount; ++i) {
        if (m.materials[i].maps && m.materials[i].maps[MATERIAL_MAP_ALBEDO].texture.id)
            UnloadTexture(m.materials[i].maps[MATERIAL_MAP_ALBEDO].texture);
        UnloadMaterial(m.materials[i]);
    }
    std::free(m.meshes); std::free(m.materials); std::free(m.meshMaterial);
}

void DrawModelEx(Model model, Vector3 pos, Vector3 axis, float angle, Vector3 scale, Color tint) {
    const Matrix xf = MatrixMultiply(MatrixMultiply(MatrixScale(scale.x, scale.y, scale.z), MatrixRotate(axis, angle * DEG2RAD)),
                                     MatrixTranslate(pos.x, pos.y, pos.z));
    const Matrix t = MatrixMultiply(model.transform, xf);
    for (int i = 0; i < model.meshCount; ++i) {
        const int mi = model.meshMaterial ? model.meshMaterial[i] : 0;
        Material mat = model.materials[mi >= 0 && mi < model.materialCount ? mi : 0];
        const Mesh& mesh = model.meshes[i];
        const Color c = mat.maps ? mat.maps[MATERIAL_MAP_ALBEDO].color : WHITE;
        const Color col{(unsigned char)(c.r * tint.r / 255), (unsigned char)(c.g * tint.g / 255),
                        (unsigned char)(c.b * tint.b / 255), (unsigned char)(c.a * tint.a / 255)};
        const int tex = mat.maps ? int(mat.maps[MATERIAL_MAP_ALBEDO].texture.id) : 0;
        if (mat.shader.id == 0 && mesh.vaoId && mesh.normals && internal::ready()) {
            // Resident with real UVs: the GPU path samples the texture with the mesh's own coordinates.
            const float tf[4] = {col.r / 255.0f, col.g / 255.0f, col.b / 255.0f, col.a / 255.0f};
            const render::Instance in = instance(withModelTransform(t), tf);
            internal::renderer().drawLitMesh(int(mesh.vaoId), &in, 1, tex);
            continue;
        }
        Color saved = WHITE;
        if (mat.maps) { saved = mat.maps[MATERIAL_MAP_ALBEDO].color; mat.maps[MATERIAL_MAP_ALBEDO].color = col; }
        DrawMesh(mesh, mat, t);
        if (mat.maps) mat.maps[MATERIAL_MAP_ALBEDO].color = saved;
    }
}
void DrawModel(Model model, Vector3 pos, float scale, Color tint) { DrawModelEx(model, pos, {0, 1, 0}, 0, {scale, scale, scale}, tint); }

BoundingBox GetMeshBoundingBox(Mesh m) {
    BoundingBox b{{0, 0, 0}, {0, 0, 0}};
    if (!m.vertices || m.vertexCount <= 0) return b;
    b.min = b.max = {m.vertices[0], m.vertices[1], m.vertices[2]};
    for (int i = 1; i < m.vertexCount; ++i) {
        const Vector3 v{m.vertices[i * 3], m.vertices[i * 3 + 1], m.vertices[i * 3 + 2]};
        b.min = vmin(b.min, v); b.max = vmax(b.max, v);
    }
    return b;
}
BoundingBox GetModelBoundingBox(Model model) {
    BoundingBox b{{0, 0, 0}, {0, 0, 0}};
    for (int i = 0; i < model.meshCount; ++i) {
        BoundingBox m = GetMeshBoundingBox(model.meshes[i]);
        m.min = Vector3Transform(m.min, model.transform); m.max = Vector3Transform(m.max, model.transform);
        if (i == 0) b = BoundingBox{vmin(m.min, m.max), vmax(m.min, m.max)};
        else { b.min = vmin(b.min, vmin(m.min, m.max)); b.max = vmax(b.max, vmax(m.min, m.max)); }
    }
    return b;
}
void DrawBoundingBox(BoundingBox b, Color c) {
    DrawCubeWires(Vector3Scale(Vector3Add(b.min, b.max), 0.5f), b.max.x - b.min.x, b.max.y - b.min.y, b.max.z - b.min.z, c);
}

// ================= NodeModel =================
struct NodeModel {
    scene::GltfModel gltf;              // nodes and animations (vertex arrays are released after upload)
    std::vector<Mat4> local;            // current local transforms
    std::vector<char> visible;
    std::vector<Color> tint;            // per node, multiplies the material colour (not inherited)
    struct Mat { float color[4]; int texture; bool cull, blend; };
    struct Part { int node, mesh, material; };   // mesh: renderer id
    std::vector<Mat> mats;
    std::vector<Part> parts;            // opaque first, then blended
    std::vector<Texture2D> textures;
    BoundingBox bounds{};
};

NodeModel* LoadNodeModel(const char* fileName) {
    if (!internal::ready()) { TraceLog(LOG_WARNING, "MODEL: LoadNodeModel needs a window (InitWindow)"); return nullptr; }
    auto* m = new NodeModel();
    std::string err;
    if (!fileName || !scene::loadGltf(fileName, m->gltf, err)) {
        TraceLog(LOG_WARNING, "MODEL: %s", err.c_str());
        delete m;
        return nullptr;
    }
    scene::GltfModel& g = m->gltf;
    std::vector<int> imageTex(g.images.size(), 0);
    for (size_t i = 0; i < g.images.size(); ++i) {
        Texture2D t = loadGltfImage(g.images[i]);
        if (t.id) { m->textures.push_back(t); imageTex[i] = int(t.id); }
    }
    for (const scene::GltfMaterial& s : g.materials) {
        NodeModel::Mat o{};
        for (int k = 0; k < 3; ++k) o.color[k] = encode(s.baseColor[k]);
        o.color[3] = std::clamp(s.baseColor[3], 0.0f, 1.0f);
        o.texture = s.baseColorImage >= 0 ? imageTex[size_t(s.baseColorImage)] : 0;
        o.cull = !s.doubleSided;
        o.blend = s.blend;
        m->mats.push_back(o);
    }
    m->mats.push_back({{1, 1, 1, 1}, 0, false, false});   // default material (glTF: single-sided, but be forgiving)
    const int defMat = int(m->mats.size()) - 1;
    std::vector<int> meshFirst(g.meshes.size()), meshIds;
    for (size_t i = 0; i < g.meshes.size(); ++i) {
        meshFirst[i] = int(meshIds.size());
        for (scene::GltfPrimitive& p : g.meshes[i].primitives) {
            const std::vector<render::Vertex> v = packPrimitive(p, nullptr);
            meshIds.push_back(internal::renderer().createMesh(v.data(), uint32_t(v.size()), false));
        }
    }
    for (int pass = 0; pass < 2; ++pass)
        for (size_t n = 0; n < g.nodes.size(); ++n) {
            const int mi = g.nodes[n].mesh;
            if (mi < 0) continue;
            for (size_t k = 0; k < g.meshes[size_t(mi)].primitives.size(); ++k) {
                const int mat = g.meshes[size_t(mi)].primitives[k].material;
                const int matIdx = mat >= 0 ? mat : defMat;
                if (m->mats[size_t(matIdx)].blend != (pass == 1)) continue;
                m->parts.push_back({int(n), meshIds[size_t(meshFirst[size_t(mi)]) + k], matIdx});
            }
        }
    float lo[3], hi[3];
    g.bounds(lo, hi);
    m->bounds = {{lo[0], lo[1], lo[2]}, {hi[0], hi[1], hi[2]}};
    for (scene::GltfMesh& mesh : g.meshes)
        for (scene::GltfPrimitive& p : mesh.primitives) {   // keep the bounds, drop the vertex data (it is on the GPU)
            std::vector<float>().swap(p.positions); std::vector<float>().swap(p.normals);
            std::vector<float>().swap(p.uvs); std::vector<float>().swap(p.colors); std::vector<uint32_t>().swap(p.indices);
        }
    ResetNodeTransforms(m);
    return m;
}

void UnloadNodeModel(NodeModel* m) {
    if (!m) return;
    if (internal::ready()) {
        std::vector<int> ids;
        for (const NodeModel::Part& p : m->parts) ids.push_back(p.mesh);
        std::sort(ids.begin(), ids.end());
        ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
        for (int id : ids) internal::renderer().destroyMesh(id);
        for (Texture2D t : m->textures) UnloadTexture(t);
    }
    delete m;
}

static bool validNode(const NodeModel* m, int n) { return m && n >= 0 && size_t(n) < m->gltf.nodes.size(); }

int GetNodeCount(const NodeModel* m) { return m ? int(m->gltf.nodes.size()) : 0; }
int FindModelNode(const NodeModel* m, const char* name) { return m && name ? m->gltf.findNode(name) : -1; }
const char* GetNodeName(const NodeModel* m, int n) { return validNode(m, n) ? m->gltf.nodes[size_t(n)].name.c_str() : ""; }
int GetNodeParent(const NodeModel* m, int n) { return validNode(m, n) ? m->gltf.nodes[size_t(n)].parent : -1; }
Matrix GetNodeRestTransform(const NodeModel* m, int n) { return validNode(m, n) ? toMatrix(m->gltf.localMatrix(n)) : MatrixIdentity(); }
Matrix GetNodeTransform(const NodeModel* m, int n) { return validNode(m, n) ? toMatrix(m->local[size_t(n)]) : MatrixIdentity(); }
void SetNodeTransform(NodeModel* m, int n, Matrix local) { if (validNode(m, n)) m->local[size_t(n)] = toMat4(local); }
void SetNodeVisible(NodeModel* m, int n, bool v) { if (validNode(m, n)) m->visible[size_t(n)] = v; }
void SetNodeTint(NodeModel* m, int n, Color c) { if (validNode(m, n)) m->tint[size_t(n)] = c; }
void ResetNodeTransforms(NodeModel* m) {
    if (!m) return;
    m->local.resize(m->gltf.nodes.size());
    for (size_t i = 0; i < m->local.size(); ++i) m->local[i] = m->gltf.localMatrix(int(i));
    m->visible.assign(m->gltf.nodes.size(), 1);
    m->tint.assign(m->gltf.nodes.size(), WHITE);
}
Matrix GetNodeWorldTransform(const NodeModel* m, int n, Matrix t) {
    if (!validNode(m, n)) return t;
    return toMatrix(scene::mul(toMat4(t), m->gltf.worldMatrices(&m->local)[size_t(n)]));
}
BoundingBox GetNodeModelBoundingBox(const NodeModel* m) { return m ? m->bounds : BoundingBox{}; }

int GetNodeModelAnimationCount(const NodeModel* m) { return m ? int(m->gltf.animations.size()) : 0; }
const char* GetNodeModelAnimationName(const NodeModel* m, int i) {
    return m && i >= 0 && size_t(i) < m->gltf.animations.size() ? m->gltf.animations[size_t(i)].name.c_str() : "";
}
float GetNodeModelAnimationLength(const NodeModel* m, int i) {
    return m && i >= 0 && size_t(i) < m->gltf.animations.size() ? m->gltf.animations[size_t(i)].duration : 0.0f;
}
void ApplyNodeModelAnimation(NodeModel* m, int i, float time, bool loop) {
    if (!m || i < 0 || size_t(i) >= m->gltf.animations.size()) return;
    std::vector<scene::GltfNode> pose = m->gltf.nodes;
    scene::sampleAnimation(m->gltf, i, time, loop, pose);
    for (const scene::GltfChannel& ch : m->gltf.animations[size_t(i)].channels) {
        const scene::GltfNode& n = pose[size_t(ch.node)];
        m->local[size_t(ch.node)] = scene::composeTRS(n.translation, n.rotation, n.scale);
    }
}

void DrawNodeModelInstanced(const NodeModel* m, const Matrix* transforms, int count, Color tint) {
    if (!m || !transforms || count <= 0 || !internal::ready()) return;
    const std::vector<Mat4> world = m->gltf.worldMatrices(&m->local);
    std::vector<char> shown(m->visible.size(), 1);
    for (size_t n = 0; n < shown.size(); ++n)   // hidden if it or any ancestor is hidden
        for (int a = int(n); a >= 0; a = m->gltf.nodes[size_t(a)].parent)
            if (!m->visible[size_t(a)]) { shown[n] = 0; break; }
    std::vector<Mat4> base(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) base[size_t(i)] = withModelTransform(transforms[i]);
    static std::vector<render::Instance> inst;
    for (const NodeModel::Part& p : m->parts) {
        if (!shown[size_t(p.node)]) continue;
        const NodeModel::Mat& mat = m->mats[size_t(p.material)];
        const Color nt = m->tint[size_t(p.node)];
        const float tf[4] = {mat.color[0] * tint.r / 255.0f * nt.r / 255.0f, mat.color[1] * tint.g / 255.0f * nt.g / 255.0f,
                             mat.color[2] * tint.b / 255.0f * nt.b / 255.0f, mat.color[3] * tint.a / 255.0f * nt.a / 255.0f};
        inst.resize(size_t(count));
        for (int i = 0; i < count; ++i) inst[size_t(i)] = instance(scene::mul(base[size_t(i)], world[size_t(p.node)]), tf);
        internal::renderer().drawLitMesh(p.mesh, inst.data(), uint32_t(count), mat.texture, mat.cull);
    }
}
void DrawNodeModel(const NodeModel* m, Matrix transform, Color tint) { DrawNodeModelInstanced(m, &transform, 1, tint); }

void DrawNodeSubtree(const NodeModel* m, int node, Matrix transform, Color tint) {
    if (!m || node < 0 || size_t(node) >= m->visible.size() || !internal::ready()) return;
    const std::vector<Mat4> world = m->gltf.worldMatrices(&m->local);
    std::vector<char> shown(m->visible.size(), 0);
    for (size_t n = 0; n < shown.size(); ++n)   // in the subtree, and nothing hidden between it and `node`
        for (int a = int(n); a >= 0; a = m->gltf.nodes[size_t(a)].parent) {
            if (!m->visible[size_t(a)]) break;
            if (a == node) { shown[n] = 1; break; }
        }
    const Mat4 base = withModelTransform(transform);
    for (const NodeModel::Part& p : m->parts) {
        if (!shown[size_t(p.node)]) continue;
        const NodeModel::Mat& mat = m->mats[size_t(p.material)];
        const Color nt = m->tint[size_t(p.node)];
        const float tf[4] = {mat.color[0] * tint.r / 255.0f * nt.r / 255.0f, mat.color[1] * tint.g / 255.0f * nt.g / 255.0f,
                             mat.color[2] * tint.b / 255.0f * nt.b / 255.0f, mat.color[3] * tint.a / 255.0f * nt.a / 255.0f};
        const render::Instance in = instance(scene::mul(base, world[size_t(p.node)]), tf);
        internal::renderer().drawLitMesh(p.mesh, &in, 1, mat.texture, mat.cull);
    }
}

} // namespace foundry::compat
