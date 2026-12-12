#include "scene/SceneRender.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace foundry::scene {
using namespace foundry::compat;

SceneRenderer::SceneRenderer() {
    cube_ = GenMeshCube(1, 1, 1);
    sphere_ = GenMeshSphere(0.5f, 24, 32);
    cylinder_ = GenMeshCylinder(0.5f, 1.0f, 32);   // base at y=0; recentred in drawEntities
    cone_ = GenMeshCone(0.5f, 1.0f, 32);
    plane_ = GenMeshPlane(1, 1, 1, 1);
    mat_ = LoadMaterialDefault();
}

Mesh* SceneRenderer::meshFor(const Scene& scene, const std::string& file) {
    auto it = models_.find(file);
    if (it != models_.end()) return &it->second;
    const ObjMesh* o = scene.model(file);
    if (!o) return nullptr;
    Mesh m{};
    m.vertexCount = int(o->positions.size() / 3); m.triangleCount = m.vertexCount / 3;
    m.vertices = static_cast<float*>(std::malloc(o->positions.size() * 4));
    m.normals = static_cast<float*>(std::malloc(o->normals.size() * 4));
    std::memcpy(m.vertices, o->positions.data(), o->positions.size() * 4);
    std::memcpy(m.normals, o->normals.data(), o->normals.size() * 4);
    return &(models_[file] = m);
}

Texture2D SceneRenderer::textureFor(const Scene& scene, const std::string& file) {
    auto it = textures_.find(file);
    if (it != textures_.end()) return it->second;
    Texture2D t = LoadTexture(scene.resolvePath(file).c_str());
    if (!t.id) {   // missing or unreadable: a loud magenta checker, as a game would want to notice
        std::fprintf(stderr, "scene: cannot load texture '%s'\n", file.c_str());
        Image c = GenImageChecked(64, 64, 8, 8, Color{220, 60, 200, 255}, Color{30, 30, 30, 255});
        t = LoadTextureFromImage(c);
        UnloadImage(c);
    }
    GenTextureMipmaps(&t);
    SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
    SetTextureWrap(t, TEXTURE_WRAP_REPEAT);
    return textures_[file] = t;
}

SceneRenderer::~SceneRenderer() {
    for (auto& kv : textures_) UnloadTexture(kv.second);
    for (auto& kv : models_) UnloadMesh(kv.second);
    UnloadMesh(cube_); UnloadMesh(sphere_); UnloadMesh(cylinder_); UnloadMesh(cone_); UnloadMesh(plane_);
    UnloadMaterial(mat_);
}

void SceneRenderer::applyEnvironment(const Scene& s) {
    const Environment& e = s.env;
    ClearBackground(e.background);
    SetSunLight(e.sunDir, e.sunColor, e.sunIntensity);
    SetAmbientLight(e.sky, e.ground);
    EnableShadows(e.shadows);
    SetShadowBounds(e.shadowCenter, e.shadowRadius);
    int n = 0;
    for (const Entity& l : s.entities)
        if (l.kind == Kind::Light && l.visible && AddPointLight(l.pos, l.range, l.color, l.intensity)) ++n;
}

void SceneRenderer::drawEntities(const Scene& s, bool markers) {
    for (const Entity& e : s.entities) {
        if (!e.visible) continue;
        if (e.kind == Kind::Light) { if (markers) DrawSphereWires(e.pos, 0.3f, 6, 10, e.color); continue; }
        if (e.kind == Kind::Spawn) {
            if (markers) {   // a green marker with an arrow showing which way the player faces (yaw about Y)
                DrawSphereWires({e.pos.x, e.pos.y + 0.9f, e.pos.z}, 0.3f, 6, 10, e.color);
                Vector3 f = Vector3Transform({0, 0, -1}, MatrixRotateY(e.rot.y * DEG2RAD));
                Vector3 a{e.pos.x, e.pos.y + 0.9f, e.pos.z}, b = Vector3Add(a, Vector3Scale(f, 0.9f));
                DrawLine3D(e.pos, a, e.color); DrawLine3D(a, b, e.color);
                Vector3 side = Vector3Transform({0.18f, 0, 0.25f}, MatrixRotateY(e.rot.y * DEG2RAD));
                DrawLine3D(b, Vector3Add(b, side), e.color); DrawLine3D(b, Vector3Add(b, {-side.x, 0, side.z}), e.color);
            }
            continue;
        }
        if (e.kind == Kind::Marker) {
            if (markers) { for (int a = 0; a < 3; ++a) { Vector3 d{a == 0 ? 0.3f : 0, a == 1 ? 0.3f : 0, a == 2 ? 0.3f : 0}; DrawLine3D(Vector3Subtract(e.pos, d), Vector3Add(e.pos, d), e.color); } }
            continue;
        }
        if (e.kind == Kind::Trigger) { if (markers) drawOutline(e, e.color); continue; }
        Matrix m = Scene::modelMatrix(e);
        const Mesh* mesh = &cube_;
        switch (e.kind) {
            case Kind::Sphere: mesh = &sphere_; break;
            case Kind::Cylinder: mesh = &cylinder_; m = MatrixMultiply(MatrixTranslate(0, -0.5f, 0), m); break;
            case Kind::Cone: mesh = &cone_; m = MatrixMultiply(MatrixTranslate(0, -0.5f, 0), m); break;
            case Kind::Plane: mesh = &plane_; break;
            case Kind::Mesh: if (!(mesh = meshFor(s, e.file))) continue; break;
            default: break;
        }
        mat_.maps[MATERIAL_MAP_ALBEDO].color = e.color;
        mat_.maps[MATERIAL_MAP_ALBEDO].texture = e.texture.empty() ? Texture2D{0, 0, 0, 0, 0} : textureFor(s, e.texture);
        mat_.params[0] = e.tileU; mat_.params[1] = e.tileV;
        DrawMesh(*mesh, mat_, m);
    }
}

void SceneRenderer::drawOutline(const Entity& e, Color c, const ObjMesh* model) {
    if (e.kind == Kind::Light || e.kind == Kind::Spawn || e.kind == Kind::Marker) { DrawSphereWires({e.pos.x, e.pos.y + (e.kind == Kind::Spawn ? 0.9f : 0.0f), e.pos.z}, 0.42f, 8, 12, c); return; }
    Matrix m = Scene::modelMatrix(e);
    Vector3 v[8];
    float h = e.kind == Kind::Plane ? 0.0f : 0.5f;
    float lo[3] = {-0.5f, -h, -0.5f}, hi[3] = {0.5f, h, 0.5f};
    if (e.kind == Kind::Mesh && model) for (int i = 0; i < 3; ++i) { lo[i] = model->lo[i]; hi[i] = model->hi[i]; }
    for (int i = 0; i < 8; ++i)
        v[i] = Vector3Transform({(i & 1) ? hi[0] : lo[0], (i & 2) ? hi[1] : lo[1], (i & 4) ? hi[2] : lo[2]}, m);
    for (int i = 0; i < 8; ++i)
        for (int b = 1; b < 8; b <<= 1)
            if (!(i & b)) DrawLine3D(v[i], v[i | b], c);
}

void SceneRenderer::drawGrid(float half, float step) {
    const float y = 0.004f;   // just above y=0 so floors do not z-fight with the lines
    for (float t = -half; t <= half + 1e-3f; t += step) {
        bool axis = std::fabs(t) < 1e-3f;
        Color c = axis ? Color{120, 120, 130, 255} : Color{70, 74, 86, 255};
        if (!axis) { DrawLine3D({t, y, -half}, {t, y, half}, c); DrawLine3D({-half, y, t}, {half, y, t}, c); }
    }
    DrawLine3D({-half, y, 0}, {half, y, 0}, {200, 70, 70, 255});     // X axis
    DrawLine3D({0, y, -half}, {0, y, half}, {70, 110, 220, 255});    // Z axis
    DrawLine3D({0, 0, 0}, {0, half * 0.5f, 0}, {90, 200, 90, 255}); // Y axis
}

} // namespace foundry::scene
