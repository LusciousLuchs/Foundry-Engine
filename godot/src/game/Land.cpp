// Islands and the ground war, render side: terrain meshes built once from the simulation's heightfields, the
// jungle canopy as the raised surface the simulation also treats as solid, palms and jungle crowns as tiled
// multimeshes that fade out with distance, revetments, the trucks, tanks, gun pits and buildings as instances of
// the Blender models, and the infantry as four multimeshes (Marines and Japanese soldiers, standing and prone).
#include "Scene.hpp"

#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/geometry_instance3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/sphere_mesh.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>

namespace fd {
using namespace godot;
using namespace pac;

namespace {

float hashf(int x, int z, int s) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(z) * 668265263u + uint32_t(s) * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xFFFFFF) / float(0xFFFFFF);
}

Transform3D rotX(const Transform3D& rest, float ang) { return rest * Transform3D(Basis(Vector3(1, 0, 0), ang), Vector3()); }

void overlay(Node* n, const Ref<Material>& m) {
    if (auto* gi = Object::cast_to<GeometryInstance3D>(n)) gi->set_material_overlay(m);
    for (int i = 0; i < n->get_child_count(); ++i) overlay(n->get_child(i), m);
}

// The first mesh in an imported model, with its transform relative to the scene root.
Ref<Mesh> modelMesh(const String& key, Transform3D* xfOut = nullptr) {
    Ref<PackedScene> ps = ResourceLoader::get_singleton()->load(String("res://assets/models/") + key + ".glb");
    if (ps.is_null()) { UtilityFunctions::push_error("Flight Deck: cannot load model ", key); return Ref<Mesh>(); }
    Node* inst = ps->instantiate();
    Ref<Mesh> out;
    std::vector<Node*> stack{inst};
    while (!stack.empty() && out.is_null()) {
        Node* n = stack.back(); stack.pop_back();
        if (auto* mi = Object::cast_to<MeshInstance3D>(n)) {
            out = mi->get_mesh();
            if (xfOut) {
                Transform3D xf = mi->get_transform();
                for (Node* p = mi->get_parent(); p && p != inst; p = p->get_parent())
                    if (auto* p3 = Object::cast_to<Node3D>(p)) xf = p3->get_transform() * xf;
                *xfOut = xf;
            }
        }
        for (int i = n->get_child_count() - 1; i >= 0; --i) stack.push_back(n->get_child(i));
    }
    memdelete(inst);
    return out;
}

Color surfaceColor(Surface s, float jitter) {
    Color c;
    switch (s) {
    case Surface::Reef: c = Color(0.70f, 0.66f, 0.52f); break;
    case Surface::Sand: c = Color(0.86f, 0.80f, 0.64f); break;
    case Surface::Grass: c = Color(0.50f, 0.54f, 0.27f); break;     // kunai grass
    case Surface::Jungle: c = Color(0.15f, 0.27f, 0.10f); break;    // the canopy, seen from above
    case Surface::Runway: c = Color(0.86f, 0.85f, 0.79f); break;    // rolled coral
    case Surface::Road: c = Color(0.74f, 0.69f, 0.56f); break;
    case Surface::Rock: c = Color(0.42f, 0.40f, 0.36f); break;
    case Surface::Camp: c = Color(0.56f, 0.51f, 0.38f); break;
    default: c = Color(0.3f, 0.3f, 0.3f); break;
    }
    return c * (0.9f + 0.2f * jitter);
}

// Jungle cells (palms on the beach are trees instead): the canopy top, as solid to the simulation as the ground.
bool jungle(const Island& isl, int i) {
    return isl.h[size_t(i)] > 0 && isl.canopy[size_t(i)] > 0 && Surface(isl.surf[size_t(i)]) == Surface::Jungle;
}
float canopyTop(const Island& isl, int i) { return isl.h[size_t(i)] + float(isl.canopy[size_t(i)]); }

}  // namespace

void Scene::loadLandAssets() {
    ResourceLoader* rl = ResourceLoader::get_singleton();
    for (int t = 0; t < int(UnitType::COUNT); ++t) {
        const UnitDef& d = unitDef(UnitType(t));
        if (d.infantry) continue;
        const String path = String("res://assets/models/") + d.key + ".glb";
        unitScenes_[t] = rl->load(path);
        if (unitScenes_[t].is_null()) UtilityFunctions::push_error("Flight Deck: cannot load ", path);
    }
    const char* soldiers[4] = {"marine", "marine_prone", "ija", "ija_prone"};
    for (int i = 0; i < 4; ++i) {
        soldierMesh_[i] = modelMesh(soldiers[i]);
        soldierMM_[i].instantiate();
        soldierMM_[i]->set_transform_format(MultiMesh::TRANSFORM_3D);
        soldierMM_[i]->set_mesh(soldierMesh_[i]);
        soldierMM_[i]->set_instance_count(0);
        auto* mi = memnew(MultiMeshInstance3D);
        mi->set_multimesh(soldierMM_[i]);
        mi->set_custom_aabb(AABB(Vector3(-1e5f, -1e5f, -1e5f), Vector3(2e5f, 2e5f, 2e5f)));
        root_->add_child(mi);
    }
    palmMesh_ = modelMesh("tree_palm");
    revetMesh_ = modelMesh("revetment");
    Ref<SphereMesh> crown; crown.instantiate();
    crown->set_radius(1); crown->set_height(1.4f); crown->set_radial_segments(8); crown->set_rings(4);
    crownMat_.instantiate();
    crownMat_->set_albedo(Color(1, 1, 1));
    crownMat_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);   // the multimesh's per-tree colour
    crownMat_->set_roughness(0.95f);
    crown->set_material(crownMat_);
    crownMesh_ = crown;

    terrainMat_.instantiate();
    terrainMat_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
    terrainMat_->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true);
    terrainMat_->set_roughness(0.95f);
    terrainMat_->set_specular(0.2f);
    canopyMat_.instantiate();
    canopyMat_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
    canopyMat_->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true);
    canopyMat_->set_roughness(1.0f);
    canopyMat_->set_specular(0.1f);
    reefMat_.instantiate();
    reefMat_->set_flag(BaseMaterial3D::FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
    reefMat_->set_flag(BaseMaterial3D::FLAG_SRGB_VERTEX_COLOR, true);
    reefMat_->set_transparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
    reefMat_->set_roughness(0.15f);
    reefMat_->set_cull_mode(BaseMaterial3D::CULL_DISABLED);
}

IslandView Scene::makeIslandView(const Island& isl) {
    IslandView v;
    v.root = memnew(Node3D);
    v.root->set_name(String("Island_") + isl.name.c_str());
    root_->add_child(v.root);
    const int n = isl.n;
    const V3 C = isl.center;
    auto local = [&](int ix, int iz, float y) { return G(V3{-isl.half + float(ix) * isl.cell, y, -isl.half + float(iz) * isl.cell}); };
    auto H = [&](int ix, int iz) { return isl.h[size_t(std::clamp(iz, 0, n - 1) * n + std::clamp(ix, 0, n - 1))]; };

    // ---- terrain: every grid point that is above water or next to one ----
    std::vector<int> vid(size_t(n) * size_t(n), -1);
    PackedVector3Array P, N; PackedColorArray K; PackedInt32Array I;
    auto vert = [&](int ix, int iz) {
        const int i = iz * n + ix;
        if (vid[size_t(i)] >= 0) return vid[size_t(i)];
        const float y = H(ix, iz);
        P.push_back(local(ix, iz, y));
        const float gx = (H(ix + 1, iz) - H(ix - 1, iz)) / (2 * isl.cell), gz = (H(ix, iz + 1) - H(ix, iz - 1)) / (2 * isl.cell);
        N.push_back(G(norm(V3{-gx, 1, -gz})));
        Surface s = Surface(isl.surf[size_t(i)]);
        if (isl.h[size_t(i)] <= 0) s = Surface::Reef;
        const float j = hashf(ix, iz, isl.id);
        Color c = surfaceColor(s, j);
        if (s == Surface::Jungle) c = Color(0.20f, 0.24f, 0.12f) * (0.85f + 0.3f * j);   // the forest floor, where it shows
        K.push_back(c);
        vid[size_t(i)] = int(P.size()) - 1;
        return vid[size_t(i)];
    };
    for (int iz = 0; iz < n - 1; ++iz)
        for (int ix = 0; ix < n - 1; ++ix) {
            const float h00 = isl.h[size_t(iz * n + ix)], h10 = isl.h[size_t(iz * n + ix + 1)];
            const float h01 = isl.h[size_t((iz + 1) * n + ix)], h11 = isl.h[size_t((iz + 1) * n + ix + 1)];
            if (std::max(std::max(h00, h10), std::max(h01, h11)) < -0.4f) continue;   // under the (opaque) sea
            // grid x (sim north) runs to Godot -Z, grid z (east) to +X: (00, 10, 11) is clockwise from above
            const int a = vert(ix, iz), b = vert(ix, iz + 1), c = vert(ix + 1, iz + 1), d = vert(ix + 1, iz);
            I.push_back(a); I.push_back(d); I.push_back(c);
            I.push_back(a); I.push_back(c); I.push_back(b);
        }
    if (!I.is_empty()) {
        Array arr; arr.resize(Mesh::ARRAY_MAX);
        arr[Mesh::ARRAY_VERTEX] = P; arr[Mesh::ARRAY_NORMAL] = N; arr[Mesh::ARRAY_COLOR] = K; arr[Mesh::ARRAY_INDEX] = I;
        Ref<ArrayMesh> am; am.instantiate();
        am->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arr);
        am->surface_set_material(0, terrainMat_);
        auto* mi = memnew(MeshInstance3D);
        mi->set_mesh(am);
        v.root->add_child(mi);
    }

    // ---- the jungle canopy: a surface over every all-jungle grid square, walls of foliage where it ends ----
    {
        PackedVector3Array CP, CN; PackedColorArray CK; PackedInt32Array CI;
        std::vector<int> cid(size_t(n) * size_t(n), -1);
        auto CH = [&](int ix, int iz) {
            const int i = std::clamp(iz, 0, n - 1) * n + std::clamp(ix, 0, n - 1);
            return jungle(isl, i) ? canopyTop(isl, i) : isl.h[size_t(i)] + 6.0f;
        };
        // the forest edge must not follow the grid: every canopy point is pushed about by up to 40% of a cell
        auto jl = [&](int ix, int iz, float y, V3 out = {}) {
            const float jx = (hashf(ix, iz, 21) - 0.5f) * 0.8f * isl.cell, jz = (hashf(ix, iz, 22) - 0.5f) * 0.8f * isl.cell;
            return G(V3{-isl.half + float(ix) * isl.cell + jx + out.x, y, -isl.half + float(iz) * isl.cell + jz + out.z});
        };
        auto cv = [&](int ix, int iz) {
            const int i = iz * n + ix;
            if (cid[size_t(i)] >= 0) return cid[size_t(i)];
            CP.push_back(jl(ix, iz, canopyTop(isl, i) + 2.5f * (hashf(ix, iz, 11) - 0.5f)));
            const float gx = (CH(ix + 1, iz) - CH(ix - 1, iz)) / (2 * isl.cell), gz = (CH(ix, iz + 1) - CH(ix, iz - 1)) / (2 * isl.cell);
            CN.push_back(G(norm(V3{-gx * 0.5f, 1, -gz * 0.5f})));
            const float k = 0.72f + 0.5f * hashf(ix, iz, isl.id + 7) * (0.6f + 0.4f * hashf(ix / 3, iz / 3, 2));
            CK.push_back(Color(0.15f * k, 0.28f * k, 0.10f * k));
            cid[size_t(i)] = int(CP.size()) - 1;
            return cid[size_t(i)];
        };
        auto sq = [&](int ix, int iz) {
            return ix >= 0 && iz >= 0 && ix < n - 1 && iz < n - 1 && jungle(isl, iz * n + ix) && jungle(isl, iz * n + ix + 1) &&
                   jungle(isl, (iz + 1) * n + ix) && jungle(isl, (iz + 1) * n + ix + 1);
        };
        // a wall from canopy top down to the ground between two grid points (its own vertices: flat-shaded, darker)
        auto wall = [&](int ax, int az, int bx, int bz, V3 outward) {
            const int ia = az * n + ax, ib = bz * n + bx;
            const int base = int(CP.size());
            CP.push_back(jl(ax, az, canopyTop(isl, ia) + 2.5f * (hashf(ax, az, 11) - 0.5f))); CP.push_back(jl(bx, bz, canopyTop(isl, ib) + 2.5f * (hashf(bx, bz, 11) - 0.5f)));
            CP.push_back(jl(bx, bz, isl.h[size_t(ib)] - 0.5f, outward * 5.0f)); CP.push_back(jl(ax, az, isl.h[size_t(ia)] - 0.5f, outward * 5.0f));
            const Vector3 nn = G(norm(outward + V3{0, 0.6f, 0}));
            const float k = 0.75f + 0.25f * hashf(ax, az, 13);
            for (int q = 0; q < 4; ++q) { CN.push_back(nn); CK.push_back(q < 2 ? Color(0.26f * k, 0.42f * k, 0.16f * k) : Color(0.20f, 0.30f, 0.12f)); }
            CI.push_back(base); CI.push_back(base + 2); CI.push_back(base + 1);
            CI.push_back(base); CI.push_back(base + 3); CI.push_back(base + 2);
        };
        for (int iz = 0; iz < n - 1; ++iz)
            for (int ix = 0; ix < n - 1; ++ix) {
                if (!sq(ix, iz)) continue;
                const int a = cv(ix, iz), b = cv(ix, iz + 1), c = cv(ix + 1, iz + 1), d = cv(ix + 1, iz);
                CI.push_back(a); CI.push_back(d); CI.push_back(c);
                CI.push_back(a); CI.push_back(c); CI.push_back(b);
                // walls on the open sides (winding: outward faces clockwise as seen from outside)
                if (!sq(ix - 1, iz)) wall(ix, iz + 1, ix, iz, {-1, 0, 0});
                if (!sq(ix + 1, iz)) wall(ix + 1, iz, ix + 1, iz + 1, {1, 0, 0});
                if (!sq(ix, iz - 1)) wall(ix, iz, ix + 1, iz, {0, 0, -1});
                if (!sq(ix, iz + 1)) wall(ix + 1, iz + 1, ix, iz + 1, {0, 0, 1});
            }
        if (!CI.is_empty()) {
            Array arr; arr.resize(Mesh::ARRAY_MAX);
            arr[Mesh::ARRAY_VERTEX] = CP; arr[Mesh::ARRAY_NORMAL] = CN; arr[Mesh::ARRAY_COLOR] = CK; arr[Mesh::ARRAY_INDEX] = CI;
            Ref<ArrayMesh> am; am.instantiate();
            am->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arr);
            am->surface_set_material(0, canopyMat_);
            auto* mi = memnew(MeshInstance3D);
            mi->set_mesh(am);
            v.root->add_child(mi);
        }
    }

    // ---- the reef flat and lagoon: pale water over the coral, a translucent sheet just above the sea ----
    {
        PackedVector3Array RP; PackedColorArray RK; PackedInt32Array RI;
        std::vector<int> rid(size_t(n) * size_t(n), -1);
        auto rv = [&](int ix, int iz) {
            const int i = iz * n + ix;
            if (rid[size_t(i)] >= 0) return rid[size_t(i)];
            const float h = isl.h[size_t(i)];
            RP.push_back(local(ix, iz, 0.06f));
            const float a = h > 0 ? 0.0f : clampf(0.75f * (1.0f + h / 4.0f), 0, 0.75f);
            RK.push_back(Color(0.42f, 0.78f, 0.74f, a));
            rid[size_t(i)] = int(RP.size()) - 1;
            return rid[size_t(i)];
        };
        for (int iz = 0; iz < n - 1; iz += 1)
            for (int ix = 0; ix < n - 1; ix += 1) {
                const float h00 = isl.h[size_t(iz * n + ix)], h11 = isl.h[size_t((iz + 1) * n + ix + 1)];
                const float h10 = isl.h[size_t(iz * n + ix + 1)], h01 = isl.h[size_t((iz + 1) * n + ix)];
                const float lo = std::min(std::min(h00, h10), std::min(h01, h11)), hi = std::max(std::max(h00, h10), std::max(h01, h11));
                if (hi < -4.0f || lo > 0.0f) continue;
                const int a = rv(ix, iz), b = rv(ix, iz + 1), c = rv(ix + 1, iz + 1), d = rv(ix + 1, iz);
                RI.push_back(a); RI.push_back(d); RI.push_back(c);
                RI.push_back(a); RI.push_back(c); RI.push_back(b);
            }
        if (!RI.is_empty()) {
            Array arr; arr.resize(Mesh::ARRAY_MAX);
            PackedVector3Array RN; RN.resize(RP.size());
            for (int64_t k = 0; k < RP.size(); ++k) RN.set(k, Vector3(0, 1, 0));
            arr[Mesh::ARRAY_VERTEX] = RP; arr[Mesh::ARRAY_NORMAL] = RN; arr[Mesh::ARRAY_COLOR] = RK; arr[Mesh::ARRAY_INDEX] = RI;
            Ref<ArrayMesh> am; am.instantiate();
            am->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES, arr);
            am->surface_set_material(0, reefMat_);
            auto* mi = memnew(MeshInstance3D);
            mi->set_mesh(am);
            mi->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
            v.root->add_child(mi);
        }
    }

    // ---- trees, in 1 km tiles that are drawn only near the eye ----
    const float tile = 1000;
    const int tiles = int(std::ceil(2 * isl.half / tile));
    std::vector<std::vector<Transform3D>> palms(size_t(tiles * tiles)), crowns(size_t(tiles * tiles));
    std::vector<std::vector<Color>> crownCol(size_t(tiles * tiles));
    for (int iz = 0; iz < n; ++iz)
        for (int ix = 0; ix < n; ++ix) {
            const int i = iz * n + ix;
            const float can = float(isl.canopy[size_t(i)]), h = isl.h[size_t(i)];
            if (can <= 0 || h <= 0) continue;
            const Surface s = Surface(isl.surf[size_t(i)]);
            const float jx = (hashf(ix, iz, 3) - 0.5f) * isl.cell * 0.8f, jz = (hashf(ix, iz, 4) - 0.5f) * isl.cell * 0.8f;
            const float x = -isl.half + float(ix) * isl.cell + jx, z = -isl.half + float(iz) * isl.cell + jz;
            const int t = std::clamp(int((x + isl.half) / tile), 0, tiles - 1) * tiles + std::clamp(int((z + isl.half) / tile), 0, tiles - 1);
            const float yaw = hashf(ix, iz, 5) * 6.2832f;
            if (s == Surface::Sand || isl.style == 1) {   // coconut palms: every beach cell, and through the coral islands' groves
                if (s != Surface::Sand && hashf(ix, iz, 6) > 0.35f) continue;
                const float sc = (can + 3.0f) / 20.0f;
                const float gy = isl.heightAt(C.x + x, C.z + z);
                palms[size_t(t)].push_back(Transform3D(Basis(Vector3(0, 1, 0), yaw).scaled(Vector3(sc, sc, sc)), G(V3{x, gy - 0.3f, z})));
                if (s == Surface::Sand && hashf(ix, iz, 8) > 0.5f) {   // and a second one leaning another way
                    const float sc2 = sc * 0.85f;
                    palms[size_t(t)].push_back(Transform3D(Basis(Vector3(0, 1, 0), yaw + 2.4f).scaled(Vector3(sc2, sc2, sc2)), G(V3{x + 6, gy - 0.3f, z - 4})));
                }
            } else if (s == Surface::Jungle) {   // emergent crowns over the canopy, and a ragged fringe along its edge
                bool edge = false;
                for (int q = 0; q < 4; ++q) {
                    const int qx = ix + (q == 0) - (q == 1), qz = iz + (q == 2) - (q == 3);
                    if (qx < 0 || qz < 0 || qx >= n || qz >= n || !jungle(isl, qz * n + qx)) edge = true;
                }
                if (!edge && hashf(ix, iz, 6) > 0.3f) continue;
                const float r = (edge ? 6.0f : 5.0f) + 4.0f * hashf(ix, iz, 7);
                const float top = canopyTop(isl, i) - (edge ? 3.0f : 0.0f);
                crowns[size_t(t)].push_back(Transform3D(Basis(Vector3(0, 1, 0), yaw).scaled(Vector3(r, r * 0.8f, r)), G(V3{x, top + r * 0.25f, z})));
                const float k = 0.75f + 0.5f * hashf(ix, iz, 9);
                crownCol[size_t(t)].push_back(Color(0.10f * k, 0.20f * k, 0.07f * k));
            }
        }
    auto layer = [&](const Ref<Mesh>& mesh, const std::vector<Transform3D>& xf, const std::vector<Color>* col, float range) {
        if (xf.empty() || mesh.is_null()) return;
        Ref<MultiMesh> mm; mm.instantiate();
        mm->set_transform_format(MultiMesh::TRANSFORM_3D);
        mm->set_use_colors(col != nullptr);
        mm->set_mesh(mesh);
        mm->set_instance_count(int(xf.size()));
        for (size_t k = 0; k < xf.size(); ++k) {
            mm->set_instance_transform(int(k), xf[k]);
            if (col) mm->set_instance_color(int(k), (*col)[k]);
        }
        auto* mi = memnew(MultiMeshInstance3D);
        mi->set_multimesh(mm);
        mi->set_cast_shadows_setting(GeometryInstance3D::SHADOW_CASTING_SETTING_OFF);
        mi->set_visibility_range_end(range);
        mi->set_visibility_range_end_margin(300);
        mi->set_visibility_range_fade_mode(GeometryInstance3D::VISIBILITY_RANGE_FADE_SELF);
        v.root->add_child(mi);
    };
    for (int t = 0; t < tiles * tiles; ++t) {
        layer(palmMesh_, palms[size_t(t)], nullptr, 3200);
        layer(crownMesh_, crowns[size_t(t)], &crownCol[size_t(t)], 5000);
    }
    // the revetments of the airfield
    std::vector<Transform3D> rev;
    for (const Revetment& r : isl.revetments)
        rev.push_back(Transform3D(GB(fromEuler(r.heading, 0, 0)), G(V3{r.pos.x - C.x, r.pos.y, r.pos.z - C.z})));
    layer(revetMesh_, rev, nullptr, 9000);
    return v;
}

UnitView Scene::makeUnitView(const GroundUnit& u) {
    UnitView v;
    const Ref<PackedScene>& ps = unitScenes_[int(u.type)];
    if (ps.is_null()) { v.root = memnew(Node3D); root_->add_child(v.root); return v; }
    v.root = Object::cast_to<Node3D>(ps->instantiate());
    root_->add_child(v.root);
    v.turret = Object::cast_to<Node3D>(v.root->find_child("Turret", true, false));
    if (v.turret) v.turretRest = v.turret->get_transform();
    return v;
}

void Scene::syncLand(const World& w) {
    while (islands_.size() < w.islands.size()) islands_.push_back(makeIslandView(w.islands[islands_.size()]));
    for (size_t i = 0; i < w.islands.size(); ++i) {
        const Island& isl = w.islands[i];
        const bool vis = len(V3{isl.center.x - O_.x, 0, isl.center.z - O_.z}) < 60000 + isl.half;
        islands_[i].root->set_visible(vis);
        if (vis) islands_[i].root->set_position(G(isl.center - O_));
    }

    // vehicles, guns and buildings
    while (units_.size() < w.units.size()) {
        const GroundUnit& u = w.units[units_.size()];
        units_.push_back(u.def().infantry ? UnitView{} : makeUnitView(u));
    }
    for (size_t i = 0; i < w.units.size(); ++i) {
        const GroundUnit& u = w.units[i];
        UnitView& v = units_[i];
        if (!v.root) continue;
        const UnitDef& d = u.def();
        const bool vis = len(u.pos - O_) < (d.structure ? 12000.0f : 7000.0f);
        v.root->set_visible(vis);
        if (!vis) continue;
        Transform3D xf = GT(fromEuler(u.heading, 0, 0), u.pos, O_);
        if (u.dead && d.structure && u.type != UnitType::TowerUS) xf.basis = xf.basis * Basis().scaled(Vector3(1.0f, 0.3f, 1.0f));   // knocked flat
        v.root->set_transform(xf);
        if (v.turret) v.turret->set_transform(rotX(v.turretRest, -u.turret));
        const int lvl = u.dead ? 6 : u.burn > 0 ? 3 : u.health < 0.5f ? 2 : 0;
        if (lvl != v.dark) { v.dark = int8_t(lvl); overlay(v.root, lvl > 0 ? Ref<Material>(darkMat_[lvl]) : Ref<Material>()); }
    }

    // infantry: standing or prone (the dead lie where they fell for a while)
    std::vector<Transform3D> xf[4];
    for (const GroundUnit& u : w.units) {
        const UnitDef& d = u.def();
        if (!d.infantry) continue;
        if (u.dead && u.deadTime > 240) continue;
        if (len(u.pos - O_) > 2500) continue;
        const bool prone = u.dead || u.state == UnitState::Prone;
        const int k = (u.side == Nation::USN ? 0 : 2) + (prone ? 1 : 0);
        V3 p = u.pos;
        if (!prone && u.state == UnitState::Move) p.y += 0.05f * std::fabs(std::sin(u.anim * 6.0f));
        float hdg = u.heading;
        if (u.dead) hdg += float(u.id % 7) * 0.9f;
        xf[k].push_back(GT(fromEuler(hdg, 0, 0), p, O_));
    }
    for (int k = 0; k < 4; ++k) {
        Ref<MultiMesh>& mm = soldierMM_[k];
        if (mm.is_null()) continue;
        if (mm->get_instance_count() < int(xf[k].size())) mm->set_instance_count(int(xf[k].size()) + 64);
        for (size_t j = 0; j < xf[k].size(); ++j) mm->set_instance_transform(int(j), xf[k][j]);
        mm->set_visible_instance_count(int(xf[k].size()));
    }
}

}  // namespace fd
