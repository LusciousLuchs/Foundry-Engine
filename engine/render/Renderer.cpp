#include "render/Renderer.hpp"
#include "compat/raymath.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace foundry::render {

#include "render/PortedShaders.inc"

static uint64_t fnv1a(const char* s) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (; s && *s; ++s) { h ^= uint8_t(*s); h *= 0x100000001b3ull; }
    return h;
}

const PortedShader* findPortedShader(const char* vs, const char* fs) {
    uint64_t hv = fnv1a(vs), hf = fnv1a(fs);
    for (const PortedShader& p : kPortedShaders)
        if (p.vsHash == hv && p.fsHash == hf) return &p;
    return nullptr;
}

const PortedShader* findPortedShaderByName(const char* name) {
    for (const PortedShader& p : kPortedShaders) if (!std::strcmp(p.name, name)) return &p;
    return nullptr;
}

// ------------------------------------------------------------------------------------- APIs
const char* apiName(Api a) {
    switch (a) {
        case Api::Vulkan: return "Vulkan";
        case Api::D3D12: return "Direct3D 12";
        case Api::D3D11: return "Direct3D 11";
        case Api::OpenGL: return "OpenGL";
        default: return "Automatic";
    }
}
const char* apiId(Api a) {
    switch (a) {
        case Api::Vulkan: return "vulkan";
        case Api::D3D12: return "d3d12";
        case Api::D3D11: return "d3d11";
        case Api::OpenGL: return "opengl";
        default: return "auto";
    }
}
bool apiFromId(const char* id, Api& out) {
    for (Api a : {Api::Auto, Api::Vulkan, Api::D3D12, Api::D3D11, Api::OpenGL})
        if (id && !std::strcmp(id, apiId(a))) { out = a; return true; }
    return false;
}

static Api g_preferred = Api::Auto;
void Renderer::setPreferredApi(Api a) { g_preferred = a; }
Api Renderer::preferredApi() { return g_preferred; }

static std::unique_ptr<Backend> makeBackend(Api a) {
    switch (a) {
        case Api::Vulkan: return makeVulkanBackend();
        case Api::D3D12: return makeD3D12Backend();
        case Api::D3D11: return makeD3D11Backend();
        case Api::OpenGL: return makeOpenGLBackend();
        default: return nullptr;
    }
}

// ------------------------------------------------------------------------------------- init
bool Renderer::init(platform::Window& win) {
    win_ = &win;
    // The preferred API first, then the rest in order of preference.
    std::vector<Api> order;
    if (g_preferred != Api::Auto) order.push_back(g_preferred);
    for (Api a : {Api::Vulkan, Api::D3D12, Api::D3D11, Api::OpenGL})
        if (a != g_preferred) order.push_back(a);
    // FOUNDRY_GFX=vulkan|d3d12|d3d11|opengl overrides everything (testing).
    if (const char* env = std::getenv("FOUNDRY_GFX")) {
        Api a;
        if (apiFromId(env, a) && a != Api::Auto) {
            order.erase(std::remove(order.begin(), order.end(), a), order.end());
            order.insert(order.begin(), a);
        }
    }
    for (Api a : order) {
        std::unique_ptr<Backend> b = makeBackend(a);
        if (!b) continue;
        if (b->init(win)) { be_ = std::move(b); break; }
        std::fprintf(stderr, "renderer: %s is not available\n", apiName(a));
        b->shutdown();
    }
    if (!be_) return false;
    maxVerts_ = be_->vertexCapacity();
    uboSize_ = be_->uniformCapacity();

    // built-in white 1x1 texture = id 1 (raylib's default texture)
    const uint8_t white[4] = {255, 255, 255, 255};
    if (createTexture(1, 1, white, false) != 1) return false;

    setSun(-0.45f, -1.0f, -0.35f, 1.0f, 0.95f, 0.85f, 1.6f);
    const float sky[3] = {0.16f, 0.21f, 0.32f}, gnd[3] = {0.06f, 0.05f, 0.05f};
    setAmbient(sky, gnd);
    std::printf("renderer: %s (%s)\n", be_->deviceName(), apiName(be_->api()));
    return true;
}

void Renderer::shutdown() {
    if (!be_) return;
    be_->shutdown();
    be_.reset();
    shaders_.clear(); textures_.clear(); meshes_.clear(); targets_.clear();
}

// ------------------------------------------------------------------------------------- shaders
int Renderer::createShader(const PortedShader& p) {
    if (!be_) return 0;
    Shader s;
    s.src = &p;
    s.block.assign(p.blockSize ? p.blockSize : 16, 0);
    for (int i = 0; i < p.nUniforms; ++i) {
        const ShaderUniformInfo& u = p.uniforms[i];
        int off = int(u.offset);
        if (!std::strcmp(u.name, "mvp")) s.offMvp = off;
        else if (!std::strcmp(u.name, "matModel")) s.offModel = off;
        else if (!std::strcmp(u.name, "matNormal")) s.offNormal = off;
        else if (!std::strcmp(u.name, "matView")) s.offView = off;
        else if (!std::strcmp(u.name, "matProjection")) s.offProj = off;
        else if (!std::strcmp(u.name, "colDiffuse")) s.offDiffuse = off;
        else if (!std::strcmp(u.name, "_screen")) s.offScreen = off;
        else if (!std::strcmp(u.name, "shadowMatrix")) s.offShadowMatrix = off;
        else if (!std::strcmp(u.name, "shadowParams")) s.offShadowParams = off;
    }
    const int id = int(shaders_.size()) + 1;
    if (!be_->createShader(id, p)) { std::fprintf(stderr, "shader %s: %s can't use it\n", p.name, apiName(be_->api())); return 0; }
    shaders_.push_back(std::move(s));
    return id;
}

void Renderer::destroyShader(int id) {
    if (id < 1 || size_t(id) > shaders_.size() || !shaders_[size_t(id - 1)].src) return;
    be_->destroyShader(id);
    shaders_[size_t(id - 1)].src = nullptr;   // slot stays (ids are stable)
}

uint8_t* Renderer::shaderBlock(int id) {
    return (id < 1 || size_t(id) > shaders_.size()) ? nullptr : shaders_[size_t(id - 1)].block.data();
}
int Renderer::uniformIndex(int id, const char* name) const {
    if (id < 1 || size_t(id) > shaders_.size() || !shaders_[size_t(id - 1)].src) return -1;
    const PortedShader* p = shaders_[size_t(id - 1)].src;
    for (int i = 0; i < p->nUniforms; ++i) if (!std::strcmp(p->uniforms[i].name, name)) return i;
    return -1;
}
const ShaderUniformInfo* Renderer::uniformInfo(int id, int index) const {
    if (id < 1 || size_t(id) > shaders_.size() || !shaders_[size_t(id - 1)].src) return nullptr;
    const PortedShader* p = shaders_[size_t(id - 1)].src;
    return (index < 0 || index >= p->nUniforms) ? nullptr : &p->uniforms[index];
}

// ------------------------------------------------------------------------------------- textures
static constexpr size_t kMaxTextures = 2048;

int Renderer::newTextureSlot() {
    if (textures_.size() >= kMaxTextures) return 0;
    textures_.push_back(Texture{});
    return int(textures_.size());
}

int Renderer::createTexture(int w, int h, const void* rgba, bool mipmaps) {
    if (!be_ || w < 1 || h < 1) return 0;
    int mips = 1;
    { int m = std::max(w, h); while (m > 1) { m >>= 1; ++mips; } }   // the chain always exists; sampling it is opt-in (as in raylib)
    const int id = newTextureSlot();
    if (!id) return 0;
    if (!be_->createTexture(id, w, h, rgba, mips)) { textures_.pop_back(); return 0; }
    Texture& t = textures_[size_t(id - 1)];
    t.w = w; t.h = h; t.mips = mips; t.filter = 1; t.useMips = mipmaps; t.used = true;
    be_->setSampler(id, t.filter, t.wrap, t.useMips);
    return id;
}

void Renderer::updateTexture(int id, int x, int y, int w, int h, const void* pixels, int pitch) {
    if (id < 1 || size_t(id) > textures_.size() || !textures_[size_t(id - 1)].used || w < 1 || h < 1 || !pixels) return;
    const Texture& t = textures_[size_t(id - 1)];
    if (x < 0 || y < 0 || x + w > t.w || y + h > t.h || t.external) return;
    be_->updateTexture(id, x, y, w, h, pixels, pitch);
}

void Renderer::destroyTexture(int id) {
    if (id <= 1 || size_t(id) > textures_.size() || !textures_[size_t(id - 1)].used || textures_[size_t(id - 1)].external) return;
    be_->destroyTexture(id);
    textures_[size_t(id - 1)].used = false;
}
void Renderer::generateMipmaps(int id) {
    if (id < 1 || size_t(id) > textures_.size() || !textures_[size_t(id - 1)].used) return;
    Texture& t = textures_[size_t(id - 1)];
    t.useMips = true;
    be_->setSampler(id, t.filter, t.wrap, t.useMips);
}
void Renderer::setTextureFilter(int id, int filter) {
    if (id < 1 || size_t(id) > textures_.size() || !textures_[size_t(id - 1)].used) return;
    Texture& t = textures_[size_t(id - 1)];
    t.filter = filter;
    be_->setSampler(id, t.filter, t.wrap, t.useMips);
}
void Renderer::setTextureWrap(int id, int wrap) {
    if (id < 1 || size_t(id) > textures_.size() || !textures_[size_t(id - 1)].used) return;
    Texture& t = textures_[size_t(id - 1)];
    t.wrap = wrap;
    be_->setSampler(id, t.filter, t.wrap, t.useMips);
}

// ------------------------------------------------------------------------------------- frame
bool Renderer::beginFrame(float r, float g, float b, float a) {
    if (!be_ || !be_->beginFrame()) return false;
    verts_ = be_->vertexArena();
    ubo_ = be_->uniformArena();
    passes_.assign(1, PassInfo{});
    curPass_ = 0;
    setClear(r, g, b, a);
    nVerts_ = 0; uboUsed_ = 0; nPoint_ = 0; lights_.counts[0] = 0;
    cmds_.clear(); segs_.clear(); curSeg_ = -1; overlay_ = false; inFrame_ = true;
    casterModels_.clear();
    st_ = State{};
    return true;
}

void Renderer::writeShot(const std::string& path, const std::vector<uint8_t>& px, uint32_t w, uint32_t h) {
    bool ok = false;
    if (writer_) ok = writer_(path, px.data(), int(w), int(h));
    else if (FILE* o = std::fopen(path.c_str(), "wb")) {
        std::fprintf(o, "P6\n%u %u\n255\n", w, h);
        for (size_t i = 0; i < px.size(); i += 4) std::fwrite(&px[i], 1, 3, o);
        std::fclose(o); ok = true;
    }
    if (ok) std::printf("screenshot: %s (%ux%u)\n", path.c_str(), w, h);
}

void Renderer::requestScreenshot(const std::string& path) {
    if (inFrame_) { shotPath_ = path; return; }
    std::vector<uint8_t> px; uint32_t w = 0, h = 0;
    if (!be_ || !be_->captureLastPresented(px, w, h)) { std::fprintf(stderr, "screenshot: nothing has been presented yet\n"); return; }
    writeShot(path, px, w, h);
}

void Renderer::setClear(float r, float g, float b, float a) {
    if (passes_.empty()) return;
    PassInfo& p = passes_[size_t(curPass_)];
    p.clear[0] = r; p.clear[1] = g; p.clear[2] = b; p.clear[3] = a; p.clearSet = true;
}
int Renderer::targetWidth() const {
    if (curPass_ > 0 && size_t(curPass_) < passes_.size()) return targets_[size_t(passes_[size_t(curPass_)].target - 1)].w;
    return width();
}
int Renderer::targetHeight() const {
    if (curPass_ > 0 && size_t(curPass_) < passes_.size()) return targets_[size_t(passes_[size_t(curPass_)].target - 1)].h;
    return height();
}

Renderer::State Renderer::drawState() const {
    State s = st_;
    if (overlay_) { s.depthTest = false; s.depthWrite = false; }
    return s;
}

bool Renderer::sameBatch(const Cmd& a, const Cmd& b) const {
    return a.kind == b.kind && a.kind != kCustom && a.topo == b.topo && a.segment == b.segment && a.overlay == b.overlay && a.pass == b.pass &&
           a.st.vpOn == b.st.vpOn && (!a.st.vpOn || !std::memcmp(a.st.vp, b.st.vp, sizeof a.st.vp)) &&
           a.st.depthTest == b.st.depthTest && a.st.depthWrite == b.st.depthWrite && a.st.blend == b.st.blend &&
           a.st.scissorOn == b.st.scissorOn && (!a.st.scissorOn || (!std::memcmp(a.st.sc, b.st.sc, sizeof a.st.sc))) &&
           a.first + a.count == b.first;
}

void Renderer::pushCmd(const Cmd& c) {
    if (!cmds_.empty() && sameBatch(cmds_.back(), c)) { cmds_.back().count += c.count; return; }
    cmds_.push_back(c);
}

Vertex* Renderer::reserve(uint32_t n) {
    if (nVerts_ + n > maxVerts_) { dropped_ += n; return nullptr; }
    return verts_ + nVerts_;
}

void Renderer::begin3D(const float vp[16], float cx, float cy, float cz, bool overlay) {
    if (!inFrame_) return;
    Segment s{};
    std::memcpy(s.data(), vp, 64);
    s[16] = cx; s[17] = cy; s[18] = cz; s[19] = curPass_ ? -1.0f : 1.0f;   // w < 0: render-target pass
    segs_.push_back(s);
    curSeg_ = int(segs_.size()) - 1;
    overlay_ = overlay;
    st_.depthTest = true;          // like raylib's BeginMode3D
}
void Renderer::end3D() { overlay_ = false; curSeg_ = -1; st_.depthTest = false; }

void Renderer::tri(const Vertex& a, const Vertex& b, const Vertex& c) {
    if (!inFrame_ || curSeg_ < 0) return;
    Vertex* p = reserve(3);
    if (!p) return;
    p[0] = a; p[1] = b; p[2] = c;
    Cmd cmd{}; cmd.kind = kLit; cmd.topo = Topo::Triangles; cmd.st = drawState(); cmd.overlay = overlay_;
    cmd.segment = curSeg_; cmd.first = nVerts_; cmd.count = 3; cmd.pass = uint8_t(curPass_);
    nVerts_ += 3; pushCmd(cmd);
}

void Renderer::line(const Vertex& a, const Vertex& b) {
    if (!inFrame_ || curSeg_ < 0) return;
    Vertex* p = reserve(2);
    if (!p) return;
    p[0] = a; p[1] = b;
    p[0].nx = p[0].ny = p[0].nz = p[1].nx = p[1].ny = p[1].nz = 0;   // unlit
    Cmd cmd{}; cmd.kind = kLit; cmd.topo = Topo::Lines; cmd.st = drawState(); cmd.overlay = overlay_;
    cmd.segment = curSeg_; cmd.first = nVerts_; cmd.count = 2; cmd.pass = uint8_t(curPass_);
    nVerts_ += 2; pushCmd(cmd);
}

void Renderer::tri2D(const Vertex2D& a, const Vertex2D& b, const Vertex2D& c) {
    if (!inFrame_) return;
    Vertex* p = reserve(3);
    if (!p) return;
    const Vertex2D* in[3] = {&a, &b, &c};
    for (int i = 0; i < 3; ++i) p[i] = {in[i]->x, in[i]->y, 0, 0, 0, 0, 0, 0, in[i]->r, in[i]->g, in[i]->b, in[i]->a};
    Cmd cmd{}; cmd.kind = kUi; cmd.topo = Topo::Triangles; cmd.st = st_;
    cmd.st.depthTest = cmd.st.depthWrite = false; cmd.pass = uint8_t(curPass_);
    cmd.first = nVerts_; cmd.count = 3;
    nVerts_ += 3; pushCmd(cmd);
}

// GL clip space to what the backend wants: y flipped and/or z from [-w,w] to [0,w]. (out = Conv * in, column-major.)
static void clipConvert(const float a[16], float o[16], ClipConvention cc) {
    for (int c = 0; c < 4; ++c) {
        float x = a[4 * c], y = a[4 * c + 1], z = a[4 * c + 2], w = a[4 * c + 3];
        o[4 * c] = x;
        o[4 * c + 1] = cc.flipY ? -y : y;
        o[4 * c + 2] = cc.halfZ ? 0.5f * z + 0.5f * w : z;
        o[4 * c + 3] = w;
    }
}

uint32_t Renderer::snapshotUniforms(int shader, const StdUniforms& u) {
    Shader& s = shaders_[size_t(shader - 1)];
    const uint32_t align = std::max(be_->uniformAlign(), 16u);
    const uint32_t slice = (uint32_t(s.block.size()) + align - 1) / align * align;
    if (uboUsed_ + slice > uboSize_) return ~0u;
    uint8_t* dst = ubo_ + uboUsed_;
    std::memcpy(dst, s.block.data(), s.block.size());
    float conv[16];
    auto put = [&](int off, const void* src, size_t bytes) { if (off >= 0) std::memcpy(dst + off, src, bytes); };
    clipConvert(u.mvp, conv, be_->clipConvention(curPass_ != 0));
    put(s.offMvp, conv, 64);
    put(s.offModel, u.model, 64); put(s.offNormal, u.normal, 64);
    put(s.offView, u.view, 64); put(s.offProj, u.proj, 64);
    put(s.offDiffuse, u.diffuse, 16);
    float screen[2] = {float(targetWidth()), float(targetHeight())};
    put(s.offScreen, screen, 8);
    put(s.offShadowMatrix, shadowTex_, 64);
    put(s.offShadowParams, lights_.shadowParams, 16);
    uint32_t off = uboUsed_;
    uboUsed_ += slice;
    return off;
}

void Renderer::drawCustom(int shader, const Vertex* v, uint32_t n, Topo topo, const StdUniforms& u, int texture) {
    if (!inFrame_ || shader < 1 || size_t(shader) > shaders_.size() || !shaders_[size_t(shader - 1)].src || n == 0) return;
    if (nVerts_ + n > maxVerts_) { dropped_ += n; return; }
    if (shadowOnly_ && !castable(topo)) return;   // drawn nowhere
    uint32_t off = snapshotUniforms(shader, u);
    if (off == ~0u) { dropped_ += n; return; }
    std::memcpy(verts_ + nVerts_, v, size_t(n) * sizeof(Vertex));
    Cmd c{}; c.kind = kCustom; c.topo = topo; c.st = st_; c.shader = shader; c.texture = texture > 0 ? texture : 1;
    c.first = nVerts_; c.count = n; c.uboOffset = off; c.pass = shadowOnly_ ? kShadowOnlyPass : uint8_t(curPass_);
    c.caster = addCaster(u, topo);
    nVerts_ += n;
    cmds_.push_back(c);
}

// ------------------------------------------------------------------------------------- render targets
int Renderer::createRenderTarget(int w, int h, int* textureId) {
    if (!be_ || w < 1 || h < 1) return 0;
    const int tex = newTextureSlot();
    if (!tex) return 0;
    int id = 0;
    for (size_t i = 0; i < targets_.size() && !id; ++i) if (!targets_[i].used) id = int(i) + 1;
    if (!id) { targets_.push_back(Target{}); id = int(targets_.size()); }
    if (!be_->createRenderTarget(id, w, h, tex)) { textures_.pop_back(); return 0; }
    Texture& t = textures_[size_t(tex - 1)];
    t.w = w; t.h = h; t.mips = 1; t.filter = 1; t.wrap = 1; t.external = true; t.used = true;
    be_->setSampler(tex, t.filter, t.wrap, false);
    targets_[size_t(id - 1)] = Target{tex, w, h, true};
    if (textureId) *textureId = tex;
    return id;
}

void Renderer::destroyRenderTarget(int id) {
    if (id < 1 || size_t(id) > targets_.size() || !targets_[size_t(id - 1)].used) return;
    Target& t = targets_[size_t(id - 1)];
    be_->destroyRenderTarget(id);
    if (t.texture) textures_[size_t(t.texture - 1)].used = false;
    t = Target{};
}

void Renderer::beginTarget(int id) {
    if (!inFrame_ || id < 1 || size_t(id) > targets_.size() || !targets_[size_t(id - 1)].used || passes_.size() >= 250) return;
    PassInfo p; p.target = id;
    passes_.push_back(p);
    curPass_ = int(passes_.size()) - 1;
    st_ = State{};            // each target starts from default state, like a fresh render context
    curSeg_ = -1; overlay_ = false;
}
void Renderer::endTarget() {
    if (curPass_ == 0) return;
    curPass_ = 0;
    st_ = State{};
    curSeg_ = -1; overlay_ = false;
}

// ------------------------------------------------------------------------------------- GPU meshes
int Renderer::createMesh(const Vertex* v, uint32_t n, bool dynamic) {
    if (!be_ || !n) return 0;
    int id = 0;
    for (size_t i = 0; i < meshes_.size() && !id; ++i) if (!meshes_[i].used) id = int(i) + 1;   // reuse a freed slot
    if (!id) { meshes_.push_back(GpuMesh{}); id = int(meshes_.size()); }
    if (!be_->createMesh(id, v, n, dynamic)) return 0;
    GpuMesh& m = meshes_[size_t(id - 1)];
    m.count = n; m.dynamic = dynamic; m.used = true; m.dirty = false;
    if (dynamic) m.cpu.assign(v, v + n);
    return id;
}

void Renderer::updateMeshAttribute(int id, int attrib, const void* data, size_t bytes, size_t byteOffset) {
    if (id < 1 || size_t(id) > meshes_.size() || !meshes_[size_t(id - 1)].used || !data) return;
    GpuMesh& m = meshes_[size_t(id - 1)];
    if (!m.dynamic) return;   // static meshes are immutable (upload with dynamic=true to update)
    size_t elem = attrib == 0 || attrib == 2 ? 12 : attrib == 1 ? 8 : attrib == 3 ? 4 : 0;
    if (!elem) return;
    size_t first = byteOffset / elem, n = std::min(bytes / elem, m.cpu.size() > first ? m.cpu.size() - first : 0);
    const uint8_t* src = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < n; ++i) {
        Vertex& d = m.cpu[first + i];
        const uint8_t* e = src + i * elem;
        if (attrib == 0) std::memcpy(&d.x, e, 12);
        else if (attrib == 1) std::memcpy(&d.u, e, 8);
        else if (attrib == 2) std::memcpy(&d.nx, e, 12);
        else std::memcpy(&d.r, e, 4);
    }
    m.dirty = true;
}

void Renderer::destroyMesh(int id) {
    if (id < 1 || size_t(id) > meshes_.size() || !meshes_[size_t(id - 1)].used) return;
    be_->destroyMesh(id);   // the backend keeps it until the GPU is done with it
    meshes_[size_t(id - 1)] = GpuMesh{};
}

void Renderer::drawCustomMesh(int shader, int mesh, Topo topo, const StdUniforms& u, int texture) {
    if (!inFrame_ || shader < 1 || size_t(shader) > shaders_.size() || !shaders_[size_t(shader - 1)].src) return;
    if (mesh < 1 || size_t(mesh) > meshes_.size() || !meshes_[size_t(mesh - 1)].used) return;
    GpuMesh& m = meshes_[size_t(mesh - 1)];
    if (shadowOnly_ && !castable(topo)) return;   // drawn nowhere
    if (m.dynamic && m.dirty) { be_->updateMesh(mesh, m.cpu.data(), uint32_t(m.cpu.size())); m.dirty = false; }
    uint32_t off = snapshotUniforms(shader, u);
    if (off == ~0u) { dropped_ += m.count; return; }
    Cmd c{}; c.kind = kCustom; c.topo = topo; c.st = st_; c.shader = shader; c.texture = texture > 0 ? texture : 1;
    c.mesh = mesh; c.first = 0; c.count = m.count; c.uboOffset = off; c.pass = shadowOnly_ ? kShadowOnlyPass : uint8_t(curPass_);
    c.caster = addCaster(u, topo);
    cmds_.push_back(c);
}

void Renderer::setSun(float dx, float dy, float dz, float r, float g, float b, float k) {
    float l = std::sqrt(dx * dx + dy * dy + dz * dz); if (l == 0) l = 1;
    lights_.sunDir[0] = dx / l; lights_.sunDir[1] = dy / l; lights_.sunDir[2] = dz / l; lights_.sunDir[3] = 0;
    lights_.sunColor[0] = r * k; lights_.sunColor[1] = g * k; lights_.sunColor[2] = b * k; lights_.sunColor[3] = 0;
    updateShadow();
}
void Renderer::setAmbient(const float sky[3], const float gnd[3]) {
    for (int i = 0; i < 3; ++i) { lights_.ambSky[i] = sky[i]; lights_.ambGround[i] = gnd[i]; }
}
bool Renderer::addPointLight(float x, float y, float z, float range, float r, float g, float b, float k) {
    if (nPoint_ >= kMaxPointLights) return false;
    float* p = lights_.pts[nPoint_++];
    p[0] = x; p[1] = y; p[2] = z; p[3] = range; p[4] = r; p[5] = g; p[6] = b; p[7] = k;
    lights_.counts[0] = float(nPoint_);
    return true;
}

static constexpr uint32_t kShadowRes = 2048;   // every backend's shadow map

static compat::Matrix fromFloats(const float f[16]) {
    compat::Matrix m;
    m.m0 = f[0]; m.m1 = f[1]; m.m2 = f[2]; m.m3 = f[3]; m.m4 = f[4]; m.m5 = f[5]; m.m6 = f[6]; m.m7 = f[7];
    m.m8 = f[8]; m.m9 = f[9]; m.m10 = f[10]; m.m11 = f[11]; m.m12 = f[12]; m.m13 = f[13]; m.m14 = f[14]; m.m15 = f[15];
    return m;
}

// The sun's view of the shadowed sphere (GL convention; each backend converts it). Its centre moves in whole texels
// across the sun's view, so shadows hold still as the camera moves instead of crawling.
void Renderer::updateShadow() {
    using namespace foundry::compat;
    const Vector3 d = Vector3Normalize({lights_.sunDir[0], lights_.sunDir[1], lights_.sunDir[2]});
    const Vector3 up = std::fabs(d.y) > 0.98f ? Vector3{1, 0, 0} : Vector3{0, 1, 0};
    const Matrix view = MatrixLookAt({0, 0, 0}, d, up);   // looking along the light
    const float r = std::max(shadowR_, 0.01f), texel = 2.0f * r / float(kShadowRes);
    Vector3 c = Vector3Transform({shadowC_[0], shadowC_[1], shadowC_[2]}, view);
    c.x = std::floor(c.x / texel) * texel;
    c.y = std::floor(c.y / texel) * texel;
    // Depth from well on the sun's side of the sphere (tall things out there still cast into it) to its far side.
    const Matrix lvp = MatrixMultiply(view, MatrixOrtho(c.x - r, c.x + r, c.y - r, c.y + r, -c.z - 3.0f * r, -c.z + 2.0f * r));
    const float16 m = MatrixToFloatV(lvp);
    std::memcpy(lights_.shadowVP, m.v, 64);
    lights_.shadowParams[0] = shadowOn_ ? 1.0f : 0.0f;
    lights_.shadowParams[1] = 1.0f / float(kShadowRes);
    lights_.shadowParams[2] = texel;
    lights_.shadowParams[3] = shadowStrength_;
    // For custom shaders: straight to the map's texture coordinates and depth. Rows run up the map in OpenGL and
    // down it elsewhere (the other APIs' shadow passes flip y); depth is 0..1 everywhere.
    const bool gl = be_ && be_->api() == Api::OpenGL;
    Matrix bias = MatrixIdentity();
    bias.m0 = 0.5f; bias.m5 = gl ? 0.5f : -0.5f; bias.m10 = 0.5f;
    bias.m12 = 0.5f; bias.m13 = 0.5f; bias.m14 = 0.5f;
    const float16 t = MatrixToFloatV(MatrixMultiply(lvp, bias));
    std::memcpy(shadowTex_, t.v, 64);
}

bool Renderer::castable(Topo topo) const {
    return casting_ && shadowOn_ && topo == Topo::Triangles && curPass_ == 0 && st_.depthWrite;
}

int32_t Renderer::addCaster(const StdUniforms& u, Topo topo) {
    if (!castable(topo)) return -1;
    std::array<float, 16> m;
    std::memcpy(m.data(), u.model, 64);
    casterModels_.push_back(m);
    return int32_t(casterModels_.size() - 1);
}

void Renderer::endFrame() {
    if (!inFrame_) return;
    updateShadow();
    casters_.resize(casterModels_.size());
    {
        using namespace foundry::compat;
        const Matrix lvp = fromFloats(lights_.shadowVP);
        for (size_t i = 0; i < casterModels_.size(); ++i) {
            const float16 m = MatrixToFloatV(MatrixMultiply(fromFloats(casterModels_[i].data()), lvp));
            std::memcpy(casters_[i].data(), m.v, 64);
        }
    }
    const bool shot = !shotPath_.empty();
    FrameInput in{cmds_, segs_, passes_, nVerts_, uboUsed_, lights_, shadowOn_, shot, &casters_};
    be_->endFrame(in);
    inFrame_ = false;
    if (dropped_) { std::fprintf(stderr, "renderer: dropped %u vertices (buffer full)\n", dropped_); dropped_ = 0; }
    if (shot) {
        std::vector<uint8_t> px; uint32_t w, h;
        if (be_->takeCapture(px, w, h)) writeShot(shotPath_, px, w, h);
        shotPath_.clear();
    }
}

} // namespace foundry::render
