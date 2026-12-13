#pragma once
// The 3D scene: sky and sun, the ocean, cumulus, the Blender-built aircraft and ships (posed from the simulation
// every frame, control surfaces, gear, flaps, hook and prop animated, parts hidden as they are shot away, the
// pieces tumbling as debris), smoke / fire / flak / splashes / tracers as camera-facing sprites, wakes, parachutes,
// stores in flight, the LSO and the arresting wire paying out.
//
// Floating origin: the camera sits at the Godot origin and everything is placed relative to the eye, so a
// 100 km battle keeps full float precision near the viewer.
#include "Common.hpp"

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>
#include <godot_cpp/classes/mesh.hpp>
#include <godot_cpp/classes/immediate_mesh.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/multi_mesh.hpp>
#include <godot_cpp/classes/multi_mesh_instance3d.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/classes/packed_scene.hpp>
#include <godot_cpp/classes/standard_material3d.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>

#include <array>
#include <vector>

namespace fd {

// Nodes of an aircraft model the game moves or hides (names as the Blender builder writes them).
enum AcNode : int {
    N_PROP, N_PROPDISC, N_AIL_L, N_AIL_R, N_ELEV_L, N_ELEV_R, N_RUDDER,
    N_FLAP_IN_L, N_FLAP_OUT_L, N_FLAP_IN_R, N_FLAP_OUT_R,
    N_DB_IN_L, N_DB_OUT_L, N_DB_IN_R, N_DB_OUT_R,
    N_GEAR_L, N_GEAR_R, N_HOOK, N_STORE, N_CANOPY, N_CANOPY_FRAME, N_CREW, N_GUNNER_GUN, N_TAILWHEEL,
    N_WING_IN_L, N_WING_OUT_L, N_WING_IN_R, N_WING_OUT_R, N_FUS, N_FUS_AFT, N_STAB_L, N_STAB_R, N_FIN, N_ENGINE,
    N_COUNT
};

struct AircraftView {
    godot::Node3D* root = nullptr;
    pac::Type type{};
    std::array<godot::Node3D*, N_COUNT> n{};
    std::array<godot::Transform3D, N_COUNT> rest{};
    std::array<int8_t, N_COUNT> shown{};       // cached visibility (-1 unknown)
    std::array<int8_t, N_COUNT> dark{};        // cached damage-darkening level
};

struct ShipView {
    godot::Node3D* root = nullptr;
    std::vector<godot::Node3D*> wires;
    godot::Node3D* barrier = nullptr;
    std::vector<godot::Node3D*> turrets;           // main-battery gunhouses, trained by the simulation
    std::vector<godot::Transform3D> turretRest;
    int8_t dark = -1;
};

// A truck, tank, gun emplacement or building on an island (infantry are drawn as multimeshes instead).
struct UnitView {
    godot::Node3D* root = nullptr;
    godot::Node3D* turret = nullptr;
    godot::Transform3D turretRest;
    int8_t dark = -1; bool flattened = false;
};

// An island: the terrain (with the jungle canopy as a raised surface, as the simulation treats it), the lagoon and
// reef tint, palms and jungle crowns in tiles that fade out with distance, the revetments.
struct IslandView { godot::Node3D* root = nullptr; };

struct DebrisView { godot::Node3D* root = nullptr; pac::Type type{}; int part = -1; };

// Render-side particles (smoke trails, fire): the simulation's own effects are drawn straight from World::effects.
struct Puff { V3 pos, vel; float age, life, size0, size1; godot::Color c0, c1; bool glow; };

class Scene {
public:
    void init(godot::Node3D* parent);
    void clear();                                  // drop the views of a finished world
    void updateParticles(const pac::World& w, float dt);
    void sync(const pac::World& w, const CameraState& cam, float time);   // pose everything for this frame
    float inCloud() const { return inCloud_; }
    godot::Camera3D* camera() const { return camera_; }

private:
    struct Sprite { godot::Vector3 a, b; float depth, width; godot::Color c; uint8_t kind; };   // 0 puff, 1 streak a->b, 2 column
    void addPuff(V3 world, float r, godot::Color c, bool glow);
    void addStreak(V3 a, V3 b, float width, godot::Color c, bool glow);
    void addColumn(V3 base, float h, float width, godot::Color c);
    void flushSprites();
    AircraftView makeAircraftView(pac::Type t);
    void poseAircraft(AircraftView& v, const pac::Aircraft& a, bool fromCockpit);
    ShipView makeShipView(const pac::Ship& s);
    // islands and the war on them (Land.cpp)
    void loadLandAssets();
    IslandView makeIslandView(const pac::Island& isl);
    UnitView makeUnitView(const pac::GroundUnit& u);
    void syncLand(const pac::World& w);
    void dynamicGeometry(const pac::World& w, float time);
    void clouds(float time);

    godot::Node3D* root_ = nullptr;
    godot::Camera3D* camera_ = nullptr;
    godot::DirectionalLight3D* sun_ = nullptr;
    godot::MeshInstance3D* ocean_ = nullptr;
    godot::Ref<godot::StandardMaterial3D> oceanMat_;
    godot::Ref<godot::PackedScene> acScenes_[int(pac::Type::COUNT)];
    godot::Ref<godot::PackedScene> shipScenes_[int(pac::ShipClass::COUNT)];
    godot::Ref<godot::PackedScene> unitScenes_[int(pac::UnitType::COUNT)];
    godot::Ref<godot::Mesh> soldierMesh_[4];       // Marine, Marine prone, IJA, IJA prone
    godot::Ref<godot::Mesh> palmMesh_, revetMesh_, crownMesh_;
    godot::Ref<godot::StandardMaterial3D> terrainMat_, canopyMat_, reefMat_, crownMat_;
    godot::Ref<godot::MultiMesh> soldierMM_[4];
    std::vector<IslandView> islands_;
    std::vector<UnitView> units_;
    std::vector<AircraftView> aircraft_;
    std::vector<ShipView> ships_;
    std::vector<DebrisView> debris_;
    godot::Ref<godot::StandardMaterial3D> darkMat_[8];
    // sprites
    godot::Ref<godot::MultiMesh> mmAlpha_, mmGlow_;
    godot::PackedFloat32Array bufAlpha_, bufGlow_;
    std::vector<Sprite> alpha_, glow_;
    int capAlpha_ = 14000, capGlow_ = 8000;
    // dynamic triangle soups
    godot::Ref<godot::ImmediateMesh> imLit_, imFx_;
    godot::Ref<godot::StandardMaterial3D> litMat_, fxMat_, lineMat_;
    // eye frame for this frame (sim coordinates)
    V3 O_{}, fwd_{1, 0, 0}, up_{0, 1, 0}, right_{0, 0, 1};
    float tanHalf_ = 0.5f, aspect_ = 1.7f, inCloud_ = 0;
    // particles
    std::vector<Puff> puffs_;
    std::vector<float> emitTimer_;
    pac::Rng rng_{99};
};

}  // namespace fd
