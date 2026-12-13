#define CGLTF_IMPLEMENTATION
#include "../../third_party/cgltf/cgltf.h"
#include "scene/Gltf.hpp"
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

size_t GltfModel::triangleCount() const {
    size_t n = 0;
    for (const GltfNode& nd : nodes) if (nd.mesh >= 0) for (const auto& p : meshes[size_t(nd.mesh)].primitives) n += p.indices.size() / 3;
    return n;
}

bool loadGltf(const std::string& path, GltfModel& out, std::string& error) {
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
        cgltf_node_transform_local(&n, gn.local);
        cgltf_node_transform_world(&n, gn.world);
        for (size_t c = 0; c < n.children_count; ++c) gn.children.push_back(int(n.children[c] - data->nodes));
    }
    const cgltf_scene* sc = data->scene ? data->scene : (data->scenes_count ? &data->scenes[0] : nullptr);
    if (sc) for (size_t i = 0; i < sc->nodes_count; ++i) out.roots.push_back(int(sc->nodes[i] - data->nodes));
    else for (size_t i = 0; i < out.nodes.size(); ++i) if (out.nodes[i].parent < 0) out.roots.push_back(int(i));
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
    if (ext == ".glb" || ext == ".gltf") { GltfModel m; if (!loadGltf(path, m, error)) return false; flattenGltf(m, out); return true; }
    return loadObj(path, out, error);
}

} // namespace foundry::scene
