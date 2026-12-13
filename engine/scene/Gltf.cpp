#define CGLTF_IMPLEMENTATION
#include "../../third_party/cgltf/cgltf.h"
#include "scene/Gltf.hpp"
#include "scene/Animation.hpp"
#include "scene/BlendImport.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>

namespace foundry::scene {
namespace {

void xformPoint(const float* m, const float* p, float* o) { for (int r = 0; r < 3; ++r) o[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2] + m[12 + r]; }
void xformDir(const float* m, const float* p, float* o) { for (int r = 0; r < 3; ++r) o[r] = m[r] * p[0] + m[4 + r] * p[1] + m[8 + r] * p[2]; }
// inverse-transpose of the upper 3x3 (for normals), as a 4x4 with no translation
void normalMatrix(const float* m, float* n) {
    float a = m[0], b = m[4], c = m[8], d = m[1], e = m[5], f = m[9], g = m[2], h = m[6], i = m[10];
    float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g, D = -(b * i - c * h), E = a * i - c * g, F = -(a * h - b * g), G = b * f - c * e, H = -(a * f - c * d), I = a * e - b * d;
    float det = a * A + b * B + c * C; if (std::fabs(det) < 1e-20f) det = 1;
    // inverse = adj^T / det ; inverse-transpose = adj / det (cofactor matrix)
    std::memset(n, 0, 16 * sizeof(float)); n[15] = 1;
    n[0] = A / det; n[4] = B / det; n[8] = C / det;
    n[1] = D / det; n[5] = E / det; n[9] = F / det;
    n[2] = G / det; n[6] = H / det; n[10] = I / det;
}

} // namespace

// Split an affine matrix (no shear) into translation, rotation quaternion (x y z w) and scale.
void decomposeMatrix(const float* m, float* t, float* q, float* s) {
    t[0] = m[12]; t[1] = m[13]; t[2] = m[14];
    for (int c = 0; c < 3; ++c) s[c] = std::sqrt(m[c * 4] * m[c * 4] + m[c * 4 + 1] * m[c * 4 + 1] + m[c * 4 + 2] * m[c * 4 + 2]);
    const float det = m[0] * (m[5] * m[10] - m[9] * m[6]) - m[4] * (m[1] * m[10] - m[9] * m[2]) + m[8] * (m[1] * m[6] - m[5] * m[2]);
    if (det < 0) s[0] = -s[0];
    float R[9];
    for (int c = 0; c < 3; ++c) for (int r = 0; r < 3; ++r) R[c * 3 + r] = s[c] != 0 ? m[c * 4 + r] / s[c] : 0;
    // column-major R: element (row r, col c) = R[c*3+r]
    const float m00 = R[0], m11 = R[4], m22 = R[8], tr = m00 + m11 + m22;
    if (tr > 0) { float k = std::sqrt(tr + 1) * 2; q[3] = 0.25f * k; q[0] = (R[5] - R[7]) / k; q[1] = (R[6] - R[2]) / k; q[2] = (R[1] - R[3]) / k; }
    else if (m00 > m11 && m00 > m22) { float k = std::sqrt(1 + m00 - m11 - m22) * 2; q[3] = (R[5] - R[7]) / k; q[0] = 0.25f * k; q[1] = (R[3] + R[1]) / k; q[2] = (R[6] + R[2]) / k; }
    else if (m11 > m22) { float k = std::sqrt(1 + m11 - m00 - m22) * 2; q[3] = (R[6] - R[2]) / k; q[0] = (R[3] + R[1]) / k; q[1] = 0.25f * k; q[2] = (R[7] + R[5]) / k; }
    else { float k = std::sqrt(1 + m22 - m00 - m11) * 2; q[3] = (R[1] - R[3]) / k; q[0] = (R[6] + R[2]) / k; q[1] = (R[7] + R[5]) / k; q[2] = 0.25f * k; }
}


size_t GltfModel::triangleCount() const {
    size_t n = 0;
    for (const GltfNode& nd : nodes) if (nd.mesh >= 0) for (const auto& p : meshes[size_t(nd.mesh)].primitives) n += p.indices.size() / 3;
    return n;
}

bool loadGltf(const std::string& path, GltfModel& out, std::string& error) {
    if (isBlendPath(path)) {   // Blender file: export (or reuse the cached export) and load that
        std::string glb;
        if (!importBlend(path, glb, error)) return false;
        return loadGltf(glb, out, error);
    }
    out = GltfModel{};
    cgltf_options opt{};
    cgltf_data* data = nullptr;
    cgltf_result r = cgltf_parse_file(&opt, path.c_str(), &data);
    if (r != cgltf_result_success) { error = path + ": not a valid glTF file (cgltf error " + std::to_string(int(r)) + ")"; return false; }
    struct Free { cgltf_data* d; ~Free() { cgltf_free(d); } } guard{data};
    if ((r = cgltf_load_buffers(&opt, data, path.c_str())) != cgltf_result_success) { error = path + ": cannot load buffers (cgltf error " + std::to_string(int(r)) + ")"; return false; }
    if ((r = cgltf_validate(data)) != cgltf_result_success) { error = path + ": invalid glTF data (cgltf error " + std::to_string(int(r)) + ")"; return false; }
    const std::string dir = std::filesystem::path(path).parent_path().string();

    for (size_t i = 0; i < data->images_count; ++i) {
        const cgltf_image& im = data->images[i];
        GltfImage gi; if (im.mime_type) gi.mimeType = im.mime_type;
        if (im.buffer_view) {
            const uint8_t* p = static_cast<const uint8_t*>(im.buffer_view->buffer->data) + im.buffer_view->offset;
            gi.data.assign(p, p + im.buffer_view->size);
        } else if (im.uri && std::strncmp(im.uri, "data:", 5) != 0) {
            std::string u = im.uri; cgltf_decode_uri(u.data()); u.resize(std::strlen(u.c_str()));
            gi.uri = (std::filesystem::path(dir) / u).string();
        }
        out.images.push_back(std::move(gi));
    }
    for (size_t i = 0; i < data->materials_count; ++i) {
        const cgltf_material& m = data->materials[i];
        GltfMaterial gm; if (m.name) gm.name = m.name; gm.doubleSided = m.double_sided;
        if (m.has_pbr_metallic_roughness) {
            const auto& pb = m.pbr_metallic_roughness;
            std::copy(pb.base_color_factor, pb.base_color_factor + 4, gm.baseColor);
            gm.metallic = pb.metallic_factor; gm.roughness = pb.roughness_factor;
            if (pb.base_color_texture.texture && pb.base_color_texture.texture->image) gm.baseColorImage = int(pb.base_color_texture.texture->image - data->images);
        }
        std::copy(m.emissive_factor, m.emissive_factor + 3, gm.emissive);
        if (m.has_emissive_strength) gm.emissiveStrength = m.emissive_strength.emissive_strength;
        out.materials.push_back(gm);
    }
    for (size_t i = 0; i < data->meshes_count; ++i) {
        const cgltf_mesh& m = data->meshes[i];
        GltfMesh gm; if (m.name) gm.name = m.name;
        for (size_t p = 0; p < m.primitives_count; ++p) {
            const cgltf_primitive& pr = m.primitives[p];
            if (pr.type != cgltf_primitive_type_triangles) continue;
            GltfPrimitive gp; gp.material = pr.material ? int(pr.material - data->materials) : -1;
            size_t vcount = 0;
            for (size_t a = 0; a < pr.attributes_count; ++a) {
                const cgltf_attribute& at = pr.attributes[a];
                std::vector<float>* dst = nullptr; size_t comps = 0;
                if (at.type == cgltf_attribute_type_position) { dst = &gp.positions; comps = 3; }
                else if (at.type == cgltf_attribute_type_normal) { dst = &gp.normals; comps = 3; }
                else if (at.type == cgltf_attribute_type_texcoord && at.index == 0) { dst = &gp.uvs; comps = 2; }
                else if (at.type == cgltf_attribute_type_color && at.index == 0) { dst = &gp.colors; comps = 4; }
                if (!dst) continue;
                dst->assign(at.data->count * comps, 1.0f);
                for (size_t v = 0; v < at.data->count; ++v) cgltf_accessor_read_float(at.data, v, dst->data() + v * comps, comps);
                if (at.type == cgltf_attribute_type_position) vcount = at.data->count;
            }
            if (vcount == 0) continue;
            for (size_t a = 0; a < pr.attributes_count; ++a) {
                const cgltf_attribute& at = pr.attributes[a];
                if (at.index != 0 || at.data->count != vcount) continue;
                if (at.type == cgltf_attribute_type_joints) {
                    gp.joints.assign(vcount * 4, 0);
                    for (size_t v = 0; v < vcount; ++v) {
                        cgltf_uint j[4] = {0, 0, 0, 0}; cgltf_accessor_read_uint(at.data, v, j, 4);
                        for (int k = 0; k < 4; ++k) gp.joints[v * 4 + size_t(k)] = uint16_t(j[k]);
                    }
                } else if (at.type == cgltf_attribute_type_weights) {
                    gp.weights.assign(vcount * 4, 0.0f);
                    for (size_t v = 0; v < vcount; ++v) {
                        float* w = gp.weights.data() + v * 4; cgltf_accessor_read_float(at.data, v, w, 4);
                        const float sum = w[0] + w[1] + w[2] + w[3];
                        if (sum > 0) for (int k = 0; k < 4; ++k) w[k] /= sum; else w[0] = 1;
                    }
                }
            }
            if (gp.joints.empty() != gp.weights.empty()) { gp.joints.clear(); gp.weights.clear(); }
            if (pr.indices) { gp.indices.resize(pr.indices->count); for (size_t k = 0; k < pr.indices->count; ++k) gp.indices[k] = uint32_t(cgltf_accessor_read_index(pr.indices, k)); }
            else { gp.indices.resize(vcount); for (size_t k = 0; k < vcount; ++k) gp.indices[k] = uint32_t(k); }
            gp.lo[0] = gp.lo[1] = gp.lo[2] = 1e30f; gp.hi[0] = gp.hi[1] = gp.hi[2] = -1e30f;
            for (size_t v = 0; v < vcount; ++v) for (int c = 0; c < 3; ++c) { gp.lo[c] = std::min(gp.lo[c], gp.positions[v * 3 + c]); gp.hi[c] = std::max(gp.hi[c], gp.positions[v * 3 + c]); }
            gm.primitives.push_back(std::move(gp));
        }
        out.meshes.push_back(std::move(gm));
    }
    out.nodes.resize(data->nodes_count);
    for (size_t i = 0; i < data->nodes_count; ++i) {
        const cgltf_node& n = data->nodes[i];
        GltfNode& gn = out.nodes[i];
        if (n.name) gn.name = n.name;
        gn.mesh = n.mesh ? int(n.mesh - data->meshes) : -1;
        gn.parent = n.parent ? int(n.parent - data->nodes) : -1;
        gn.skin = n.skin ? int(n.skin - data->skins) : -1;
        cgltf_node_transform_local(&n, gn.local);
        if (n.has_matrix) decomposeMatrix(gn.local, gn.t, gn.r, gn.s);
        else {
            if (n.has_translation) std::copy(n.translation, n.translation + 3, gn.t);
            if (n.has_rotation) std::copy(n.rotation, n.rotation + 4, gn.r);
            if (n.has_scale) std::copy(n.scale, n.scale + 3, gn.s);
        }
        cgltf_node_transform_world(&n, gn.world);
        for (size_t c = 0; c < n.children_count; ++c) gn.children.push_back(int(n.children[c] - data->nodes));
    }
    const cgltf_scene* sc = data->scene ? data->scene : (data->scenes_count ? &data->scenes[0] : nullptr);
    if (sc) for (size_t i = 0; i < sc->nodes_count; ++i) out.roots.push_back(int(sc->nodes[i] - data->nodes));
    else for (size_t i = 0; i < out.nodes.size(); ++i) if (out.nodes[i].parent < 0) out.roots.push_back(int(i));
    // parents before children
    out.order.reserve(out.nodes.size());
    {
        std::vector<int> stack;
        for (size_t i = 0; i < out.nodes.size(); ++i) if (out.nodes[i].parent < 0) stack.push_back(int(i));
        std::reverse(stack.begin(), stack.end());
        while (!stack.empty()) {
            int n = stack.back(); stack.pop_back(); out.order.push_back(n);
            const auto& ch = out.nodes[size_t(n)].children;
            for (auto it = ch.rbegin(); it != ch.rend(); ++it) stack.push_back(*it);
        }
    }
    for (size_t i = 0; i < data->skins_count; ++i) {
        const cgltf_skin& sk = data->skins[i];
        GltfSkin gs; if (sk.name) gs.name = sk.name;
        gs.inverseBind.assign(sk.joints_count * 16, 0.0f);
        for (size_t j = 0; j < sk.joints_count; ++j) {
            gs.joints.push_back(int(sk.joints[j] - data->nodes));
            float* m = gs.inverseBind.data() + j * 16;
            if (sk.inverse_bind_matrices) cgltf_accessor_read_float(sk.inverse_bind_matrices, j, m, 16);
            else m[0] = m[5] = m[10] = m[15] = 1;
        }
        out.skins.push_back(std::move(gs));
    }
    for (size_t i = 0; i < data->animations_count; ++i) {
        const cgltf_animation& an = data->animations[i];
        GltfAnimation ga; if (an.name) ga.name = an.name; else ga.name = "animation" + std::to_string(i);
        for (size_t k = 0; k < an.samplers_count; ++k) {
            const cgltf_animation_sampler& sp = an.samplers[k];
            GltfAnimSampler gs;
            gs.interp = sp.interpolation == cgltf_interpolation_type_step ? GltfAnimSampler::Step
                      : sp.interpolation == cgltf_interpolation_type_cubic_spline ? GltfAnimSampler::CubicSpline : GltfAnimSampler::Linear;
            gs.times.resize(sp.input->count);
            for (size_t t = 0; t < sp.input->count; ++t) cgltf_accessor_read_float(sp.input, t, &gs.times[t], 1);
            gs.comps = int(cgltf_num_components(sp.output->type));
            if (gs.comps < 3 || gs.comps > 4) gs.comps = 0;   // morph weights: not supported
            if (gs.comps) {
                gs.values.resize(sp.output->count * size_t(gs.comps));
                for (size_t t = 0; t < sp.output->count; ++t) cgltf_accessor_read_float(sp.output, t, &gs.values[t * size_t(gs.comps)], size_t(gs.comps));
            }
            if (!gs.times.empty()) ga.duration = std::max(ga.duration, gs.times.back());
            ga.samplers.push_back(std::move(gs));
        }
        for (size_t k = 0; k < an.channels_count; ++k) {
            const cgltf_animation_channel& ch = an.channels[k];
            if (!ch.target_node || !ch.sampler) continue;
            GltfAnimChannel gc; gc.node = int(ch.target_node - data->nodes); gc.sampler = int(ch.sampler - an.samplers);
            if (ch.target_path == cgltf_animation_path_type_translation) gc.path = GltfAnimChannel::Translation;
            else if (ch.target_path == cgltf_animation_path_type_rotation) gc.path = GltfAnimChannel::Rotation;
            else if (ch.target_path == cgltf_animation_path_type_scale) gc.path = GltfAnimChannel::Scale;
            else continue;
            const GltfAnimSampler& gs = ga.samplers[size_t(gc.sampler)];
            if (gs.comps != (gc.path == GltfAnimChannel::Rotation ? 4 : 3)) continue;
            ga.channels.push_back(gc);
        }
        out.animations.push_back(std::move(ga));
    }
    // bounds of every instance
    bool any = false;
    out.lo[0] = out.lo[1] = out.lo[2] = 1e30f; out.hi[0] = out.hi[1] = out.hi[2] = -1e30f;
    for (const GltfNode& n : out.nodes) {
        if (n.mesh < 0) continue;
        for (const auto& p : out.meshes[size_t(n.mesh)].primitives)
            for (size_t v = 0; v < p.positions.size() / 3; ++v) {
                float w[3]; xformPoint(n.world, &p.positions[v * 3], w); any = true;
                for (int c = 0; c < 3; ++c) { out.lo[c] = std::min(out.lo[c], w[c]); out.hi[c] = std::max(out.hi[c], w[c]); }
            }
    }
    if (!any) { out.lo[0] = out.lo[1] = out.lo[2] = out.hi[0] = out.hi[1] = out.hi[2] = 0; }
    if (out.meshes.empty() || !any) { error = path + ": no triangle meshes"; return false; }
    return true;
}

void flattenGltf(const GltfModel& model, ObjMesh& out, float scale) {
    out = ObjMesh{};
    for (const GltfNode& n : model.nodes) {
        if (n.mesh < 0) continue;
        float nm[16]; normalMatrix(n.world, nm);
        for (const GltfPrimitive& p : model.meshes[size_t(n.mesh)].primitives) {
            for (size_t k = 0; k + 2 < p.indices.size(); k += 3) {
                float w[3][3];
                for (int j = 0; j < 3; ++j) { xformPoint(n.world, &p.positions[size_t(p.indices[k + size_t(j)]) * 3], w[j]); for (int c = 0; c < 3; ++c) w[j][c] *= scale; }
                float fn[3];
                { float e1[3] = {w[1][0] - w[0][0], w[1][1] - w[0][1], w[1][2] - w[0][2]}, e2[3] = {w[2][0] - w[0][0], w[2][1] - w[0][1], w[2][2] - w[0][2]};
                  fn[0] = e1[1] * e2[2] - e1[2] * e2[1]; fn[1] = e1[2] * e2[0] - e1[0] * e2[2]; fn[2] = e1[0] * e2[1] - e1[1] * e2[0];
                  float l = std::sqrt(fn[0] * fn[0] + fn[1] * fn[1] + fn[2] * fn[2]); if (l > 0) for (float& x : fn) x /= l; }
                for (int j = 0; j < 3; ++j) {
                    out.positions.insert(out.positions.end(), w[j], w[j] + 3);
                    if (!p.normals.empty()) {
                        float nn[3]; xformDir(nm, &p.normals[size_t(p.indices[k + size_t(j)]) * 3], nn);
                        float l = std::sqrt(nn[0] * nn[0] + nn[1] * nn[1] + nn[2] * nn[2]); if (l > 0) for (float& x : nn) x /= l;
                        out.normals.insert(out.normals.end(), nn, nn + 3);
                    } else out.normals.insert(out.normals.end(), fn, fn + 3);
                }
            }
        }
    }
    for (int c = 0; c < 3; ++c) { out.lo[c] = model.lo[c] * scale; out.hi[c] = model.hi[c] * scale; }
    if (scale < 0) for (int c = 0; c < 3; ++c) std::swap(out.lo[c], out.hi[c]);
}

bool loadMeshFile(const std::string& path, ObjMesh& out, std::string& error) {
    std::string ext = std::filesystem::path(path).extension().string();
    for (char& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    if (ext == ".glb" || ext == ".gltf" || isBlendPath(path)) { GltfModel m; if (!loadGltf(path, m, error)) return false; flattenGltf(m, out); return true; }
    return loadObj(path, out, error);
}

} // namespace foundry::scene
