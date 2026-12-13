#include "Scene.hpp"

#include <godot_cpp/classes/environment.hpp>
#include <godot_cpp/classes/fast_noise_lite.hpp>
#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/gradient.hpp>
#include <godot_cpp/classes/gradient_texture2d.hpp>
#include <godot_cpp/classes/noise_texture2d.hpp>
#include <godot_cpp/classes/plane_mesh.hpp>
#include <godot_cpp/classes/procedural_sky_material.hpp>
#include <godot_cpp/classes/quad_mesh.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/sky.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/world_environment.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>

namespace fd {
using namespace godot;
using namespace pac;

namespace {

const char* kAcNodeNames[N_COUNT] = {
    "Prop", "PropDisc", "AileronL", "AileronR", "ElevatorL", "ElevatorR", "Rudder",
    "FlapInL", "FlapOutL", "FlapInR", "FlapOutR",
    "DiveBrakeInL", "DiveBrakeOutL", "DiveBrakeInR", "DiveBrakeOutR",
    "GearL", "GearR", "Hook", "Store", "Canopy", "CanopyFrame", "Crew", "GunnerGun", "TailWheel",
    "WingInL", "WingOutL", "WingInR", "WingOutR", "Fuselage", "FuselageAft", "StabL", "StabR", "Fin", "Engine"};
// the simulation part each node belongs to (hidden once it is shot away), -1 none
const int kAcNodePart[N_COUNT] = {
    P_PROP, P_PROP, P_AIL_L, P_AIL_R, P_ELEV_L, P_ELEV_R, P_RUDDER,
    P_WING_IN_L, P_WING_OUT_L, P_WING_IN_R, P_WING_OUT_R,
    P_WING_IN_L, P_WING_OUT_L, P_WING_IN_R, P_WING_OUT_R,
    P_GEAR_L, P_GEAR_R, P_HOOK, -1, -1, -1, -1, P_GUNNER, P_FUS_AFT,
    P_WING_IN_L, P_WING_OUT_L, P_WING_IN_R, P_WING_OUT_R, P_FUS_FWD, P_FUS_AFT, P_STAB_L, P_STAB_R, P_FIN, P_ENGINE};
const char* partNodeName(int p) {
    switch (p) {
    case P_WING_IN_L: return "WingInL"; case P_WING_OUT_L: return "WingOutL";
    case P_WING_IN_R: return "WingInR"; case P_WING_OUT_R: return "WingOutR";
    case P_FUS_AFT: return "FuselageAft"; case P_FUS_FWD: return "Fuselage"; case P_STAB_L: return "StabL"; case P_STAB_R: return "StabR";
    case P_FIN: return "Fin"; case P_AIL_L: return "AileronL"; case P_AIL_R: return "AileronR";
    case P_ELEV_L: return "ElevatorL"; case P_ELEV_R: return "ElevatorR"; case P_RUDDER: return "Rudder";
    case P_GEAR_L: return "GearL"; case P_GEAR_R: return "GearR"; case P_HOOK: return "Hook"; case P_PROP: return "Prop";
    case P_ENGINE: return "Engine";
    default: return nullptr;
    }
}

Color mixc(Color a, Color b, float t) { return a.lerp(b, clampf(t, 0, 1)); }
Color withA(Color c, float a) { c.a = clampf(a, 0, 1); return c; }

Transform3D rotX(const Transform3D& rest, float ang) {
    return rest * Transform3D(Basis(Vector3(1, 0, 0), ang), Vector3());
}

void setOverlay(Node* n, const Ref<Material>& m, bool recursive) {
    if (auto* gi = Object::cast_to<GeometryInstance3D>(n)) gi->set_material_overlay(m);
    if (!recursive) return;
    for (int i = 0; i < n->get_child_count(); ++i) setOverlay(n->get_child(i), m, true);
}

Ref<StandardMaterial3D> spriteMaterial(bool additive) {
    Ref<Gradient> g; g.instantiate();
    g->set_offsets(PackedFloat32Array({0.0f, 0.45f, 1.0f}));
    PackedColorArray cols; cols.push_back(Color(1, 1, 1, 1)); cols.push_back(Color(1, 1, 1, 0.55f)); cols.push_back(Color(1, 1, 1, 0));
    g->set_colors(cols);
    Ref<GradientTexture2D> t; t.instantiate();
    t->set_gradient(g); t->set_width(64); t->set_height(64);
    t->set_fill(GradientTexture2D::FILL_RADIAL); t->set_fill_from(Vector2(0.5f, 0.5f)); t->set_fill_to(Vector2(1.0f, 0.5f));
    Ref<StandardMaterial3D> m; m.instantiate();
    m->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
    m->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
    if (additive) m->set_blend_mode(BaseMaterial3D::BLEND_MODE_ADD);
    m->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
    m->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true);
    m->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
    m->set_texture(BaseMaterial3D::TEXTURE_ALBEDO, t);
    if (!additive) { m->set_proximity_fade_enabled(true); m->set_proximity_fade_distance(1.5f); }
    return m;
}

MultiMeshInstance3D* spriteLayer(Node3D* parent, Ref<MultiMesh>& mm, int cap, bool additive) {
    Ref<QuadMesh> q; q.instantiate(); q->set_size(Vector2(1, 1));
    q->set_material(spriteMaterial(additive));
    mm.instantiate();
    mm->set_transform_format(MultiMesh::TRANSFORM_3D);
    mm->set_use_colors(true);
    mm->set_mesh(q);
    mm->set_instance_count(cap);
    mm->set_visible_instance_count(0);
    auto* mi = memnew(MultiMeshInstance3D);
    mi->set_multimesh(mm);
    mi->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
    mi->set_custom_aabb(AABB(Vector3(-1e5f, -1e5f, -1e5f), Vector3(2e5f, 2e5f, 2e5f)));
    parent->add_child(mi);
    return mi;
}

float hash2(int x, int z) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(z) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xFFFFFF) / float(0xFFFFFF);
}

const V3 kSunDir = norm(V3{0.42f, 0.74f, -0.52f});   // toward the sun: high, from the north-west quarter

}  // namespace

// ============================================================ setup
void Scene::init(Node3D* parent) {
    root_ = memnew(Node3D);
    root_->set_name("Scene");
    parent->add_child(root_);

    // ---- sky, haze, sun ----
    Ref<ProceduralSkyMaterial> skyMat; skyMat.instantiate();
    skyMat->set_sky_top_color(Color(0.20f, 0.38f, 0.68f));
    skyMat->set_sky_horizon_color(Color(0.64f, 0.74f, 0.84f));
    skyMat->set_ground_horizon_color(Color(0.64f, 0.74f, 0.84f));
    skyMat->set_ground_bottom_color(Color(0.05f, 0.12f, 0.19f));
    skyMat->set_sky_curve(0.12f);
    skyMat->set_sun_angle_max(20.0f);
    Ref<Sky> sky; sky.instantiate(); sky->set_material(skyMat);
    Ref<godot::Environment> env; env.instantiate();
    env->set_background(godot::Environment::BG_SKY);
    env->set_sky(sky);
    env->set_ambient_source(godot::Environment::AMBIENT_SOURCE_SKY);
    env->set_ambient_light_sky_contribution(0.85f);
    env->set_reflection_source(godot::Environment::REFLECTION_SOURCE_SKY);
    env->set_tonemapper(godot::Environment::TONE_MAPPER_FILMIC);
    env->set_tonemap_exposure(1.05f);
    env->set_fog_enabled(true);
    env->set_fog_light_color(Color(0.66f, 0.75f, 0.85f));
    env->set_fog_density(0.000045f);
    env->set_fog_aerial_perspective(0.6f);
    env->set_fog_sky_affect(0.25f);
    env->set_glow_enabled(true);
    env->set_glow_intensity(0.5f);
    env->set_glow_hdr_bleed_threshold(1.2f);
    auto* we = memnew(WorldEnvironment);
    we->set_environment(env);
    root_->add_child(we);

    sun_ = memnew(DirectionalLight3D);
    sun_->set_color(Color(1.0f, 0.96f, 0.89f));
    sun_->set_param(Light3D::PARAM_ENERGY, 1.35f);
    sun_->set_shadow(true);
    sun_->set_shadow_mode(DirectionalLight3D::SHADOW_PARALLEL_4_SPLITS);
    sun_->set_param(Light3D::PARAM_SHADOW_MAX_DISTANCE, 450.0f);
    sun_->set_transform(Transform3D().looking_at(-G(kSunDir), Vector3(0, 1, 0)));
    root_->add_child(sun_);

    camera_ = memnew(Camera3D);
    camera_->set_near(0.3f);
    camera_->set_far(70000.0f);
    root_->add_child(camera_);
    camera_->set_current(true);

    // ---- ocean: one large plane following the eye; the wave normals are anchored to the world ----
    Ref<FastNoiseLite> nz; nz.instantiate();
    nz->set_noise_type(FastNoiseLite::TYPE_SIMPLEX_SMOOTH);
    nz->set_frequency(0.012f);
    nz->set_fractal_octaves(4);
    Ref<NoiseTexture2D> nt; nt.instantiate();
    nt->set_width(512); nt->set_height(512); nt->set_seamless(true); nt->set_as_normal_map(true); nt->set_bump_strength(6.0f);
    nt->set_noise(nz);
    Ref<FastNoiseLite> nz2; nz2.instantiate();
    nz2->set_noise_type(FastNoiseLite::TYPE_SIMPLEX_SMOOTH); nz2->set_frequency(0.03f); nz2->set_fractal_octaves(3); nz2->set_seed(7);
    Ref<NoiseTexture2D> nt2; nt2.instantiate();
    nt2->set_width(256); nt2->set_height(256); nt2->set_seamless(true); nt2->set_as_normal_map(true); nt2->set_bump_strength(4.0f);
    nt2->set_noise(nz2);
    oceanMat_.instantiate();
    oceanMat_->set_albedo(Color(0.025f, 0.085f, 0.14f));
    oceanMat_->set_roughness(0.12f);
    oceanMat_->set_specular(0.6f);
    oceanMat_->set_feature(BaseMaterial3D::FEATURE_NORMAL_MAPPING, true);
    oceanMat_->set_texture(BaseMaterial3D::TEXTURE_NORMAL, nt);
    oceanMat_->set_normal_scale(0.55f);
    oceanMat_->set_flag(BaseMaterial3D::FLAG_UV1_USE_TRIPLANAR, true);
    oceanMat_->set_uv1_scale(Vector3(1.0f / 90.0f, 1.0f / 90.0f, 1.0f / 90.0f));
    oceanMat_->set_feature(BaseMaterial3D::FEATURE_DETAIL, true);
    oceanMat_->set_texture(BaseMaterial3D::TEXTURE_DETAIL_NORMAL, nt2);
    oceanMat_->set_detail_uv(BaseMaterial3D::DETAIL_UV_2);
    oceanMat_->set_detail_blend_mode(BaseMaterial3D::BLEND_MODE_MUL);   // no detail albedo: multiply by white
    oceanMat_->set_flag(BaseMaterial3D::FLAG_UV2_USE_TRIPLANAR, true);
    oceanMat_->set_uv2_scale(Vector3(1.0f / 11.0f, 1.0f / 11.0f, 1.0f / 11.0f));
    Ref<PlaneMesh> plane; plane.instantiate();
    plane->set_size(Vector2(140000, 140000));
    plane->set_material(oceanMat_);
    ocean_ = memnew(MeshInstance3D);
    ocean_->set_mesh(plane);
    ocean_->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
    root_->add_child(ocean_);

    // ---- damage darkening overlays ----
    for (int i = 0; i < 8; ++i) {
        darkMat_[i].instantiate();
        darkMat_[i]->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
        darkMat_[i]->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
        darkMat_[i]->set_albedo(Color(0.02f, 0.018f, 0.015f, 0.1f * float(i)));
        darkMat_[i]->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
    }

    // ---- models built by blender/build_models.py ----
    ResourceLoader* rl = ResourceLoader::get_singleton();
    for (int t = 0; t < int(Type::COUNT); ++t) {
        const String path = String("res://assets/models/") + typeKey(Type(t)) + ".glb";
        acScenes_[t] = rl->load(path);
        if (acScenes_[t].is_null()) UtilityFunctions::push_error("Flight Deck: cannot load ", path);
    }
    for (int c = 0; c < int(ShipClass::COUNT); ++c) {
        const String path = String("res://assets/models/") + shipClassDef(ShipClass(c)).key + ".glb";
        shipScenes_[c] = rl->load(path);
        if (shipScenes_[c].is_null()) UtilityFunctions::push_error("Flight Deck: cannot load ", path);
    }
    loadLandAssets();

    // ---- sprites and per-frame geometry ----
    spriteLayer(root_, mmAlpha_, capAlpha_, false);
    spriteLayer(root_, mmGlow_, capGlow_, true);
    bufAlpha_.resize(capAlpha_ * 16);
    bufGlow_.resize(capGlow_ * 16);

    litMat_.instantiate();
    litMat_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
    litMat_->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true);
    litMat_->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
    litMat_->set_roughness(0.8f);
    fxMat_.instantiate();
    fxMat_->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
    fxMat_->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
    fxMat_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
    fxMat_->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true);
    fxMat_->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
    fxMat_->set_render_priority(-1);
    lineMat_.instantiate();
    lineMat_->set_shading_mode(BaseMaterial3D::SHADING_MODE_UNSHADED);
    lineMat_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
    imLit_.instantiate();
    imFx_.instantiate();
    for (auto* im : {imLit_.ptr(), imFx_.ptr()}) {
        auto* mi = memnew(MeshInstance3D);
        mi->set_mesh(Ref<ImmediateMesh>(im));
        mi->set_custom_aabb(AABB(Vector3(-1e5f, -1e5f, -1e5f), Vector3(2e5f, 2e5f, 2e5f)));
        if (im == imFx_.ptr()) mi->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
        root_->add_child(mi);
    }
}

void Scene::clear() {
    for (auto& v : aircraft_) if (v.root) v.root->queue_free();
    for (auto& v : ships_) if (v.root) v.root->queue_free();
    for (auto& v : debris_) if (v.root) v.root->queue_free();
    for (auto& v : islands_) if (v.root) v.root->queue_free();
    for (auto& v : units_) if (v.root) v.root->queue_free();
    aircraft_.clear(); ships_.clear(); debris_.clear(); islands_.clear(); units_.clear();
    for (auto& mm : soldierMM_) if (mm.is_valid()) mm->set_visible_instance_count(0);
    puffs_.clear(); emitTimer_.clear();
}

// ============================================================ model views
AircraftView Scene::makeAircraftView(Type t) {
    AircraftView v;
    v.type = t;
    v.shown.fill(-1); v.dark.fill(-1);
    if (acScenes_[int(t)].is_null()) { v.root = memnew(Node3D); root_->add_child(v.root); return v; }
    v.root = Object::cast_to<Node3D>(acScenes_[int(t)]->instantiate());
    root_->add_child(v.root);
    for (int i = 0; i < N_COUNT; ++i) {
        v.n[size_t(i)] = Object::cast_to<Node3D>(v.root->find_child(kAcNodeNames[i], true, false));
        if (v.n[size_t(i)]) v.rest[size_t(i)] = v.n[size_t(i)]->get_transform();
    }
    if (auto* d = v.n[N_PROPDISC]) if (auto* gi = Object::cast_to<GeometryInstance3D>(d)) gi->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
    if (auto* c = v.n[N_CANOPY]) if (auto* gi = Object::cast_to<GeometryInstance3D>(c)) gi->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
    return v;
}

void Scene::poseAircraft(AircraftView& v, const Aircraft& a, bool fromCockpit) {
    v.root->set_transform(GT(a.rot, a.pos - a.rot.rotate(a.cgOffset), O_));
    auto node = [&](int i) { return v.n[size_t(i)]; };
    auto show = [&](int i, bool on) {
        Node3D* n = node(i);
        if (!n || v.shown[size_t(i)] == int8_t(on)) return;
        n->set_visible(on); v.shown[size_t(i)] = int8_t(on);
    };
    auto turn = [&](int i, float ang) { if (Node3D* n = node(i)) n->set_transform(rotX(v.rest[size_t(i)], ang)); };

    // parts that are gone
    for (int i = 0; i < N_COUNT; ++i) {
        const int p = kAcNodePart[i];
        if (p >= 0 && a.def->parts[p].present) show(i, !a.parts[p].detached);
    }
    // control surfaces: the deflection that raises the surface's angle of attack is "trailing edge down" on the
    // wings and tail; jammed surfaces stay where they jammed, a cut cable lets the surface trail and flutter
    auto surf = [&](int part, int cable, int idx, float sign) {
        const PartState& cs = a.parts[part];
        float d = a.defl[idx] * sign;
        if (cable >= 0 && a.parts[cable].severed) d = 0.04f * std::sin(a.timeAlive * 7.3f + float(part));
        if (cs.jammed) d = cs.jamAngle;
        return d;
    };
    turn(N_AIL_L, surf(P_AIL_L, P_CABLE_AIL_L, 0, 1));
    turn(N_AIL_R, surf(P_AIL_R, P_CABLE_AIL_R, 0, -1));
    turn(N_ELEV_L, surf(P_ELEV_L, P_CABLE_ELEV, 1, -1));
    turn(N_ELEV_R, surf(P_ELEV_R, P_CABLE_ELEV, 1, -1));
    turn(N_RUDDER, -surf(P_RUDDER, P_CABLE_RUD, 2, -1));
    // flaps; the Dauntless' perforated split flaps open above and below the wing as dive brakes
    const bool sbd = a.def->type == Type::SBD;
    const float flap = sbd ? std::max(a.flapPos * 45.0f, a.diveBrakePos * 52.0f) * kDeg : a.flapPos * 50.0f * kDeg;
    for (int i : {N_FLAP_IN_L, N_FLAP_OUT_L, N_FLAP_IN_R, N_FLAP_OUT_R}) turn(i, flap);
    for (int i : {N_DB_IN_L, N_DB_OUT_L, N_DB_IN_R, N_DB_OUT_R}) turn(i, -a.diveBrakePos * 52.0f * kDeg);
    // gear: the Corsair's legs turn 90 degrees and fold aft into the wing, the others fold inboard
    const float gearRet = (1 - a.gearPos) * (a.def->type == Type::F4U ? 90.0f : 87.0f) * kDeg;
    if (!a.def->fixedGear) { turn(N_GEAR_L, gearRet); turn(N_GEAR_R, gearRet); }
    turn(N_HOOK, -(1 - a.hookPos) * 17.0f * kDeg);
    // propeller: blades below ~1,200 rpm, a translucent disc above
    const float rpmF = clampf((a.eng.rpm - 450) / 1200.0f, 0, 1);
    const bool spinning = a.eng.rpm > 450 && a.hasPart(P_PROP);
    turn(N_PROP, a.eng.propAngle);
    if (a.hasPart(P_PROP)) {
        show(N_PROP, !(spinning && (rpmF > 0.85f || (fromCockpit && rpmF > 0.5f))));
        show(N_PROPDISC, spinning && rpmF > 0.25f);
    }
    show(N_STORE, a.bombAboard);
    show(N_CANOPY, !fromCockpit);
    show(N_CANOPY_FRAME, !fromCockpit);
    show(N_CREW, !fromCockpit && !a.pilot.bailedOut);
    if (a.def->parts[P_GUNNER].present) {
        show(N_GUNNER_GUN, a.parts[P_GUNNER].health > 0);
        turn(N_GUNNER_GUN, std::sin(a.timeAlive * 0.7f) * 0.5f);
    }
    // holed, burnt and wrecked panels go dark
    static const int tinted[] = {N_WING_IN_L, N_WING_OUT_L, N_WING_IN_R, N_WING_OUT_R, N_FUS, N_FUS_AFT, N_STAB_L, N_STAB_R, N_FIN, N_ENGINE,
                                 N_AIL_L, N_AIL_R, N_ELEV_L, N_ELEV_R, N_RUDDER};
    for (int i : tinted) {
        const int p = kAcNodePart[i];
        if (!node(i) || p < 0) continue;
        const PartState& ps = a.parts[p];
        float dark = std::min(0.45f, ps.holes * 2.5f);
        if (a.def->parts[p].kind == PartKind::Panel) dark += (1 - ps.spar) * 0.25f;
        for (const Tank& t : a.tanks) {
            if (t.fire <= 0) continue;
            if ((t.part == P_FUEL_L && p == P_WING_IN_L) || (t.part == P_FUEL_R && p == P_WING_IN_R) || (t.part == P_FUEL_FUS && p == P_FUS_FWD))
                dark += 0.3f + 0.3f * t.fire;
        }
        if (p == P_ENGINE) dark += a.eng.fire * 0.4f + (a.smokeOil ? 0.12f : 0);
        if (a.status == Status::Crashed || a.status == Status::Sunk || a.status == Status::Ditched) dark += 0.3f;
        if (a.wreck) dark += 0.55f;
        const int lvl = std::clamp(int(dark * 10 + 0.5f), 0, 7);
        if (v.dark[size_t(i)] == lvl) continue;
        v.dark[size_t(i)] = int8_t(lvl);
        setOverlay(node(i), lvl > 0 ? Ref<Material>(darkMat_[lvl]) : Ref<Material>(), false);
    }
}

ShipView Scene::makeShipView(const Ship& s) {
    ShipView v;
    const int k = int(s.cls);
    if (shipScenes_[k].is_null()) { v.root = memnew(Node3D); root_->add_child(v.root); return v; }
    v.root = Object::cast_to<Node3D>(shipScenes_[k]->instantiate());
    root_->add_child(v.root);
    for (size_t i = 0; i < s.wires.size(); ++i)
        v.wires.push_back(Object::cast_to<Node3D>(v.root->find_child(String("Wire") + String::num_int64(int64_t(i)), true, false)));
    v.barrier = Object::cast_to<Node3D>(v.root->find_child("Barrier", true, false));
    for (size_t i = 0; i < s.turrets.size(); ++i) {
        auto* t = Object::cast_to<Node3D>(v.root->find_child(String("Turret") + String::num_int64(int64_t(i)), true, false));
        v.turrets.push_back(t);
        v.turretRest.push_back(t ? t->get_transform() : Transform3D());
    }
    return v;
}

// ============================================================ particles (render side)
void Scene::updateParticles(const World& w, float dt) {
    if (dt <= 0) return;
    for (Puff& p : puffs_) { p.age += dt; p.pos += p.vel * dt; }
    puffs_.erase(std::remove_if(puffs_.begin(), puffs_.end(), [](const Puff& p) { return p.age >= p.life; }), puffs_.end());
    if (emitTimer_.size() < w.aircraft.size()) emitTimer_.resize(w.aircraft.size(), 0);
    const V3 wind = w.wind;
    auto smoke = [&](V3 p, V3 v, float life, float s0, float s1, Color c0, Color c1, bool glow = false) {
        if (puffs_.size() > 7000) return;
        puffs_.push_back({p, v, 0, life, s0, s1, c0, c1, glow});
    };
    auto pc = [](const Aircraft& a, int p) { return center(a.def->parts[p].box); };
    for (size_t i = 0; i < w.aircraft.size(); ++i) {
        const Aircraft& a = *w.aircraft[i];
        if (a.status == Status::Sunk || a.pos.y < -5) continue;
        float& t = emitTimer_[i];
        t -= dt;
        if (t > 0) continue;
        t = 0.045f;
        const V3 drift = wind + V3{rng_.normal(), rng_.normal() + 0.5f, rng_.normal()} * 0.6f;
        const bool wreck = !a.alive();
        const float spdF = clampf(a.tas / 60.0f, 0.3f, 1.0f);
        // tank fires and the engine fire: a tongue of flame and heavy black smoke
        for (const Tank& tk : a.tanks) {
            if (tk.fire <= 0 || a.parts[tk.part].detached) continue;
            const V3 wp = a.toWorld(pc(a, tk.part) + V3{-0.8f, 0, 0});
            smoke(wp, a.vel * 0.55f + drift, 0.35f, 1.2f + tk.fire, 2.2f + tk.fire * 2, rgba(255, 200, 80, 230), rgba(255, 90, 20, 0), true);
            smoke(wp - a.vel * 0.02f, drift, 9.0f * spdF + 2, 1.5f, 10.0f + tk.fire * 6, rgba(30, 28, 26, 210), rgba(70, 70, 70, 0));
        }
        if (a.eng.fire > 0) {
            const V3 wp = a.toWorld(pc(a, P_ENGINE) + V3{-0.6f, -0.3f, 0});
            smoke(wp, a.vel * 0.55f + drift, 0.3f, 1.0f, 2.0f, rgba(255, 190, 70, 220), rgba(255, 80, 20, 0), true);
            smoke(wp, drift, 8.0f, 1.4f, 9.0f, rgba(25, 24, 22, 200), rgba(60, 60, 60, 0));
        }
        if (a.smokeOil && !wreck) {
            const V3 wp = a.toWorld(pc(a, P_OILCOOLER) + V3{-0.5f, -0.2f, 0});
            smoke(wp, drift, 4.0f, 0.5f, 3.5f, rgba(44, 40, 36, 105), rgba(90, 88, 84, 0));
        }
        if (a.smokeEngine && !wreck) {
            const V3 wp = a.toWorld(pc(a, P_ENGINE) + V3{-0.7f, 0, 0});
            smoke(wp, drift, 4.0f, 0.7f, 4.0f, rgba(120, 118, 114, 130), rgba(160, 160, 160, 0));
        }
        for (int k = 0; k < 3; ++k) {   // fuel streaming from a holed tank: a white vapour trail
            if (!a.smokeFuel[k] || a.parts[a.tanks[k].part].detached || a.tanks[k].fuel <= 0) continue;
            const V3 c = pc(a, a.tanks[k].part);
            const V3 wp = a.toWorld(V3{a.def->shape.wingLE - a.def->shape.rootChord, c.y, c.z});
            smoke(wp, drift, 1.6f, 0.3f, 2.4f, rgba(235, 238, 240, 110), rgba(240, 240, 240, 0));
        }
        if (wreck && a.status != Status::Sunk && a.onFire() && a.pos.y < 30) {
            smoke(a.pos + V3{0, 1, 0}, V3{0, 2.5f, 0} + wind, 14.0f, 3.0f, 18.0f, rgba(28, 26, 24, 200), rgba(90, 90, 90, 0));
            smoke(a.pos + V3{0, 1, 0}, V3{0, 2, 0}, 0.5f, 2.0f, 3.5f, rgba(255, 180, 60, 220), rgba(255, 80, 20, 0), true);
        }
        // wingtip vapour in hard pulls through humid air, exhaust smoke when the throttle is slammed
        if (!wreck && a.gLoad > 5.0f && a.altitude < 2500) {
            for (int sd = -1; sd <= 1; sd += 2) {
                const Shape& s = a.def->shape;
                const V3 wp = a.toWorld({s.leAt(float(sd) * s.semiSpan) - s.tipChord, s.wingYAt(s.semiSpan), float(sd) * s.semiSpan});
                smoke(wp, a.vel * 0.2f, 0.5f, 0.15f, 0.5f, rgba(245, 245, 250, 90), rgba(255, 255, 255, 0));
            }
        }
        if (!wreck && a.eng.running && a.status != Status::Flying && a.ctl.throttle > 0.8f) {
            const V3 wp = a.toWorld(pc(a, P_ENGINE) + V3{-0.4f, -0.4f, 0});
            smoke(wp, drift - a.forward() * 6.0f, 1.5f, 0.3f, 1.6f, rgba(90, 90, 92, 60), rgba(140, 140, 140, 0));
        }
    }
    for (const Debris& d : w.debris)
        if (d.burning) smoke(d.pos, wind, 3.5f, 0.8f, 5.0f, rgba(35, 32, 30, 180), rgba(70, 70, 70, 0));
    for (const Ship& s : w.ships) {
        for (const ShipFire& f : s.fires) {
            if (f.intensity <= 0 || rng_.uniform() > dt * 25.0f) continue;
            const V3 wp = s.toWorld(f.local);
            smoke(wp, s.velocity() + wind + V3{0, 6, 0}, 16.0f, 4.0f, 30.0f * f.intensity + 8, rgba(30, 28, 26, 200), rgba(95, 95, 95, 0));
            smoke(wp + V3{0, 2, 0}, s.velocity() + V3{0, 4, 0}, 0.7f, 3.0f, 5.0f * f.intensity + 2, rgba(255, 170, 60, 230), rgba(255, 70, 20, 0), true);
        }
        // funnel haze from the IJN carriers' downturned starboard stacks and the destroyers
        if ((s.side == Nation::IJN || !s.carrier) && rng_.uniform() < dt * 4.0f && s.speed > 2) {
            const V3 wp = s.carrier ? s.toWorld({8, s.deckY - 3, s.beam * 0.5f + 2}) : s.toWorld({s.length * 0.08f, s.deckY + 9, 0});
            smoke(wp, s.velocity() * 0.6f + wind + V3{0, 2, 0}, 10.0f, 3.0f, 14.0f, rgba(80, 80, 82, 70), rgba(130, 130, 135, 0));
        }
    }
}

// ============================================================ sprites
void Scene::addPuff(V3 world, float r, Color c, bool glow) {
    const V3 rel = world - O_;
    const float z = dot(rel, fwd_);
    if (z < -r) return;
    if (std::fabs(dot(rel, right_)) > (z + r) * tanHalf_ * aspect_ + r * 2 || std::fabs(dot(rel, up_)) > (z + r) * tanHalf_ + r * 2) return;
    (glow ? glow_ : alpha_).push_back({G(rel), Vector3(), z, r, c, 0});
}
void Scene::addStreak(V3 a, V3 b, float width, Color c, bool glow) {
    const V3 ra = a - O_, rb = b - O_;
    const float z = std::max(dot(ra, fwd_), dot(rb, fwd_));
    if (z < 0) return;
    (glow ? glow_ : alpha_).push_back({G(ra), G(rb), z, width, c, 1});
}
void Scene::addColumn(V3 base, float h, float width, Color c) {
    const V3 rel = base - O_;
    if (dot(rel, fwd_) < -h - width) return;
    alpha_.push_back({G(rel), Vector3(0, h, 0), len(rel), width, c, 2});
}

void Scene::flushSprites() {
    const Vector3 R = G(right_), U = G(up_), F = G(fwd_);
    auto write = [&](PackedFloat32Array& buf, int idx, const Basis& b, const Vector3& o, const Color& c) {
        float* p = buf.ptrw() + size_t(idx) * 16;
        p[0] = b.rows[0][0]; p[1] = b.rows[0][1]; p[2] = b.rows[0][2]; p[3] = o.x;
        p[4] = b.rows[1][0]; p[5] = b.rows[1][1]; p[6] = b.rows[1][2]; p[7] = o.y;
        p[8] = b.rows[2][0]; p[9] = b.rows[2][1]; p[10] = b.rows[2][2]; p[11] = o.z;
        p[12] = c.r; p[13] = c.g; p[14] = c.b; p[15] = c.a;
    };
    auto fill = [&](std::vector<Sprite>& list, PackedFloat32Array& buf, const Ref<MultiMesh>& mm, int cap, bool sort) {
        if (sort) std::sort(list.begin(), list.end(), [](const Sprite& a, const Sprite& b) { return a.depth > b.depth; });
        const int n = std::min(int(list.size()), cap);
        for (int i = 0; i < n; ++i) {
            const Sprite& s = list[size_t(list.size()) - size_t(n) + size_t(i)];   // keep the nearest when over budget
            Basis b; Vector3 o;
            if (s.kind == 0) {
                b = Basis(R * (2 * s.width), U * (2 * s.width), -F);
                o = s.a;
            } else if (s.kind == 1) {
                const Vector3 d = s.b - s.a, mid = (s.a + s.b) * 0.5f;
                Vector3 side = d.cross(mid);
                side = side.length() > 1e-6f ? side.normalized() : R;
                b = Basis(side * (2 * s.width), d * 1.3f, side.cross(d).normalized());
                o = mid;
            } else {
                Vector3 side(R.x, 0, R.z);
                side = side.length() > 1e-4f ? side.normalized() : Vector3(1, 0, 0);
                const float h = s.b.y;
                b = Basis(side * (2 * s.width), Vector3(0, h * 1.25f, 0), side.cross(Vector3(0, 1, 0)));
                o = s.a + Vector3(0, h * 0.5f, 0);
            }
            write(buf, i, b, o, s.c);
        }
        mm->set_buffer(buf);
        mm->set_visible_instance_count(n);
    };
    fill(alpha_, bufAlpha_, mmAlpha_, capAlpha_, true);
    fill(glow_, bufGlow_, mmGlow_, capGlow_, false);
}

void Scene::clouds(float time) {
    // fair-weather cumulus on a hashed 5 km grid around the eye: every tile has the same clouds whenever it is seen
    const float tile = 5000.0f, base = 1350.0f;
    const int cx = int(std::floor(O_.x / tile)), cz = int(std::floor(O_.z / tile));
    for (int i = -6; i <= 6; ++i)
        for (int j = -6; j <= 6; ++j) {
            const int tx = cx + i, tz = cz + j;
            if (hash2(tx, tz) > 0.55f) continue;
            const V3 c0{(float(tx) + 0.2f + 0.6f * hash2(tz * 7 + 1, tx * 3 + 2)) * tile, base + 250 * hash2(tx + 11, tz - 5),
                        (float(tz) + 0.2f + 0.6f * hash2(tx * 5 - 3, tz * 9 + 4)) * tile};
            const V3 drift = V3{-4.1f, 0, 0.3f} * time;   // carried by the wind
            const int n = 7 + int(hash2(tx - 9, tz + 13) * 9);
            const float size = 220 + 260 * hash2(tz, tx);
            for (int k = 0; k < n; ++k) {
                const float a = hash2(tx * 31 + k, tz * 17 - k), b = hash2(tx * 13 - k * 7, tz * 29 + k * 3), h = hash2(k * 11 + tx, k * 5 - tz);
                const V3 off{(a - 0.5f) * size * 2.6f, h * size * 0.9f, (b - 0.5f) * size * 2.6f};
                const float r = size * (0.55f + 0.5f * (1 - std::fabs(a - 0.5f) * 2) * (0.6f + 0.4f * h));
                const V3 p = c0 + off + drift;
                const float d = len(p - O_);
                if (d < r) inCloud_ = std::max(inCloud_, 1 - d / r);
                const float shade = 0.80f + 0.2f * h;   // the tops catch the sun, the flat bases are grey
                addPuff(p, r, Color(shade, shade, std::min(1.0f, shade + 0.03f), 0.62f), false);
            }
        }
}

// ============================================================ per-frame geometry
void Scene::dynamicGeometry(const World& w, float time) {
    imLit_->clear_surfaces();
    imFx_->clear_surfaces();
    // ---------- translucent: wakes ----------
    struct V { Vector3 p; Color c; };
    std::vector<V> fx;
    auto triU = [&](V3 a, V3 b, V3 c, Color ka, Color kb, Color kc) {
        fx.push_back({G(a - O_), ka}); fx.push_back({G(b - O_), kb}); fx.push_back({G(c - O_), kc});
    };
    for (const Ship& s : w.ships) {
        if (len(s.pos - O_) > 30000) continue;
        const V3 f = s.forward(), r{-f.z, 0, f.x};
        const float spd = clampf(s.speed / 14.0f, 0, 1.2f);
        if (spd < 0.05f) continue;
        const V3 stern = s.pos - f * (s.length * 0.48f);
        const int N = 16;
        auto P = [&](V3 p) { p.y = 0.12f; return p; };
        for (int i = 0; i < N; ++i) {
            const float t0 = float(i) / N, t1 = float(i + 1) / N;
            const float L = 1100 * spd;
            const V3 p0 = stern - f * (t0 * L), p1 = stern - f * (t1 * L);
            const float w0 = s.beam * (0.35f + t0 * 2.2f), w1 = s.beam * (0.35f + t1 * 2.2f);
            const Color c0 = rgba(235, 240, 245, int(170 * (1 - t0) * spd)), c1 = rgba(235, 240, 245, int(170 * (1 - t1) * spd));
            const Color e0 = withA(c0, 0), e1 = withA(c1, 0);
            triU(P(p0), P(p0 + r * w0), P(p1 + r * w1), c0, e0, e1);
            triU(P(p0), P(p1 + r * w1), P(p1), c0, e1, c1);
            triU(P(p0), P(p1), P(p1 - r * w1), c0, c1, e1);
            triU(P(p0), P(p1 - r * w1), P(p0 - r * w0), c0, e1, e0);
        }
        const V3 bow = s.pos + f * (s.length * 0.47f);
        for (int sd = -1; sd <= 1; sd += 2) {
            const Color wc = rgba(245, 248, 250, int(200 * std::min(spd, 1.0f))), e = withA(wc, 0);
            triU(P(bow), P(bow - f * (s.length * 0.35f) + r * (float(sd) * s.beam * 0.9f)), P(bow - f * (s.length * 0.15f) + r * (float(sd) * s.beam * 0.5f)), wc, e, wc);
        }
    }
    for (const Torpedo& t : w.torpedoes) {   // the bubble track of a running torpedo
        if (t.state != Torpedo::Running || len(t.pos - O_) > 12000) continue;
        const V3 f{std::cos(t.heading), 0, std::sin(t.heading)}, r{-f.z, 0, f.x};
        const float L = std::min(260.0f, t.run);
        const int N = 8;
        for (int i = 0; i < N; ++i) {
            const float t0 = float(i) / N, t1 = float(i + 1) / N;
            V3 p0 = t.pos - f * (t0 * L), p1 = t.pos - f * (t1 * L);
            p0.y = p1.y = 0.1f;
            const float w0 = 0.8f + 4 * t0, w1 = 0.8f + 4 * t1;
            const Color c0 = rgba(240, 245, 248, int(170 * (1 - t0))), c1 = rgba(240, 245, 248, int(170 * (1 - t1)));
            triU(p0 - r * w0, p0 + r * w0, p1 + r * w1, c0, c0, c1);
            triU(p0 - r * w0, p1 + r * w1, p1 - r * w1, c0, c1, c1);
        }
    }
    for (const auto& c : w.craters) {   // bomb and shell craters: scorched earth fading to the rim
        if (len(c.pos - O_) > 5000) continue;
        const int N = 10;
        const Color in = rgba(40, 33, 26, 225), out = rgba(95, 80, 58, 0);
        const V3 ctr{c.pos.x, w.groundHeight(c.pos.x, c.pos.z) + 0.35f, c.pos.z};
        if (ctr.y < 0.2f) continue;
        for (int k = 0; k < N; ++k) {
            const float a0 = 2 * kPi * float(k) / N, a1 = 2 * kPi * float(k + 1) / N;
            V3 e0 = c.pos + V3{std::cos(a0), 0, std::sin(a0)} * (c.r * 1.6f), e1 = c.pos + V3{std::cos(a1), 0, std::sin(a1)} * (c.r * 1.6f);
            e0.y = w.groundHeight(e0.x, e0.z) + 0.35f; e1.y = w.groundHeight(e1.x, e1.z) + 0.35f;
            triU(ctr, e0, e1, in, out, out);
        }
    }
    if (!fx.empty()) {
        imFx_->surface_begin(Mesh::PRIMITIVE_TRIANGLES, fxMat_);
        for (const V& v : fx) { imFx_->surface_set_color(v.c); imFx_->surface_add_vertex(v.p); }
        imFx_->surface_end();
    }

    // ---------- lit: stores in flight, parachutes, the LSO, deck damage ----------
    struct L { Vector3 p, n; Color c; };
    std::vector<L> lit;
    auto tri = [&](V3 a, V3 b, V3 c, Color k) {
        const Vector3 A = G(a - O_), B = G(b - O_), C = G(c - O_);
        Vector3 n = (B - A).cross(C - A);
        n = n.length() > 1e-9f ? n.normalized() : Vector3(0, 1, 0);
        lit.push_back({A, n, k}); lit.push_back({B, n, k}); lit.push_back({C, n, k});
    };
    auto quad = [&](V3 a, V3 b, V3 c, V3 d, Color k) { tri(a, b, c, k); tri(a, c, d, k); };
    auto obox = [&](V3 c, V3 h, V3 ax, V3 ay, V3 az, Color k) {
        V3 p[8];
        for (int i = 0; i < 8; ++i) p[i] = c + ax * ((i & 1) ? h.x : -h.x) + ay * ((i & 2) ? h.y : -h.y) + az * ((i & 4) ? h.z : -h.z);
        quad(p[0], p[1], p[3], p[2], k); quad(p[4], p[6], p[7], p[5], k); quad(p[0], p[4], p[5], p[1], k);
        quad(p[2], p[3], p[7], p[6], k); quad(p[0], p[2], p[6], p[4], k); quad(p[1], p[5], p[7], p[3], k);
    };
    auto cyl = [&](V3 a, V3 b, float ra, float rb, int seg, Color k) {
        const V3 ax = norm(b - a);
        const V3 t = std::fabs(ax.y) < 0.9f ? V3{0, 1, 0} : V3{1, 0, 0};
        const V3 u = norm(cross(ax, t)), v = cross(ax, u);
        for (int i = 0; i < seg; ++i) {
            const float a0 = 2 * kPi * float(i) / float(seg), a1 = 2 * kPi * float(i + 1) / float(seg);
            const V3 d0 = u * std::cos(a0) + v * std::sin(a0), d1 = u * std::cos(a1) + v * std::sin(a1);
            quad(a + d0 * ra, b + d0 * rb, b + d1 * rb, a + d1 * ra, k);
            tri(a, a + d1 * ra, a + d0 * ra, k); tri(b, b + d0 * rb, b + d1 * rb, k);
        }
    };
    for (const Bomb& b : w.bombs) {
        if (!b.alive || len(b.pos - O_) > 4000) continue;
        const V3 dir = norm(b.vel);
        const float s = std::cbrt(b.kg / 250.0f);
        cyl(b.pos + dir * (0.9f * s), b.pos - dir * (0.9f * s), 0.18f * s, 0.12f * s, 8, rgba(58, 60, 56));
    }
    for (const Torpedo& t : w.torpedoes) {
        if (t.state != Torpedo::Falling || len(t.pos - O_) > 4000) continue;
        const V3 dir = norm(t.vel);
        cyl(t.pos + dir * 2.6f, t.pos - dir * 2.6f, 0.23f, 0.2f, 10, rgba(70, 72, 70));
    }
    for (const Chute& c : w.chutes) {
        if (len(c.pos - O_) > 4000) continue;
        const V3 p = c.pos;
        if (c.inWater) {   // a pilot in his yellow life vest, the canopy spread on the water
            obox(p + V3{0, 0.25f, 0}, {0.15f, 0.2f, 0.15f}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, rgba(230, 200, 40));
            for (int k = 0; k < 10; ++k) {
                const float a0 = 2 * kPi * float(k) / 10, a1 = 2 * kPi * float(k + 1) / 10;
                tri(p + V3{0, 0.06f, 0}, p + V3{std::cos(a0) * 2.5f + 3, 0.06f, std::sin(a0) * 2.5f}, p + V3{std::cos(a1) * 2.5f + 3, 0.06f, std::sin(a1) * 2.5f},
                    rgba(225, 222, 210));
            }
            continue;
        }
        const float open = clampf((c.age - 1.5f) / 1.5f, 0, 1);
        obox(p + V3{0, 0.85f, 0}, {0.2f, 0.85f, 0.2f}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, rgba(110, 100, 70));
        if (open <= 0) continue;
        const Color silk = c.side == Nation::USN ? rgba(235, 235, 225) : rgba(215, 210, 190);
        const V3 top = p + V3{0, 8.5f * open, 0};
        const float R = 3.6f * open;
        for (int k = 0; k < 12; ++k) {
            const float a0 = 2 * kPi * float(k) / 12, a1 = 2 * kPi * float(k + 1) / 12;
            const V3 e0 = top + V3{std::cos(a0) * R, -1.6f, std::sin(a0) * R}, e1 = top + V3{std::cos(a1) * R, -1.6f, std::sin(a1) * R};
            tri(top + V3{0, 0.6f, 0}, e0, e1, (k & 1) ? silk : silk.darkened(0.08f));
        }
    }
    std::vector<std::pair<Vector3, Vector3>> lines;
    for (size_t si = 0; si < w.ships.size(); ++si) {
        const Ship& s = w.ships[si];
        if (!s.carrier || len(s.pos - O_) > 6000) continue;
        const Quat q = s.rot();
        const V3 X = q.rotate({1, 0, 0}), Y = q.rotate({0, 1, 0}), Z = q.rotate({0, 0, 1});
        // bomb holes in the flight deck, planked over little by little by the repair parties
        for (const DeckHole& h : s.holes) {
            const V3 c = s.toWorld({h.x, s.deckY + 0.06f, h.z});
            const float r = h.r * (h.repair < 1 ? 1.0f : 0.8f);
            const Color k = h.repair < 1 ? rgba(18, 14, 12) : rgba(70, 62, 50);
            for (int i = 0; i < 12; ++i) {
                const float a0 = 2 * kPi * float(i) / 12, a1 = 2 * kPi * float(i + 1) / 12;
                tri(c, c + (X * std::cos(a0) + Z * std::sin(a0)) * r, c + (X * std::cos(a1) + Z * std::sin(a1)) * r, k);
            }
        }
        // the Landing Signal Officer on his platform at the port quarter, facing aft, paddles up
        if (s.side == Nation::USN && !s.sinking) {
            float la = 0, ra = 0;
            const bool mine = int(si) == w.carrier;
            const Lso sig = mine && w.lso.active ? w.lso.signal : Lso::Roger;
            const float wave = std::sin(time * 9) * 0.35f;
            switch (sig) {
            case Lso::High: case Lso::TooHigh: la = ra = 0.75f; break;
            case Lso::Low: case Lso::TooLow: la = ra = -0.75f; break;
            case Lso::Fast: la = ra = -0.5f + wave; break;
            case Lso::Slow: la = ra = wave * 0.6f; break;
            case Lso::ComeLeft: la = 0.6f; ra = -0.6f; break;
            case Lso::ComeRight: la = -0.6f; ra = 0.6f; break;
            case Lso::Cut: la = -1.2f; ra = 1.0f; break;
            case Lso::WaveOff: la = ra = 1.3f + wave; break;
            default: break;
            }
            const V3 base = s.toWorld({s.deckAft + 16, s.deckY - 0.2f, -s.deckHalfW - 1.2f});
            const Color khaki = rgba(200, 190, 140), skin = rgba(200, 160, 120), paddle = rgba(245, 120, 40);
            obox(base + Y * 0.5f, {0.14f, 0.5f, 0.22f}, X, Y, Z, khaki);              // legs
            obox(base + Y * 1.3f, {0.14f, 0.32f, 0.24f}, X, Y, Z, khaki);             // torso
            obox(base + Y * 1.78f, {0.11f, 0.12f, 0.1f}, X, Y, Z, skin);              // head
            for (int sd = -1; sd <= 1; sd += 2) {   // facing aft: his right arm is toward port
                const float ang = sd < 0 ? ra : la;
                const V3 sh = base + Y * 1.55f + Z * (float(sd) * 0.26f);
                const V3 dir = Z * (float(sd) * std::cos(ang)) + Y * std::sin(ang);
                const V3 hand = sh + dir * 0.65f;
                obox((sh + hand) * 0.5f, {0.05f, 0.05f, 0.33f}, X, norm(cross(dir, X)), dir, khaki);
                obox(hand + dir * 0.15f, {0.02f, 0.24f, 0.24f}, X, Y, Z, paddle);
            }
            // the canvas screen behind him
            obox(base + Y * 1.2f + X * 0.9f, {0.03f, 1.0f, 1.2f}, X, Y, Z, rgba(60, 58, 52));
        }
    }
    // an arresting wire paying out behind a trapped aircraft
    for (const auto& ap : w.aircraft) {
        const Aircraft& a = *ap;
        if (a.trappedWire < 0 || a.carrierId < 0 || a.carrierId >= int(w.ships.size())) continue;
        const Ship& s = w.ships[size_t(a.carrierId)];
        if (size_t(a.trappedWire) >= s.wires.size() || len(a.pos - O_) > 3000) continue;
        const float x = s.wires[size_t(a.trappedWire)];
        const V3 hook = a.toWorld(a.def->hookPoint);
        const V3 L0 = s.toWorld({x, s.deckY + 0.12f, -s.wireHalfW}), R0 = s.toWorld({x, s.deckY + 0.12f, s.wireHalfW});
        lines.push_back({G(L0 - O_), G(hook - O_)});
        lines.push_back({G(hook - O_), G(R0 - O_)});
    }
    if (!lit.empty()) {
        imLit_->surface_begin(Mesh::PRIMITIVE_TRIANGLES, litMat_);
        for (const L& v : lit) { imLit_->surface_set_color(v.c); imLit_->surface_set_normal(v.n); imLit_->surface_add_vertex(v.p); }
        imLit_->surface_end();
    }
    if (!lines.empty()) {
        imLit_->surface_begin(Mesh::PRIMITIVE_LINES, lineMat_);
        for (auto& l : lines) {
            imLit_->surface_set_color(Color(0.1f, 0.1f, 0.1f)); imLit_->surface_add_vertex(l.first);
            imLit_->surface_set_color(Color(0.1f, 0.1f, 0.1f)); imLit_->surface_add_vertex(l.second);
        }
        imLit_->surface_end();
    }
}

// ============================================================ frame
void Scene::sync(const World& w, const CameraState& cam, float time) {
    O_ = cam.eye; fwd_ = cam.fwd; up_ = cam.up; right_ = norm(cross(cam.fwd, cam.up));
    const Vector2 vp = camera_->get_viewport()->get_visible_rect().size;
    aspect_ = vp.y > 0 ? vp.x / vp.y : 16.0f / 9.0f;
    tanHalf_ = std::tan(cam.fovy * 0.5f * kDeg);
    inCloud_ = 0;
    alpha_.clear(); glow_.clear();

    // camera at the origin
    camera_->set_transform(Transform3D(Basis(G(right_), G(up_), -G(fwd_)), Vector3()));
    camera_->set_fov(cam.fovy);
    const bool cockpit = cam.view == View::Cockpit || cam.view == View::Padlock;
    camera_->set_near(cockpit ? 0.12f : 0.4f);

    // ocean: the plane follows the eye, its texture coordinates stay with the water
    ocean_->set_position(Vector3(0, -O_.y, 0));
    const Vector3 Og = G(O_) + Vector3(time * 0.6f, 0, time * 0.25f);   // a slow drift of the ripple pattern downwind
    auto frac = [](float v) { return v - std::floor(v); };
    oceanMat_->set_uv1_offset(Vector3(frac(Og.x / 90.0f), 0, frac(Og.z / 90.0f)));
    const Vector3 O2 = G(O_) - Vector3(time * 1.1f, 0, time * 0.7f);
    oceanMat_->set_uv2_offset(Vector3(frac(O2.x / 11.0f), 0, frac(O2.z / 11.0f)));

    // ships
    while (ships_.size() < w.ships.size()) ships_.push_back(makeShipView(w.ships[ships_.size()]));
    for (size_t i = 0; i < w.ships.size(); ++i) {
        const Ship& s = w.ships[i];
        ShipView& v = ships_[i];
        const bool vis = len(s.pos - O_) < 50000 && s.pos.y > -60;
        v.root->set_visible(vis);
        if (!vis) continue;
        v.root->set_transform(GT(s.rot(), s.pos, O_));
        int engaged = -1;
        for (const auto& ap : w.aircraft) if (ap->trappedWire >= 0 && ap->carrierId == int(i)) engaged = ap->trappedWire;
        for (size_t k = 0; k < v.wires.size(); ++k) if (v.wires[k]) v.wires[k]->set_visible(int(k) != engaged);
        if (v.barrier) v.barrier->set_visible(s.barrierUp);
        // the gunhouses were built trained on their arc centre; local X is the training axis (up)
        for (size_t k = 0; k < v.turrets.size() && k < s.turrets.size(); ++k)
            if (v.turrets[k]) v.turrets[k]->set_transform(rotX(v.turretRest[k], -(s.turrets[k].train - s.turrets[k].arcCenter)));
        const int lvl = s.sinking ? 5 : s.integrity < 0.5f ? 2 : 0;
        if (lvl != v.dark) { v.dark = int8_t(lvl); setOverlay(v.root, lvl > 0 ? Ref<Material>(darkMat_[lvl]) : Ref<Material>(), true); }
        // the IJN carriers' deck landing lights
        if (s.side == Nation::IJN && s.carrier && len(s.pos - O_) < 8000)
            for (const LandingLight& L : s.landingLights)
                addPuff(s.toWorld(L.local), 0.9f, L.red ? Color(1.0f, 0.25f, 0.15f, 0.9f) : Color(0.3f, 1.0f, 0.4f, 0.9f), true);
    }

    syncLand(w);

    // aircraft
    while (aircraft_.size() < w.aircraft.size()) aircraft_.push_back(makeAircraftView(w.aircraft[aircraft_.size()]->def->type));
    for (size_t i = 0; i < w.aircraft.size(); ++i) {
        const Aircraft& a = *w.aircraft[i];
        AircraftView& v = aircraft_[i];
        const bool vis = a.status != Status::Sunk && a.pos.y > -4 && len(a.pos - O_) < 9000;
        v.root->set_visible(vis);
        if (vis) poseAircraft(v, a, cockpit && int(i) == w.player);
    }

    // debris: pieces of airframe tumbling away (a fresh copy of the part and everything hinged to it)
    if (debris_.size() > w.debris.size()) {
        for (size_t i = w.debris.size(); i < debris_.size(); ++i) if (debris_[i].root) debris_[i].root->queue_free();
        debris_.resize(w.debris.size());
    }
    debris_.resize(w.debris.size());
    for (size_t i = 0; i < w.debris.size(); ++i) {
        const Debris& d = w.debris[i];
        DebrisView& v = debris_[i];
        if (!v.root || v.type != d.type || v.part != d.part) {
            if (v.root) v.root->queue_free();
            v = DebrisView{memnew(Node3D), d.type, d.part};
            root_->add_child(v.root);
            const char* name = partNodeName(d.part);
            if (name && acScenes_[int(d.type)].is_valid()) {
                Node3D* inst = Object::cast_to<Node3D>(acScenes_[int(d.type)]->instantiate());
                if (Node3D* piece = Object::cast_to<Node3D>(inst->find_child(name, true, false))) {
                    Transform3D xf = piece->get_transform();
                    for (Node* p = piece->get_parent(); p && p != inst; p = p->get_parent())
                        if (auto* p3 = Object::cast_to<Node3D>(p)) xf = p3->get_transform() * xf;
                    piece->get_parent()->remove_child(piece);
                    v.root->add_child(piece);
                    piece->set_transform(xf);
                    if (d.burning) setOverlay(piece, darkMat_[5], true);
                }
                memdelete(inst);
            }
        }
        const bool vis = len(d.pos - O_) < 4000;
        v.root->set_visible(vis);
        if (vis) v.root->set_transform(GT(d.rot, d.pos - d.rot.rotate(center(aircraftDef(d.type).parts[d.part].box)), O_));
    }

    // ---- sprites: clouds, smoke, flak, splashes, tracers, muzzle flashes, hit marks ----
    clouds(time);
    for (const Puff& p : puffs_) {
        const float t = p.age / p.life;
        addPuff(p.pos, lerpf(p.size0, p.size1, std::sqrt(t)), mixc(p.c0, p.c1, t), p.glow);
    }
    for (const Effect& e : w.effects) {
        const float t = clampf(e.age / std::max(e.life, 1e-3f), 0, 1);
        switch (e.kind) {
        case FxKind::Flak: {
            const float grow = std::sqrt(std::min(1.0f, e.age / 0.4f));
            if (e.age < 0.12f) addPuff(e.pos, e.size * 0.6f, rgba(255, 200, 120), true);
            addPuff(e.pos + w.wind * e.age, e.size * (0.4f + 0.8f * grow) + e.age * 0.6f, rgba(22, 20, 20, int(230 * (1 - t * t))), false);
            break;
        }
        case FxKind::Explosion: case FxKind::DeckHit:
            addPuff(e.pos, e.size * (0.5f + t), rgba(255, 190, 90, int(255 * (1 - t))), true);
            addPuff(e.pos + V3{0, e.size * t, 0}, e.size * (0.8f + 1.5f * t), rgba(40, 36, 34, int(200 * (1 - t))), false);
            break;
        case FxKind::Fireball:
            addPuff(e.pos, e.size * (0.6f + 0.6f * t), mixc(rgba(255, 220, 120), rgba(200, 60, 20, 0), t), true);
            addPuff(e.pos + V3{0, e.size * t * 1.5f, 0}, e.size * (0.7f + 1.8f * t), rgba(30, 28, 26, int(210 * (1 - t))), false);
            break;
        case FxKind::HitSpark: case FxKind::MuzzleFlash:
            addPuff(e.pos, e.size * (1 - t * 0.5f), rgba(255, 230, 150, int(255 * (1 - t))), true);
            break;
        case FxKind::Smoke:
            addPuff(e.pos, e.size * (0.5f + t), rgba(90, 90, 90, int(160 * (1 - t))), false);
            break;
        case FxKind::Splash: case FxKind::BigSplash: case FxKind::WaterImpact: case FxKind::TorpedoHit: {
            const float k = e.kind == FxKind::TorpedoHit ? 6.0f : e.kind == FxKind::BigSplash ? 3.5f : 2.0f;
            const float h = e.size * k * std::sin(std::min(1.0f, t * 1.6f) * kPi * 0.5f) * (1 - t * 0.4f);
            addColumn(V3{e.pos.x, 0, e.pos.z}, std::max(h, 0.5f), e.size * (e.kind == FxKind::TorpedoHit ? 1.6f : 1.0f), rgba(236, 240, 244, int(220 * (1 - t))));
            if (e.kind == FxKind::TorpedoHit && t < 0.3f) addPuff(e.pos + V3{0, 3, 0}, e.size * 1.5f, rgba(255, 200, 120, int(255 * (1 - t / 0.3f))), true);
            break;
        }
        case FxKind::ShellSplash: {   // a shell's fall of shot: a tall white column, the bigger the gun the taller
            const float h = e.size * 2.6f * std::sin(std::min(1.0f, t * 1.4f) * kPi * 0.5f) * (1 - t * 0.35f);
            addColumn(V3{e.pos.x, 0, e.pos.z}, std::max(h, 0.5f), e.size * 0.6f, rgba(236, 240, 244, int(225 * (1 - t))));
            break;
        }
        case FxKind::Dust:   // bullet strikes and shell bursts kicking up coral and earth
            addPuff(e.pos + V3{0, e.size * 0.8f * t, 0}, e.size * (0.4f + 1.1f * std::sqrt(t)), rgba(170, 150, 118, int(190 * (1 - t))), false);
            break;
        case FxKind::GroundBlast: {   // a bomb on land: the flash, a column of earth and coral, black smoke
            if (t < 0.12f) addPuff(e.pos + V3{0, e.size * 0.3f, 0}, e.size * 0.9f, rgba(255, 210, 130, int(255 * (1 - t / 0.12f))), true);
            const float h = e.size * 2.2f * std::sin(std::min(1.0f, t * 2.0f) * kPi * 0.5f);
            addColumn(e.pos, std::max(h, 0.5f), e.size * 0.55f, rgba(120, 100, 76, int(220 * (1 - t))));
            addPuff(e.pos + V3{0, h * 0.8f, 0}, e.size * (0.6f + 0.9f * t), rgba(60, 52, 44, int(200 * (1 - t))), false);
            break;
        }
        case FxKind::GunFlash:   // a ship's or a gun pit's muzzle blast: flame, then a brown cordite cloud
            if (t < 0.35f) addPuff(e.pos, e.size * (0.6f + t), rgba(255, 200, 110, int(255 * (1 - t / 0.35f))), true);
            addPuff(e.pos + e.vel * e.age, e.size * (0.5f + 1.2f * t), rgba(120, 108, 92, int(150 * (1 - t))), false);
            break;
        case FxKind::Sanshiki: {   // the Type 3 incendiary shell: a white burst and burning streamers falling in a cone
            if (t < 0.15f) addPuff(e.pos, e.size * 0.5f, rgba(255, 240, 200, int(255 * (1 - t / 0.15f))), true);
            addPuff(e.pos + e.vel * e.age, e.size * (0.3f + 0.4f * t), rgba(225, 222, 215, int(180 * (1 - t))), false);
            if (t < 0.7f)
                for (int k = 0; k < 10; ++k) {
                    const float a = float(k) * 0.628f + e.pos.x * 0.01f;
                    const V3 dir = norm(norm(e.vel) + V3{std::cos(a), -0.4f, std::sin(a)} * 0.7f);
                    const V3 tip = e.pos + dir * (e.size * 0.9f * std::sqrt(t / 0.7f)) + V3{0, -4.9f * e.age * e.age, 0};
                    addStreak(tip, tip - dir * (e.size * 0.25f), 0.6f, rgba(255, 170, 70, int(230 * (1 - t / 0.7f))), true);
                }
            break;
        }
        }
    }
    for (const Projectile& p : w.bullets) {
        if (!p.alive) continue;
        const AmmoDef& ad = ammoDef(p.kind);
        if (!ad.tracer) continue;
        const V3 b = p.pos - norm(p.vel) * std::min(len(p.vel) * 0.03f, 24.0f);
        const float d = len(p.pos - O_);
        if (d > 6000) continue;
        Color c = p.side == Nation::USN ? rgba(255, 120, 60, 235) : rgba(255, 235, 170, 235);
        if (p.kind == A_BOFORS || p.kind == A_OERLIKON) c = rgba(255, 95, 70, 235);
        addStreak(p.pos, b, std::max(0.07f, d * 0.0011f), c, true);
    }
    for (const Shell& sh : w.shells) {   // naval and AA shells in flight: a faint dark streak
        if (!sh.alive) continue;
        const float d = len(sh.pos - O_);
        if (d > 7000) continue;
        addStreak(sh.pos, sh.pos - sh.vel * 0.025f, std::max(0.1f, d * 0.0009f) * (sh.caliber > 300 ? 1.8f : 1.0f), rgba(50, 46, 42, 150), false);
    }
    for (const auto& ap : w.aircraft) {
        const Aircraft& a = *ap;
        const float dist = len(a.pos - O_);
        if (dist > 1500 || !a.alive()) continue;
        if (a.ctl.fire && a.status == Status::Flying)
            for (size_t g = 0; g < a.def->guns.size(); ++g)
                if (a.gunUsable(int(g)) && a.gunCooldown[g] > 0 && (int(w.time * 60) + int(g)) % 2 == 0)
                    addPuff(a.toWorld(a.def->guns[g].pos + V3{0.3f, 0, 0}), a.def->guns[g].rof > 14 ? 0.35f : 0.5f, rgba(255, 210, 120, 220), true);
        if (dist > 160) continue;
        // bullet holes, lifted to the skin on the side facing the eye
        const V3 camB = a.toBody(O_);
        const size_t first = a.marks.size() > 160 ? a.marks.size() - 160 : 0;
        for (size_t k = first; k < a.marks.size(); ++k) {
            const HitMark& hm = a.marks[k];
            if (hm.part >= 0 && a.parts[hm.part].detached) continue;
            V3 bp = hm.pos;
            const PartKind kind = hm.part >= 0 ? a.def->parts[hm.part].kind : PartKind::Fuselage;
            if (kind == PartKind::Panel || kind == PartKind::ControlSurface || kind == PartKind::FuelTank) {
                bp.y += (camB.y > bp.y ? 1.0f : -1.0f) * 0.16f;
            } else {
                const V3 radial = norm(V3{0, camB.y - bp.y, camB.z - bp.z});
                const Box& bx = hm.part >= 0 ? a.def->parts[hm.part].box : a.def->parts[P_FUS_FWD].box;
                bp = V3{bp.x, 0, 0} + radial * (std::max(bx.hi.y - bx.lo.y, bx.hi.z - bx.lo.z) * 0.5f + 0.03f);
            }
            const float sz = std::max(hm.size, 0.05f) * (hm.burn ? 1.0f : 0.8f);
            addPuff(a.toWorld(bp), sz, hm.burn ? rgba(20, 16, 14, 230) : rgba(12, 12, 12, 255), false);
        }
    }
    flushSprites();
    dynamicGeometry(w, time);
}

}  // namespace fd
