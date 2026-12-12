#pragma once
// Front end shared declarations: procedural models, the 3D scene and the HUD, all on Foundry's raylib-style API.
// Rendering is camera-relative (the world is translated so the eye sits at the origin) so that a 40 km scene keeps
// full float precision near the viewer.
#include "compat/raylib.hpp"
#include "Mission.hpp"
#include <array>
#include <string>
#include <vector>

using namespace foundry::compat;

namespace gfx {

using pac::V3;
using pac::Quat;

inline Vector3 vv(V3 v) { return {v.x, v.y, v.z}; }
inline Color rgb(V3 c, float a = 1) {
    auto f = [](float x) { return (unsigned char)(pac::clampf(x, 0, 1) * 255.0f + 0.5f); };
    return {f(c.x), f(c.y), f(c.z), f(a)};
}
inline Color mix(Color a, Color b, float t) { return ColorLerp(a, b, t); }

// Triangle soup builder: positions, per-vertex normals (zero = unlit) and colours. build() hands the arrays to a
// compat Mesh (owned by the mesh afterwards); view() wraps the builder's own storage for per-frame geometry.
struct MeshB {
    std::vector<float> pos, nrm;
    std::vector<unsigned char> col;
    void vert(V3 p, V3 n, Color c) {
        pos.insert(pos.end(), {p.x, p.y, p.z});
        nrm.insert(nrm.end(), {n.x, n.y, n.z});
        col.insert(col.end(), {c.r, c.g, c.b, c.a});
    }
    void tri(V3 a, V3 b, V3 c, Color k);                       // flat-shaded
    void triN(V3 a, V3 b, V3 c, V3 na, V3 nb, V3 nc, Color k); // smooth
    void triU(V3 a, V3 b, V3 c, Color ka, Color kb, Color kc); // unlit, per-vertex colour
    void quad(V3 a, V3 b, V3 c, V3 d, Color k) { tri(a, b, c, k); tri(a, c, d, k); }
    void box(V3 lo, V3 hi, Color k);
    void boxAt(V3 c, V3 half, V3 ax, V3 ay, V3 az, Color k);   // oriented box (axes are unit vectors)
    void cylinder(V3 a, V3 b, float ra, float rb, int seg, Color k, bool caps = true);
    void disc(V3 c, V3 n, float r, int seg, Color k, float offset = 0);
    size_t tris() const { return pos.size() / 9; }
    bool empty() const { return pos.empty(); }
    void clear() { pos.clear(); nrm.clear(); col.clear(); }
    Mesh build() const;
    Mesh view() { Mesh m{}; m.vertexCount = int(pos.size() / 3); m.triangleCount = m.vertexCount / 3;
                  m.vertices = pos.data(); m.normals = nrm.data(); m.colors = col.data(); return m; }
};

// ---------------- aircraft models ----------------
enum class Anim : uint8_t { None, AileronL, AileronR, Elevator, Rudder, FlapL, FlapR, GearL, GearR, TailGear, Hook, Prop,
                            PropDisc, DiveBrake, Bomb, Glass, PilotHead, GunnerHead, GunnerGun };
struct Piece { Mesh mesh{}; int part = -1; Anim anim = Anim::None; V3 pivot{}, axis{0, 0, 1}; };
struct AircraftModel {
    std::vector<Piece> pieces;
    V3 partCenter[pac::P_COUNT]{};
};
const AircraftModel& aircraftModel(pac::Type t);

// ---------------- ship models ----------------
struct ShipModel { Mesh hull{}; };
const ShipModel& shipModel(bool carrier);

// ---------------- sky / clouds ----------------
struct Sky {
    V3 sunDir{};          // toward the sun
    Color zenith{}, horizon{}, fog{};
    float fogDensity = 0;
};
Sky& sky();
struct CloudPuff { V3 pos; float r; float shade; };
const std::vector<CloudPuff>& clouds();
void buildModels();

// ---------------- camera ----------------
enum class View : uint8_t { Cockpit, Chase, Orbit, Padlock, Tower, FlyBy, Other, COUNT };
const char* viewName(View v);
struct CameraState {
    View view = View::Chase;
    V3 eye{}, fwd{1, 0, 0}, up{0, 1, 0};
    float fovy = 60;
    // free-look / orbit
    float yaw = 0, pitch = 0, dist = 22, headYaw = 0, headPitch = 0;
    V3 smoothEye{}; bool smoothInit = false;
    V3 flyByPoint{}; bool flyByValid = false;
    int otherIdx = -1, padlockTarget = -1;
    float shake = 0;
};

// ---------------- render-side particles ----------------
struct Puff { V3 pos, vel; float age, life, size0, size1; Color c0, c1; bool glow; };
struct RenderState {
    std::vector<Puff> puffs;
    std::vector<float> emitTimer;   // per aircraft
    float lastTime = -1;
    bool labels = true;
};

void updateParticles(RenderState& rs, const pac::World& w, float dt);
void updateCamera(CameraState& cam, const pac::World& w, float dt);
float renderScene(const pac::World& w, const CameraState& cam, const RenderState& rs);   // returns how deep the eye is inside a cloud (0..1)

// ---------------- HUD ----------------
struct HudState {
    bool damagePanel = false, help = false, paused = false, labels = true;
    float inCloud = 0;
    bool mouseStick = false; float stickX = 0, stickY = 0;
    int timeScale = 1;
    float bailConfirm = 0;
    std::string flash; float flashTime = 0;
};
void drawHud(const pac::World& w, const pac::Mission& m, const CameraState& cam, const HudState& hs);
void drawMenu(int selected, float t);
void drawDebrief(const pac::World& w, const pac::Mission& m);
// screen projection with the scene's camera (returns false when behind the eye)
bool project(const CameraState& cam, V3 world, Vector2& out);

} // namespace gfx
