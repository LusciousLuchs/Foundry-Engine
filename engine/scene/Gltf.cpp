#include "scene/Gltf.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define CGLTF_IMPLEMENTATION
#include "cgltf.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace foundry::scene {

namespace {

const char* resultText(cgltf_result r) {
    switch (r) {
    case cgltf_result_data_too_short: return "data too short";
    case cgltf_result_unknown_format: return "not a glTF file";
    case cgltf_result_invalid_json: return "invalid JSON";
    case cgltf_result_invalid_gltf: return "invalid glTF";
    case cgltf_result_invalid_options: return "invalid options";
    case cgltf_result_file_not_found: return "file not found";
    case cgltf_result_io_error: return "I/O error";
    case cgltf_result_out_of_memory: return "out of memory";
    case cgltf_result_legacy_gltf: return "glTF 1.0 is not supported";
    default: return "error";
    }
}

std::vector<float> unpack(const cgltf_accessor* a, size_t comps) {
    std::vector<float> v(a->count * comps);
    if (!v.empty()) cgltf_accessor_unpack_floats(a, v.data(), v.size());
    return v;
}

template <class T> int indexOf(const T* base, const T* p) { return p ? int(p - base) : -1; }

std::string dirOf(const std::string& path) {
    const size_t s = path.find_last_of("/\\");
    return s == std::string::npos ? std::string() : path.substr(0, s + 1);
}

// One primitive as an indexed triangle list. Returns false for points and lines (skipped).
bool readPrimitive(const cgltf_data* d, const cgltf_primitive& p, GltfPrimitive& out) {
    const cgltf_accessor* pos = nullptr;
    for (size_t i = 0; i < p.attributes_count; ++i) {
        const cgltf_attribute& at = p.attributes[i];
        if (at.type == cgltf_attribute_type_position) pos = at.data;
    }
    if (!pos || pos->count == 0) return false;
    if (p.type != cgltf_primitive_type_triangles && p.type != cgltf_primitive_type_triangle_strip &&
        p.type != cgltf_primitive_type_triangle_fan)
        return false;
    out.positions = unpack(pos, 3);
    for (size_t i = 0; i < p.attributes_count; ++i) {
        const cgltf_attribute& at = p.attributes[i];
        if (at.data->count != pos->count) continue;
        if (at.type == cgltf_attribute_type_normal) out.normals = unpack(at.data, 3);
        else if (at.type == cgltf_attribute_type_texcoord && at.index == 0) out.uvs = unpack(at.data, 2);
        else if (at.type == cgltf_attribute_type_color && at.index == 0) {
            const size_t n = cgltf_num_components(at.data->type);
            std::vector<float> c = unpack(at.data, n);
            out.colors.resize(pos->count * 4);
            for (size_t v = 0; v < pos->count; ++v)
                for (size_t k = 0; k < 4; ++k) out.colors[v * 4 + k] = k < n ? c[v * n + k] : 1.0f;
        }
    }
    std::vector<uint32_t> raw;
    if (p.indices) {
        raw.resize(p.indices->count);
        for (size_t i = 0; i < raw.size(); ++i) raw[i] = uint32_t(cgltf_accessor_read_index(p.indices, i));
    } else {
        raw.resize(pos->count);
        for (size_t i = 0; i < raw.size(); ++i) raw[i] = uint32_t(i);
    }
    const uint32_t nv = uint32_t(pos->count);
    auto push = [&](uint32_t a, uint32_t b, uint32_t c) {
        if (a < nv && b < nv && c < nv) out.indices.insert(out.indices.end(), {a, b, c});
    };
    if (p.type == cgltf_primitive_type_triangles)
        for (size_t i = 0; i + 2 < raw.size(); i += 3) push(raw[i], raw[i + 1], raw[i + 2]);
    else if (p.type == cgltf_primitive_type_triangle_strip)
        for (size_t i = 0; i + 2 < raw.size(); ++i)
            (i & 1) ? push(raw[i + 1], raw[i], raw[i + 2]) : push(raw[i], raw[i + 1], raw[i + 2]);
    else
        for (size_t i = 1; i + 1 < raw.size(); ++i) push(raw[0], raw[i], raw[i + 1]);
    out.material = indexOf(d->materials, p.material);
    for (int k = 0; k < 3; ++k) { out.lo[k] = FLT_MAX; out.hi[k] = -FLT_MAX; }
    for (size_t v = 0; v < pos->count; ++v)
        for (int k = 0; k < 3; ++k) {
            out.lo[k] = std::min(out.lo[k], out.positions[v * 3 + k]);
            out.hi[k] = std::max(out.hi[k], out.positions[v * 3 + k]);
        }
    return !out.indices.empty();
}

bool convert(const cgltf_data* d, const cgltf_options& opts, const std::string& baseDir, GltfModel& m, std::string& error) {
    m = GltfModel{};
    m.materials.resize(d->materials_count);
    for (size_t i = 0; i < d->materials_count; ++i) {
        const cgltf_material& s = d->materials[i];
        GltfMaterial& o = m.materials[i];
        if (s.name) o.name = s.name;
        if (s.has_pbr_metallic_roughness) {
            const cgltf_pbr_metallic_roughness& pbr = s.pbr_metallic_roughness;
            std::memcpy(o.baseColor, pbr.base_color_factor, sizeof o.baseColor);
            o.metallic = pbr.metallic_factor;
            o.roughness = pbr.roughness_factor;
            if (pbr.base_color_texture.texture && pbr.base_color_texture.texture->image)
                o.baseColorImage = indexOf(d->images, pbr.base_color_texture.texture->image);
        }
        std::memcpy(o.emissive, s.emissive_factor, sizeof o.emissive);
        o.doubleSided = s.double_sided;
        o.blend = s.alpha_mode == cgltf_alpha_mode_blend;
        if (s.alpha_mode == cgltf_alpha_mode_mask) o.alphaCutoff = s.alpha_cutoff;
    }

    m.images.resize(d->images_count);
    for (size_t i = 0; i < d->images_count; ++i) {
        const cgltf_image& s = d->images[i];
        GltfImage& o = m.images[i];
        if (s.name) o.name = s.name;
        if (s.mime_type) o.mimeType = s.mime_type;
        if (s.buffer_view && s.buffer_view->buffer->data) {
            const uint8_t* b = static_cast<const uint8_t*>(s.buffer_view->buffer->data) + s.buffer_view->offset;
            o.bytes.assign(b, b + s.buffer_view->size);
        } else if (s.uri && std::strncmp(s.uri, "data:", 5) == 0) {
            const char* comma = std::strstr(s.uri, ";base64,");
            if (comma) {
                const char* b64 = comma + 8;
                const size_t len = std::strlen(b64);
                size_t size = len / 4 * 3;
                if (len >= 1 && b64[len - 1] == '=') --size;
                if (len >= 2 && b64[len - 2] == '=') --size;
                void* bytes = nullptr;
                if (cgltf_load_buffer_base64(&opts, size, b64, &bytes) == cgltf_result_success) {
                    o.bytes.assign(static_cast<uint8_t*>(bytes), static_cast<uint8_t*>(bytes) + size);
                    std::free(bytes);
                }
            }
        } else if (s.uri) {
            std::string uri = s.uri;
            cgltf_decode_uri(uri.data());
            uri.resize(std::strlen(uri.c_str()));
            o.path = baseDir + uri;
        }
    }

    m.meshes.resize(d->meshes_count);
    for (size_t i = 0; i < d->meshes_count; ++i) {
        const cgltf_mesh& s = d->meshes[i];
        if (s.name) m.meshes[i].name = s.name;
        for (size_t k = 0; k < s.primitives_count; ++k) {
            GltfPrimitive p;
            if (readPrimitive(d, s.primitives[k], p)) m.meshes[i].primitives.push_back(std::move(p));
        }
    }

    m.nodes.resize(d->nodes_count);
    for (size_t i = 0; i < d->nodes_count; ++i) {
        const cgltf_node& s = d->nodes[i];
        GltfNode& o = m.nodes[i];
        if (s.name) o.name = s.name;
        o.parent = indexOf(d->nodes, s.parent);
        for (size_t c = 0; c < s.children_count; ++c) o.children.push_back(indexOf(d->nodes, s.children[c]));
        o.mesh = indexOf(d->meshes, s.mesh);
        if (s.has_matrix) {
            o.hasMatrix = true;
            std::memcpy(o.matrix.data(), s.matrix, sizeof(float) * 16);
        } else {
            if (s.has_translation) std::memcpy(o.translation, s.translation, sizeof o.translation);
            if (s.has_rotation) std::memcpy(o.rotation, s.rotation, sizeof o.rotation);
            if (s.has_scale) std::memcpy(o.scale, s.scale, sizeof o.scale);
        }
    }
    const cgltf_scene* scene = d->scene ? d->scene : (d->scenes_count ? &d->scenes[0] : nullptr);
    if (scene)
        for (size_t i = 0; i < scene->nodes_count; ++i) m.roots.push_back(indexOf(d->nodes, scene->nodes[i]));
    else
        for (size_t i = 0; i < m.nodes.size(); ++i)
            if (m.nodes[i].parent < 0) m.roots.push_back(int(i));

    for (size_t i = 0; i < d->animations_count; ++i) {
        const cgltf_animation& s = d->animations[i];
        GltfAnimation a;
        if (s.name) a.name = s.name;
        for (size_t c = 0; c < s.channels_count; ++c) {
            const cgltf_animation_channel& ch = s.channels[c];
            if (!ch.target_node || !ch.sampler || !ch.sampler->input || !ch.sampler->output) continue;
            GltfChannel o;
            o.node = indexOf(d->nodes, ch.target_node);
            if (ch.target_path == cgltf_animation_path_type_translation) o.path = GltfChannel::Translation;
            else if (ch.target_path == cgltf_animation_path_type_rotation) o.path = GltfChannel::Rotation;
            else if (ch.target_path == cgltf_animation_path_type_scale) o.path = GltfChannel::Scale;
            else continue;   // morph weights: not supported
            o.interp = ch.sampler->interpolation == cgltf_interpolation_type_step ? GltfChannel::Step
                     : ch.sampler->interpolation == cgltf_interpolation_type_cubic_spline ? GltfChannel::CubicSpline
                                                                                          : GltfChannel::Linear;
            o.times = unpack(ch.sampler->input, 1);
            o.values = unpack(ch.sampler->output, o.path == GltfChannel::Rotation ? 4 : 3);
            if (!o.times.empty()) a.duration = std::max(a.duration, o.times.back());
            a.channels.push_back(std::move(o));
        }
        m.animations.push_back(std::move(a));
    }
    (void)error;
    return true;
}

bool finish(cgltf_data* d, cgltf_options& opts, const char* path, GltfModel& out, std::string& error) {
    cgltf_result r = cgltf_load_buffers(&opts, d, path);
    if (r != cgltf_result_success) {
        error = std::string("glTF buffers: ") + resultText(r);
        cgltf_free(d);
        return false;
    }
    const bool ok = convert(d, opts, path ? dirOf(path) : std::string(), out, error);
    cgltf_free(d);
    return ok;
}

} // namespace

bool loadGltf(const std::string& path, GltfModel& out, std::string& error) {
    cgltf_options opts{};
    cgltf_data* d = nullptr;
    cgltf_result r = cgltf_parse_file(&opts, path.c_str(), &d);
    if (r != cgltf_result_success) { error = path + ": " + resultText(r); return false; }
    return finish(d, opts, path.c_str(), out, error);
}

bool loadGltfMemory(const void* data, size_t size, GltfModel& out, std::string& error) {
    cgltf_options opts{};
    cgltf_data* d = nullptr;
    cgltf_result r = cgltf_parse(&opts, data, size, &d);
    if (r != cgltf_result_success) { error = std::string("glTF: ") + resultText(r); return false; }
    return finish(d, opts, nullptr, out, error);
}

Mat4 composeTRS(const float t[3], const float q[4], const float s[3]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float r00 = 1 - 2 * (y * y + z * z), r01 = 2 * (x * y - z * w), r02 = 2 * (x * z + y * w);
    const float r10 = 2 * (x * y + z * w), r11 = 1 - 2 * (x * x + z * z), r12 = 2 * (y * z - x * w);
    const float r20 = 2 * (x * z - y * w), r21 = 2 * (y * z + x * w), r22 = 1 - 2 * (x * x + y * y);
    return {r00 * s[0], r10 * s[0], r20 * s[0], 0,
            r01 * s[1], r11 * s[1], r21 * s[1], 0,
            r02 * s[2], r12 * s[2], r22 * s[2], 0,
            t[0],       t[1],       t[2],       1};
}

Mat4 mul(const Mat4& a, const Mat4& b) {
    Mat4 o{};
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float v = 0;
            for (int k = 0; k < 4; ++k) v += a[size_t(k * 4 + r)] * b[size_t(c * 4 + k)];
            o[size_t(c * 4 + r)] = v;
        }
    return o;
}

int GltfModel::findNode(const std::string& name) const {
    for (size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].name == name) return int(i);
    return -1;
}
int GltfModel::findAnimation(const std::string& name) const {
    for (size_t i = 0; i < animations.size(); ++i)
        if (animations[i].name == name) return int(i);
    return -1;
}

Mat4 GltfModel::localMatrix(int i) const {
    const GltfNode& n = nodes[size_t(i)];
    return n.hasMatrix ? n.matrix : composeTRS(n.translation, n.rotation, n.scale);
}

std::vector<Mat4> GltfModel::worldMatrices(const std::vector<Mat4>* local) const {
    std::vector<Mat4> w(nodes.size());
    std::vector<char> done(nodes.size(), 0);
    // Parents can come after children in the file: resolve each chain from the top.
    std::vector<int> chain;
    for (size_t i = 0; i < nodes.size(); ++i) {
        chain.clear();
        for (int n = int(i); n >= 0 && !done[size_t(n)]; n = nodes[size_t(n)].parent) {
            chain.push_back(n);
            if (chain.size() > nodes.size()) break;   // cycle guard (invalid file)
        }
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            const size_t n = size_t(*it);
            const Mat4 l = local && local->size() == nodes.size() ? (*local)[n] : localMatrix(int(n));
            const int p = nodes[n].parent;
            w[n] = (p >= 0 && done[size_t(p)]) ? mul(w[size_t(p)], l) : l;
            done[n] = 1;
        }
    }
    return w;
}

void GltfModel::bounds(float lo[3], float hi[3]) const {
    for (int k = 0; k < 3; ++k) { lo[k] = FLT_MAX; hi[k] = -FLT_MAX; }
    const std::vector<Mat4> w = worldMatrices();
    for (size_t n = 0; n < nodes.size(); ++n) {
        if (nodes[n].mesh < 0) continue;
        for (const GltfPrimitive& p : meshes[size_t(nodes[n].mesh)].primitives)
            for (int c = 0; c < 8; ++c) {
                const float v[3] = {(c & 1) ? p.hi[0] : p.lo[0], (c & 2) ? p.hi[1] : p.lo[1], (c & 4) ? p.hi[2] : p.lo[2]};
                for (int k = 0; k < 3; ++k) {
                    const float x = w[n][size_t(k)] * v[0] + w[n][size_t(4 + k)] * v[1] + w[n][size_t(8 + k)] * v[2] + w[n][size_t(12 + k)];
                    lo[k] = std::min(lo[k], x); hi[k] = std::max(hi[k], x);
                }
            }
    }
    if (lo[0] > hi[0])
        for (int k = 0; k < 3; ++k) lo[k] = hi[k] = 0;
}

size_t GltfModel::triangleCount() const {
    size_t n = 0;
    for (const GltfMesh& m : meshes)
        for (const GltfPrimitive& p : m.primitives) n += p.triangleCount();
    return n;
}

void sampleAnimation(const GltfModel& m, int anim, float t, bool loop, std::vector<GltfNode>& nodes) {
    if (anim < 0 || size_t(anim) >= m.animations.size()) return;
    const GltfAnimation& a = m.animations[size_t(anim)];
    if (loop && a.duration > 0) { t = std::fmod(t, a.duration); if (t < 0) t += a.duration; }
    for (const GltfChannel& ch : a.channels) {
        if (ch.node < 0 || size_t(ch.node) >= nodes.size() || ch.times.empty()) continue;
        const size_t comps = ch.path == GltfChannel::Rotation ? 4 : 3;
        const size_t stride = ch.interp == GltfChannel::CubicSpline ? comps * 3 : comps;
        const size_t base = ch.interp == GltfChannel::CubicSpline ? comps : 0;   // the value between the tangents
        const size_t keys = std::min(ch.times.size(), ch.values.size() / stride);
        if (!keys) continue;
        size_t k = 0;
        while (k + 1 < keys && ch.times[k + 1] <= t) ++k;
        float f = 0;
        if (k + 1 < keys && t > ch.times[k] && ch.interp != GltfChannel::Step)
            f = (t - ch.times[k]) / std::max(1e-6f, ch.times[k + 1] - ch.times[k]);
        const float* a0 = &ch.values[k * stride + base];
        const float* a1 = &ch.values[std::min(k + 1, keys - 1) * stride + base];
        float v[4];
        if (ch.path == GltfChannel::Rotation) {   // slerp along the short arc
            float d = 0;
            for (int i = 0; i < 4; ++i) d += a0[i] * a1[i];
            const float sgn = d < 0 ? -1.0f : 1.0f;
            d = std::fabs(d);
            float w0 = 1 - f, w1 = f;
            if (d < 0.9995f) {
                const float th = std::acos(d), sn = std::sin(th);
                w0 = std::sin((1 - f) * th) / sn;
                w1 = std::sin(f * th) / sn;
            }
            float len = 0;
            for (int i = 0; i < 4; ++i) { v[i] = a0[i] * w0 + a1[i] * sgn * w1; len += v[i] * v[i]; }
            len = len > 0 ? 1.0f / std::sqrt(len) : 1.0f;
            for (float& x : v) x *= len;
        } else {
            for (size_t i = 0; i < comps; ++i) v[i] = a0[i] * (1 - f) + a1[i] * f;
        }
        GltfNode& n = nodes[size_t(ch.node)];
        n.hasMatrix = false;
        if (ch.path == GltfChannel::Translation) std::memcpy(n.translation, v, sizeof n.translation);
        else if (ch.path == GltfChannel::Rotation) std::memcpy(n.rotation, v, sizeof n.rotation);
        else std::memcpy(n.scale, v, sizeof n.scale);
    }
}

} // namespace foundry::scene
