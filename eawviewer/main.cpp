// eawviewer: browse an Empire at War / Forces of Corruption install (and mods such as Thrawn's Revenge) on Foundry.
// Mounts the game's data the way the game does, loads every object type, and renders a type's .alo model with its
// textures, faction colour, hardpoints and proxies. This is the first piece of a replacement engine, not a game.
//
//   eawviewer.exe [--steam <Steam folder>] [--workshop <id>]... [--mod <dir>]...
//                 [--object <type>] [--model <path.alo>] [--lang English]
//                 [--frames N --screenshot out.png] [--yaw degrees] [--pitch degrees]
//                 [--fleet N [--no-instancing]]   fleet test: N copies of the model, timings printed at exit
// Game data comes only from a verified Steam install of Empire at War (see engine/eaw/SteamInstall.hpp); without one
// the window shows what was checked and why it failed. Mouse: left-drag orbits, wheel zooms.
#include "compat/raylib.hpp"
#include "ui/rlImGui.hpp"
#include "eaw_shader_strings.hpp"
#include "eaw/Alo.hpp"
#include "eaw/Common.hpp"
#include "eaw/Dds.hpp"
#include "eaw/FileSystem.hpp"
#include "eaw/GameObjects.hpp"
#include "eaw/SteamInstall.hpp"
#include "eaw/TextDb.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using namespace foundry::compat;
namespace eaw = foundry::eaw;
using Clock = std::chrono::steady_clock;

namespace {

enum class Blend { Opaque, AlphaTest, Additive, Alpha };

struct Part {
    Mesh mesh{};
    Texture2D tex{};
    Blend blend = Blend::Opaque;
    bool colorize = false, hiddenMesh = false, shadow = false;
    std::string meshName, shader;
};

struct Marker { Vector3 pos; std::string name; bool proxy; };

struct LoadedModel {
    std::string path, source, error;
    eaw::AloModel alo;
    std::vector<Part> parts;
    std::vector<Marker> markers;
    std::vector<std::string> missingTextures;
    Vector3 center{}, size{};
    float radius = 1;
    double loadMs = 0;
};

// Game space is Z-up; Foundry is Y-up. Swapping Y and Z is a reflection, which also turns the
// game's clockwise front faces into counter-clockwise ones. (Handedness is unverified against the
// game, so the viewer draws both faces and offers "Mirror X".)
Vector3 toView(const std::array<float, 3>& p) { return {p[0], p[2], p[1]}; }

class TextureCache {
public:
    explicit TextureCache(const eaw::FileSystem& fs) : fs_(fs) {}
    ~TextureCache() { clear(); }
    void clear() {
        for (auto& [k, t] : cache_) if (t.id && t.id != white_.id) UnloadTexture(t);
        cache_.clear();
        if (white_.id) UnloadTexture(white_);
        white_ = {};
    }
    Texture2D white() {
        if (!white_.id) { Image img = GenImageColor(1, 1, WHITE); white_ = LoadTextureFromImage(img); UnloadImage(img); }
        return white_;
    }
    // The model names "<x>.tga"; the game prefers "<x>.dds" from Data\Art\Textures.
    Texture2D get(const std::string& name, bool* found) {
        *found = true;
        if (name.empty()) return white();
        std::string key = eaw::toUpper(name);
        if (auto it = cache_.find(key); it != cache_.end()) { *found = it->second.id != white().id; return it->second; }
        Texture2D t = load(name);
        if (!t.id) { t = white(); *found = false; }
        cache_[key] = t;
        return t;
    }
    size_t count() const { return cache_.size(); }

private:
    Texture2D load(const std::string& name) {
        std::string base = std::string(eaw::fileName(name));
        std::vector<std::string> candidates = {"Data\\Art\\Textures\\" + eaw::replaceExtension(base, ".dds"), "Data\\Art\\Textures\\" + base,
                                               eaw::replaceExtension(name, ".dds"), name};
        std::vector<uint8_t> bytes;
        for (const std::string& c : candidates) {
            if (!fs_.read(c, bytes)) continue;
            eaw::DdsImage dds;
            if (eaw::parseDds(bytes, dds)) {
                std::vector<uint8_t> px = eaw::ddsToRgba8(dds, 0);
                Image img{px.data(), dds.width, dds.height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                Texture2D t = LoadTextureFromImage(img);
                GenTextureMipmaps(&t);
                SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
                return t;
            }
            Image img = LoadImageFromMemory(".tga", bytes.data(), int(bytes.size()));
            if (img.data) {
                Texture2D t = LoadTextureFromImage(img);
                UnloadImage(img);
                GenTextureMipmaps(&t);
                SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
                return t;
            }
        }
        return {};
    }
    const eaw::FileSystem& fs_;
    std::map<std::string, Texture2D> cache_;
    Texture2D white_{};
};

Blend classify(const std::string& shader, bool* colorize, bool* shadow) {
    std::string s = eaw::toLower(shader);
    *colorize = s.find("colorize") != std::string::npos;
    *shadow = s.find("shadow") != std::string::npos;
    if (s.find("additive") != std::string::npos || s.find("glow") != std::string::npos) return Blend::Additive;
    if (s.find("alpha") != std::string::npos) return Blend::Alpha;
    return Blend::Opaque;
}

void unloadModel(LoadedModel& m) {
    for (Part& p : m.parts) UnloadMesh(p.mesh);
    m = {};
}

LoadedModel loadModel(const eaw::FileSystem& fs, TextureCache& tex, const std::string& path) {
    LoadedModel lm;
    auto t0 = Clock::now();
    lm.path = path;
    std::vector<uint8_t> bytes;
    if (!fs.read(path, bytes)) { lm.error = "file not found: " + path; return lm; }
    lm.source = fs.describe(path);
    if (!eaw::parseAlo(bytes, lm.alo, &lm.error)) return lm;
    if (lm.alo.isParticleSystem && lm.alo.meshes.empty()) { lm.error = "particle system (not rendered yet)"; return lm; }

    Vector3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (const eaw::AloMesh& mesh : lm.alo.meshes) {
        eaw::Mat34 xf = (mesh.bone >= 0 && size_t(mesh.bone) < lm.alo.bones.size()) ? lm.alo.bones[size_t(mesh.bone)].world : eaw::mat34Identity();
        for (const eaw::AloSubMesh& sm : mesh.subMeshes) {
            if (sm.indices.empty() || sm.vertices.empty()) continue;
            Part part;
            part.meshName = mesh.name;
            part.shader = sm.material.shader;
            part.hiddenMesh = mesh.hidden;
            part.blend = classify(sm.material.shader, &part.colorize, &part.shadow);
            bool found = true;
            part.tex = tex.get(sm.material.baseTexture(), &found);
            if (!found) lm.missingTextures.push_back(sm.material.baseTexture());

            // Unindexed triangle list, transformed into model space.
            int n = int(sm.indices.size());
            Mesh& m = part.mesh;
            m.vertexCount = n;
            m.triangleCount = n / 3;
            m.vertices = static_cast<float*>(MemAlloc(unsigned(n * 3 * 4)));
            m.normals = static_cast<float*>(MemAlloc(unsigned(n * 3 * 4)));
            m.texcoords = static_cast<float*>(MemAlloc(unsigned(n * 2 * 4)));
            m.colors = static_cast<unsigned char*>(MemAlloc(unsigned(n * 4)));
            for (int k = 0; k < n; ++k) {
                const eaw::AloVertex& v = sm.vertices[sm.indices[size_t(k)]];
                Vector3 p = toView(eaw::mat34Point(xf, v.pos));
                Vector3 nn = Vector3Normalize(toView(eaw::mat34Dir(xf, v.normal)));
                m.vertices[k * 3] = p.x; m.vertices[k * 3 + 1] = p.y; m.vertices[k * 3 + 2] = p.z;
                m.normals[k * 3] = nn.x; m.normals[k * 3 + 1] = nn.y; m.normals[k * 3 + 2] = nn.z;
                m.texcoords[k * 2] = v.uv[0]; m.texcoords[k * 2 + 1] = v.uv[1];
                for (int c = 0; c < 4; ++c) m.colors[k * 4 + c] = (unsigned char)(std::clamp(v.color[c], 0.0f, 1.0f) * 255.0f + 0.5f);
                if (!part.shadow && !part.hiddenMesh) { lo = Vector3Min(lo, p); hi = Vector3Max(hi, p); }
            }
            UploadMesh(&m, false);
            lm.parts.push_back(std::move(part));
        }
    }
    for (const eaw::AloBone& b : lm.alo.bones) {
        std::string up = eaw::toUpper(b.name);
        if (up.rfind("HP_", 0) == 0 || up.rfind("HARDPOINT", 0) == 0)
            lm.markers.push_back({toView({b.world[3], b.world[7], b.world[11]}), b.name, false});
    }
    for (const eaw::AloProxy& p : lm.alo.proxies)
        if (p.bone >= 0 && size_t(p.bone) < lm.alo.bones.size()) {
            const eaw::Mat34& w = lm.alo.bones[size_t(p.bone)].world;
            lm.markers.push_back({toView({w[3], w[7], w[11]}), p.name, true});
        }
    if (lo.x > hi.x) lo = hi = {};
    lm.center = Vector3Scale(Vector3Add(lo, hi), 0.5f);
    lm.size = Vector3Subtract(hi, lo);
    lm.radius = std::max(0.001f, Vector3Length(lm.size) * 0.5f);
    lm.loadMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    return lm;
}

struct Args {
    eaw::LaunchRequest launch;
    std::string object, model, shot, lang = "English";
    int frames = -1, fleet = 0;
    bool instancing = true;
    float yaw = 35, pitch = 22;
};

}  // namespace

int main(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        std::string s = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (s == "--steam") a.launch.steamHint = next();
        else if (s == "--workshop") a.launch.mods.push_back({true, next()});
        else if (s == "--mod") a.launch.mods.push_back({false, next()});
        else if (s == "--object") a.object = next();
        else if (s == "--model") a.model = next();
        else if (s == "--lang") a.lang = next();
        else if (s == "--frames") a.frames = std::atoi(next().c_str());
        else if (s == "--screenshot") a.shot = next();
        else if (s == "--yaw") a.yaw = float(std::atof(next().c_str()));
        else if (s == "--pitch") a.pitch = float(std::atof(next().c_str()));
        else if (s == "--fleet") a.fleet = std::atoi(next().c_str());
        else if (s == "--no-instancing") a.instancing = false;
    }

    // ---- data ----
    eaw::FileSystem fs;
    eaw::SteamGame game;
    std::string launchMessage;
    const bool ready = eaw::mountGame(a.launch, fs, game, launchMessage);
    std::printf("%s", ready ? game.report().c_str() : launchMessage.c_str());
    eaw::GameObjectDb db;
    bool haveDb = ready && db.load(fs);
    eaw::TextDb text;
    { std::vector<uint8_t> b; if (fs.read("Data\\Text\\MasterTextFile_" + a.lang + ".dat", b)) text.parse(b); }
    std::printf("mounted %zu roots: %zu MEGs, %zu loose files in %.3fs; %zu object types in %.3fs (%d threads); %zu strings\n",
                fs.roots().size(), fs.stats().megArchives, fs.stats().looseFiles, fs.stats().mountSeconds, db.all().size(),
                db.report().readSeconds + db.report().parseSeconds + db.report().resolveSeconds, db.report().threads, text.size());

    // Types that name a model, sorted by name.
    std::vector<const eaw::GameObjectType*> withModel;
    for (const auto& t : db.all()) if (!eaw::GameObjectDb::modelPath(*t).empty()) withModel.push_back(t.get());
    std::sort(withModel.begin(), withModel.end(), [](auto* x, auto* y) { return eaw::toUpper(x->name) < eaw::toUpper(y->name); });
    std::vector<std::string> allModels = fs.list("DATA\\ART\\MODELS\\*.ALO");

    // ---- window ----
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE);
    InitWindow(1440, 860, "Foundry EaW viewer");
    rlImGuiSetup(true);
    Shader shader = LoadShaderFromMemory(EAW_MESH_VS, EAW_MESH_FS);
    if (!shader.id) { std::fprintf(stderr, "eaw mesh shader was not ported (run tools/shaders.py build)\n"); return 1; }
    int locTeam = GetShaderLocation(shader, "teamColor"), locFlags = GetShaderLocation(shader, "matFlags");
    int locView = GetShaderLocation(shader, "viewPos"), locSun = GetShaderLocation(shader, "sunDir");
    Material mat = LoadMaterialDefault();
    mat.shader = shader;
    Shader shaderInst = LoadShaderFromMemory(EAW_MESH_INST_VS, EAW_MESH_INST_FS);
    if (!shaderInst.id) { std::fprintf(stderr, "eaw instanced mesh shader was not ported (run tools/shaders.py build)\n"); return 1; }
    int locFlagsI = GetShaderLocation(shaderInst, "matFlags"), locViewI = GetShaderLocation(shaderInst, "viewPos");
    int locSunI = GetShaderLocation(shaderInst, "sunDir");
    Material matInst = LoadMaterialDefault();
    matInst.shader = shaderInst;

    TextureCache textures(fs);
    LoadedModel model;
    const eaw::GameObjectType* selected = nullptr;
    auto select = [&](const eaw::GameObjectType* t, const std::string& path) {
        unloadModel(model);
        selected = t;
        model = loadModel(fs, textures, path);
        if (!model.error.empty()) std::printf("load %s: %s\n", path.c_str(), model.error.c_str());
        else std::printf("loaded %s: %zu meshes, %zu triangles, %zu bones, %.1f ms%s\n", path.c_str(), model.alo.meshes.size(),
                         model.alo.triangleCount(), model.alo.bones.size(), model.loadMs, model.missingTextures.empty() ? "" : " (missing textures)");
    };
    if (!a.object.empty()) {
        if (const eaw::GameObjectType* t = db.find(a.object)) select(t, eaw::GameObjectDb::modelPath(*t));
        else std::printf("no object type named %s\n", a.object.c_str());
    } else if (!a.model.empty()) {
        select(nullptr, fs.exists(a.model) ? a.model : "Data\\Art\\Models\\" + a.model);
    }

    // ---- view state ----
    float yaw = a.yaw * DEG2RAD, pitch = a.pitch * DEG2RAD, zoom = 2.4f;
    float team[3] = {0.25f, 0.45f, 0.95f};
    bool showHidden = false, showShadow = false, showMarkers = true, mirror = false, spin = false, labels = true;
    char filter[128] = "";
    int tab = 0;
    std::vector<int> filtered;
    std::string lastFilter = "\x01";
    std::vector<std::string> filteredModels;

    int fleet = a.fleet;
    bool instancing = a.instancing;
    std::vector<Matrix> fleetXf;
    std::vector<Color> fleetCol;
    struct { double submitMs = 0, recordMs = 0, frameMs = 0; long draws = 0; int frames = 0, recFrames = 0; } stats;
    auto resetStats = [&] { stats = {}; };

    int frame = 0;
    float spinAngle = 0;
    while (!WindowShouldClose() && (a.frames < 0 || frame < a.frames)) {
        if (!a.shot.empty() && frame == (a.frames > 0 ? a.frames - 1 : 10)) TakeScreenshot(a.shot.c_str());
        ImGuiIO* io = nullptr;
        bool uiMouse = frame > 0 && ImGui::GetCurrentContext() && (io = &ImGui::GetIO()) && io->WantCaptureMouse;
        if (!uiMouse) {
            if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) { Vector2 d = GetMouseDelta(); yaw -= d.x * 0.008f; pitch += d.y * 0.008f; }
            zoom *= std::pow(0.9f, GetMouseWheelMove());
        }
        pitch = std::clamp(pitch, -1.5f, 1.5f);
        zoom = std::clamp(zoom, 0.3f, 20.0f);
        if (spin) spinAngle += GetFrameTime() * 0.4f;

        // Single model: scaled to a radius of 10 units so ships of any size fit the camera's clip range.
        // Fleet: every ship scaled to radius 1, two factions in facing blocks.
        const bool fleetMode = fleet > 0 && !model.parts.empty();
        const float R = 10.0f, s = R / model.radius;
        Matrix xf = MatrixMultiply(MatrixTranslate(-model.center.x, -model.center.y, -model.center.z),
                                   MatrixMultiply(MatrixScale(mirror ? -s : s, s, s), MatrixRotateY(spinAngle)));
        float dist = R * zoom * 1.6f;
        if (fleetMode) {
            int side = int(std::ceil(std::sqrt(float(fleet))));
            float spacing = 2.6f, sf = 1.0f / model.radius, t = float(frame) * 0.03f;
            fleetXf.resize(size_t(fleet));
            fleetCol.resize(size_t(fleet));
            Color teamA{(unsigned char)(team[0] * 255), (unsigned char)(team[1] * 255), (unsigned char)(team[2] * 255), 255}, teamB{220, 50, 40, 255};
            for (int i = 0; i < fleet; ++i) {
                int gx = i % side, gz = i / side;
                bool b = gx >= side / 2;   // right half is the other faction, turned to face the left half
                float x = (float(gx) - float(side - 1) * 0.5f) * spacing + (b ? spacing : -spacing);
                float z = (float(gz) - float(side - 1) * 0.5f) * spacing;
                float y = 0.6f * std::sin(float(i) * 12.9898f) + 0.15f * std::sin(t + float(i));   // stacked a little, bobbing
                fleetXf[size_t(i)] = MatrixMultiply(MatrixTranslate(-model.center.x, -model.center.y, -model.center.z),
                                     MatrixMultiply(MatrixScale(mirror ? -sf : sf, sf, sf),
                                     MatrixMultiply(MatrixRotateY(b ? PI : 0.0f), MatrixTranslate(x, y, z))));
                fleetCol[size_t(i)] = b ? teamB : teamA;
            }
            dist = (float(side) * spacing * 0.75f + 6.0f) * zoom * 0.6f;
        }
        Vector3 eye{std::cos(pitch) * std::sin(yaw) * dist, std::sin(pitch) * dist, std::cos(pitch) * std::cos(yaw) * dist};
        Camera3D cam{eye, {0, 0, 0}, {0, 1, 0}, 45, CAMERA_PERSPECTIVE};

        BeginDrawing();
        ClearBackground({14, 16, 24, 255});
        BeginMode3D(cam);
        if (!fleetMode) DrawGrid(20, 2.0f);
        float teamV[4] = {team[0], team[1], team[2], 1};
        float sun[3] = {-0.45f, -0.75f, -0.5f};
        float view[3] = {eye.x, eye.y, eye.z};
        SetShaderValue(shader, locTeam, teamV, SHADER_UNIFORM_VEC4);
        SetShaderValue(shader, locSun, sun, SHADER_UNIFORM_VEC3);
        SetShaderValue(shader, locView, view, SHADER_UNIFORM_VEC3);
        SetShaderValue(shaderInst, locSunI, sun, SHADER_UNIFORM_VEC3);
        SetShaderValue(shaderInst, locViewI, view, SHADER_UNIFORM_VEC3);
        rlDisableBackfaceCulling();
        auto submitStart = Clock::now();
        // Opaque first, then alpha, then additive without depth writes.
        for (Blend pass : {Blend::Opaque, Blend::Alpha, Blend::Additive}) {
            if (pass == Blend::Alpha) BeginBlendMode(BLEND_ALPHA);
            if (pass == Blend::Additive) { BeginBlendMode(BLEND_ADDITIVE); rlDisableDepthMask(); }
            for (const Part& p : model.parts) {
                if (p.blend != pass || (p.shadow && !showShadow) || (p.hiddenMesh && !showHidden)) continue;
                float flags[4] = {p.colorize ? 1.0f : 0.0f, pass == Blend::Alpha ? 1.0f : 0.0f, pass == Blend::Additive ? 1.0f : 0.0f,
                                  pass == Blend::Alpha ? 1.0f : 0.0f};
                Color tint = p.shadow ? Color{40, 40, 40, 120} : WHITE;
                if (!fleetMode) {
                    SetShaderValue(shader, locFlags, flags, SHADER_UNIFORM_VEC4);
                    mat.maps[MATERIAL_MAP_ALBEDO].texture = p.tex;
                    mat.maps[MATERIAL_MAP_ALBEDO].color = tint;
                    DrawMesh(p.mesh, mat, xf);
                } else if (instancing) {   // one draw per part for the whole fleet
                    SetShaderValue(shaderInst, locFlagsI, flags, SHADER_UNIFORM_VEC4);
                    matInst.maps[MATERIAL_MAP_ALBEDO].texture = p.tex;
                    matInst.maps[MATERIAL_MAP_ALBEDO].color = tint;
                    DrawMeshInstancedColors(p.mesh, matInst, fleetXf.data(), fleetCol.data(), fleet);
                } else {                   // one draw per part per ship, as the original engine does
                    SetShaderValue(shader, locFlags, flags, SHADER_UNIFORM_VEC4);
                    mat.maps[MATERIAL_MAP_ALBEDO].texture = p.tex;
                    mat.maps[MATERIAL_MAP_ALBEDO].color = tint;
                    for (int i = 0; i < fleet; ++i) {
                        Color c = fleetCol[size_t(i)];
                        float tc[4] = {c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, 1};
                        SetShaderValue(shader, locTeam, tc, SHADER_UNIFORM_VEC4);
                        DrawMesh(p.mesh, mat, fleetXf[size_t(i)]);
                    }
                }
            }
            if (pass != Blend::Opaque) { EndBlendMode(); }
            if (pass == Blend::Additive) rlEnableDepthMask();
        }
        double submitMs = std::chrono::duration<double, std::milli>(Clock::now() - submitStart).count();
        if (frame >= 5) { stats.submitMs += submitMs; ++stats.frames; }
        rlEnableBackfaceCulling();
        if (showMarkers && !fleetMode)
            for (const Marker& m : model.markers) DrawSphere(Vector3Transform(m.pos, xf), 0.18f, m.proxy ? Color{255, 170, 40, 255} : Color{80, 255, 120, 255});
        EndMode3D();
        if (showMarkers && labels && !fleetMode)
            for (const Marker& m : model.markers) {
                Vector2 p = GetWorldToScreen(Vector3Transform(m.pos, xf), cam);
                DrawText(m.name.c_str(), int(p.x) + 6, int(p.y) - 6, 10, m.proxy ? Color{255, 200, 120, 255} : Color{150, 255, 170, 255});
            }

        // ---- UI ----
        rlImGuiBegin();
        ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_Once);
        ImGui::SetNextWindowSize(ImVec2(360, float(GetScreenHeight() - 20)), ImGuiCond_Once);
        if (ImGui::Begin("Browse")) {
            if (!ready) {
                ImGui::TextColored(ImVec4(1, 0.45f, 0.4f, 1), "No verified Empire at War install");
                ImGui::TextWrapped("%s", launchMessage.c_str());
                ImGui::TextWrapped("Pass the Steam folder with --steam <path> if it is not in the default place.");
            }
            ImGui::InputTextWithHint("##filter", "filter (e.g. *destroyer*)", filter, sizeof filter);
            if (ImGui::BeginTabBar("src")) {
                if (ImGui::BeginTabItem("Object types")) { tab = 0; ImGui::EndTabItem(); }
                if (ImGui::BeginTabItem("Model files")) { tab = 1; ImGui::EndTabItem(); }
                ImGui::EndTabBar();
            }
            std::string f = eaw::toUpper(filter);
            if (f != lastFilter) {
                lastFilter = f;
                std::string pat = f.empty() ? "*" : (f.find('*') == std::string::npos && f.find('?') == std::string::npos ? "*" + f + "*" : f);
                filtered.clear();
                for (size_t k = 0; k < withModel.size(); ++k) if (eaw::wildcardMatch(pat, eaw::toUpper(withModel[k]->name))) filtered.push_back(int(k));
                filteredModels.clear();
                for (const std::string& m : allModels) if (eaw::wildcardMatch(pat, m)) filteredModels.push_back(m);
            }
            ImGui::TextDisabled("%zu of %zu", tab == 0 ? filtered.size() : filteredModels.size(), tab == 0 ? withModel.size() : allModels.size());
            ImGui::BeginChild("list");
            ImGuiListClipper clip;
            clip.Begin(int(tab == 0 ? filtered.size() : filteredModels.size()));
            while (clip.Step())
                for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r) {
                    if (tab == 0) {
                        const eaw::GameObjectType* t = withModel[size_t(filtered[size_t(r)])];
                        if (ImGui::Selectable(t->name.c_str(), t == selected)) select(t, eaw::GameObjectDb::modelPath(*t));
                    } else {
                        const std::string& m = filteredModels[size_t(r)];
                        if (ImGui::Selectable(std::string(eaw::fileName(m)).c_str(), m == eaw::normalizePath(model.path))) select(nullptr, m);
                    }
                }
            ImGui::EndChild();
        }
        ImGui::End();

        ImGui::SetNextWindowPos(ImVec2(float(GetScreenWidth() - 400), 10), ImGuiCond_Once);
        ImGui::SetNextWindowSize(ImVec2(390, 470), ImGuiCond_Once);
        if (ImGui::Begin("Details")) {
            if (selected) {
                std::string_view tid = eaw::trim(selected->get("Text_ID"));
                ImGui::TextColored(ImVec4(1, 0.85f, 0.4f, 1), "%s", tid.empty() ? selected->name.c_str() : text.get(tid).c_str());
                ImGui::Text("%s <%s>", selected->name.c_str(), selected->category.c_str());
                ImGui::TextDisabled("%s", selected->file.c_str());
                for (const eaw::GameObjectType* b = selected->base; b; b = b->base) ImGui::Text("variant of %s", b->name.c_str());
                const char* keys[] = {"Tactical_Health", "Shield_Points", "Max_Speed", "Build_Cost_Credits", "Population_Value"};
                for (const char* k : keys) if (auto v = selected->get(k); !v.empty()) ImGui::Text("%-20s %.*s", k, int(v.size()), v.data());
                ImGui::Separator();
            }
            if (!model.path.empty()) {
                ImGui::TextWrapped("%s", model.source.empty() ? model.path.c_str() : model.source.c_str());
                if (!model.error.empty()) ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "%s", model.error.c_str());
                else {
                    ImGui::Text("%zu meshes, %zu triangles, %zu bones, %zu proxies", model.alo.meshes.size(), model.alo.triangleCount(),
                                model.alo.bones.size(), model.alo.proxies.size());
                    ImGui::Text("size %.0f x %.0f x %.0f units, loaded in %.1f ms", model.size.x, model.size.z, model.size.y, model.loadMs);
                    for (const std::string& t : model.missingTextures) ImGui::TextColored(ImVec4(1, 0.6f, 0.3f, 1), "missing texture %s", t.c_str());
                    if (ImGui::TreeNode("Meshes")) {
                        for (const Part& p : model.parts)
                            ImGui::BulletText("%s  %s%s%s", p.meshName.c_str(), p.shader.c_str(), p.hiddenMesh ? " (hidden)" : "", p.shadow ? " (shadow)" : "");
                        ImGui::TreePop();
                    }
                    if (!model.alo.warnings.empty() && ImGui::TreeNode("Warnings")) {
                        for (const std::string& w : model.alo.warnings) ImGui::BulletText("%s", w.c_str());
                        ImGui::TreePop();
                    }
                }
            }
            ImGui::SeparatorText("View");
            ImGui::ColorEdit3("Faction colour", team);
            ImGui::Checkbox("Hardpoints/proxies", &showMarkers); ImGui::SameLine(); ImGui::Checkbox("Labels", &labels);
            ImGui::Checkbox("Hidden meshes", &showHidden); ImGui::SameLine(); ImGui::Checkbox("Shadow meshes", &showShadow);
            ImGui::Checkbox("Mirror X", &mirror); ImGui::SameLine(); ImGui::Checkbox("Spin", &spin);
            ImGui::SeparatorText("Fleet test");
            if (ImGui::SliderInt("Ships", &fleet, 0, 5000)) resetStats();
            if (ImGui::Checkbox("GPU instancing", &instancing)) resetStats();
            if (stats.frames > 0 && stats.recFrames > 0) {
                ImGui::Text("draw submit %.2f ms, Vulkan record %.2f ms", stats.submitMs / stats.frames, stats.recordMs / stats.recFrames);
                ImGui::Text("%.0f draws/frame, frame %.1f ms", double(stats.draws) / stats.recFrames, stats.frameMs / stats.recFrames);
            }
            ImGui::SeparatorText("Data");
            ImGui::Text("%zu MEGs, %zu loose files, mounted in %.2fs", fs.stats().megArchives, fs.stats().looseFiles, fs.stats().mountSeconds);
            if (haveDb)
                ImGui::Text("%zu types (%zu with models) in %.2fs on %d threads", db.all().size(), withModel.size(),
                            db.report().readSeconds + db.report().parseSeconds + db.report().resolveSeconds, db.report().threads);
            ImGui::Text("%zu textures cached, %.0f fps", textures.count(), double(ImGui::GetIO().Framerate));
        }
        ImGui::End();
        rlImGuiEnd();
        EndDrawing();
        if (frame >= 6) {   // the renderer's numbers describe the frame that just ended
            stats.recordMs += GetLastFrameRecordMs(); stats.draws += GetLastFrameDrawCount(); stats.frameMs += GetFrameTime() * 1000.0; ++stats.recFrames;
        }
        ++frame;
    }
    if (fleet > 0 && stats.frames > 0 && stats.recFrames > 0)
        std::printf("fleet %d ships (model has %zu mesh parts), %s: %.0f draws/frame, draw submit %.3f ms, Vulkan record %.3f ms, frame %.1f ms (%d frames)\n",
                    fleet, model.parts.size(), instancing ? "instanced" : "one draw per ship", double(stats.draws) / stats.recFrames,
                    stats.submitMs / stats.frames, stats.recordMs / stats.recFrames, stats.frameMs / stats.recFrames, stats.frames);
    unloadModel(model);
    textures.clear();
    UnloadMaterial(mat);   // frees the map array; the shader is unloaded below
    UnloadMaterial(matInst);
    UnloadShader(shaderInst);
    UnloadShader(shader);
    rlImGuiShutdown();
    CloseWindow();
    return 0;
}
