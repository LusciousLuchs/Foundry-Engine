// Direct3D 11 backend. The window pass draws into an offscreen colour target (multisampled when MSAA is on), which is
// resolved into a plain copy, copied to the swap chain and kept for screenshots.
#include "render/Backend.hpp"
#include "render/BuiltinShaders.hpp"
#include "render/Renderer.hpp"
#include "render/d3d/Com.hpp"
#include "render/d3d/ShaderCompiler.hpp"
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <unordered_map>

namespace foundry::render {
namespace {

using d3d::Com;

constexpr UINT kShadowRes = 2048;
constexpr uint32_t kVertBytes = 40u << 20, kUboBytes = 8u << 20, kCustomCb = 4096;
constexpr DXGI_FORMAT kColor = DXGI_FORMAT_R8G8B8A8_UNORM;

class D3D11Backend final : public Backend {
public:
    ~D3D11Backend() override { shutdown(); }
    Api api() const override { return Api::D3D11; }
    bool init(platform::Window& win) override;
    void shutdown() override;
    const char* deviceName() const override { return name_.c_str(); }

    bool beginFrame() override;
    int width() const override { return int(w_); }
    int height() const override { return int(h_); }
    Vertex* vertexArena() override { return verts_.data(); }
    uint32_t vertexCapacity() const override { return uint32_t(verts_.size()); }
    uint8_t* uniformArena() override { return ubo_.data(); }
    uint32_t uniformCapacity() const override { return kUboBytes; }
    uint32_t uniformAlign() const override { return 16; }
    void endFrame(const FrameInput& in) override;
    bool takeCapture(std::vector<uint8_t>& px, uint32_t& w, uint32_t& h) override {
        if (!captured_) return false;
        px = std::move(cap_); w = capW_; h = capH_; captured_ = false;
        return true;
    }
    bool captureLastPresented(std::vector<uint8_t>& px, uint32_t& w, uint32_t& h) override { return presented_ && readBack(px, w, h); }
    // D3D's NDC y points up the screen like GL's, so the window needs no flip; render targets flip to keep GL's rows.
    ClipConvention clipConvention(bool rt) const override { return {rt, true}; }
    void setVsync(bool on) override { vsync_ = on; }
    void setMsaa(bool on) override;
    bool msaa() const override { return samples_ > 1; }

    bool createShader(int id, const PortedShader& s) override;
    void destroyShader(int id) override;
    bool createTexture(int id, int w, int h, const void* rgba, int mips) override;
    void updateTexture(int id, int x, int y, int w, int h, const void* pixels, int pitch) override;
    void setSampler(int id, int filter, int wrap, bool useMips) override;
    void destroyTexture(int id) override;
    bool createRenderTarget(int id, int w, int h, int textureId) override;
    void destroyRenderTarget(int id) override;
    bool createMesh(int id, const Vertex* v, uint32_t n, bool dynamic) override;
    void updateMesh(int id, const Vertex* v, uint32_t n) override;
    void destroyMesh(int id) override;

private:
    struct Program { Com<ID3D11VertexShader> vs; Com<ID3D11PixelShader> ps; Com<ID3D11InputLayout> layout; uint32_t block = 0; };
    struct Texture {
        Com<ID3D11Texture2D> tex;
        Com<ID3D11ShaderResourceView> srv;
        Com<ID3D11SamplerState> sampler;
        int mips = 1;
        bool used = false;
    };
    struct GpuMesh { Com<ID3D11Buffer> buf; uint32_t n = 0; bool dynamic = false, used = false; };
    struct Target { Com<ID3D11Texture2D> depth; Com<ID3D11RenderTargetView> rtv; Com<ID3D11DepthStencilView> dsv; int texture = 0, w = 0, h = 0; bool used = false; };

    bool makeProgram(Program& p, const char* vsSrc, const char* vsEntry, const char* psSrc, const char* psEntry, const char* name);
    bool createSceneTargets();
    bool makeBuffer(UINT bytes, UINT bind, Com<ID3D11Buffer>& out, const void* init = nullptr, bool dynamic = true);
    void upload(ID3D11Buffer* b, const void* data, size_t bytes);
    bool readBack(std::vector<uint8_t>& px, uint32_t& w, uint32_t& h);
    ID3D11RasterizerState* raster(bool cull, bool ccw, bool bias);
    ID3D11DepthStencilState* depthState(bool test, bool write);
    Texture* tex(int id) { return id >= 1 && size_t(id) <= textures_.size() && textures_[size_t(id - 1)].used ? &textures_[size_t(id - 1)] : nullptr; }
    template <class T> static T& slot(std::vector<T>& v, int id) { if (size_t(id) > v.size()) v.resize(size_t(id)); return v[size_t(id - 1)]; }

    platform::Window* win_ = nullptr;
    std::string name_ = "Direct3D 11";
    Com<ID3D11Device> dev_;
    Com<ID3D11DeviceContext> ctx_;
    Com<IDXGISwapChain> swap_;
    bool flipModel_ = false, vsync_ = true, presented_ = false, captured_ = false;
    UINT w_ = 0, h_ = 0, samples_ = 1;
    // window pass
    Com<ID3D11Texture2D> color_, colorMs_, depth_;
    Com<ID3D11RenderTargetView> colorRtv_, colorMsRtv_;
    Com<ID3D11DepthStencilView> depthDsv_;
    // shadow map
    Com<ID3D11Texture2D> shadowTex_;
    Com<ID3D11DepthStencilView> shadowDsv_;
    Com<ID3D11ShaderResourceView> shadowSrv_;
    Com<ID3D11SamplerState> shadowSampler_, defaultSampler_;
    // per-frame data
    std::vector<Vertex> verts_;
    std::vector<uint8_t> ubo_;
    Com<ID3D11Buffer> vb_, cbSeg_, cbUi_, cbShadow_, cbLights_, cbCustom_;
    Program lit_, ui_, shadow_;
    Com<ID3D11BlendState> blend_[4];
    std::unordered_map<uint32_t, Com<ID3D11RasterizerState>> raster_;
    std::unordered_map<uint32_t, Com<ID3D11DepthStencilState>> depthStates_;
    std::vector<Program> shaders_;
    std::vector<Texture> textures_;
    std::vector<GpuMesh> meshes_;
    std::vector<Target> targets_;
    std::vector<uint8_t> cap_;
    uint32_t capW_ = 0, capH_ = 0;
};

// ------------------------------------------------------------------------------------- init
bool D3D11Backend::init(platform::Window& win) {
    win_ = &win;
    if (!d3d::compilerAvailable()) { std::fprintf(stderr, "renderer: Direct3D 11: no HLSL compiler (d3dcompiler_47.dll)\n"); return false; }
    HMODULE lib = LoadLibraryA("d3d11.dll");
    if (!lib) { std::fprintf(stderr, "renderer: Direct3D 11 not installed\n"); return false; }
    using CreateFn = decltype(&D3D11CreateDevice);
    auto create = reinterpret_cast<CreateFn>(reinterpret_cast<void*>(GetProcAddress(lib, "D3D11CreateDevice")));
    if (!create) return false;
    D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL got{};
    HRESULT hr = create(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION, dev_.put(), &got, ctx_.put());
    if (hr == E_INVALIDARG)   // runtimes that predate 11.1
        hr = create(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels + 1, 1, D3D11_SDK_VERSION, dev_.put(), &got, ctx_.put());
    if (FAILED(hr)) { std::fprintf(stderr, "renderer: no Direct3D 11 (feature level 11_0) device (0x%08lx)\n", hr); return false; }

    Com<IDXGIDevice> dxgiDev;
    Com<IDXGIAdapter> adapter;
    if (FAILED(dev_->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(dxgiDev.put()))) ||
        FAILED(dxgiDev->GetAdapter(adapter.put()))) return false;
    DXGI_ADAPTER_DESC ad{};
    if (SUCCEEDED(adapter->GetDesc(&ad))) {
        char buf[256]{};
        WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, buf, sizeof buf - 1, nullptr, nullptr);
        name_ = buf;
    }

    w_ = UINT(std::max(1, win.width())); h_ = UINT(std::max(1, win.height()));
    HWND hwnd = static_cast<HWND>(win.nativeHandle());
    Com<IDXGIFactory2> f2;
    if (SUCCEEDED(adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(f2.put())))) {
        DXGI_SWAP_CHAIN_DESC1 sd{};
        sd.Width = w_; sd.Height = h_; sd.Format = kColor; sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 2;
        sd.Scaling = DXGI_SCALING_STRETCH; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        Com<IDXGISwapChain1> sc1;
        if (SUCCEEDED(f2->CreateSwapChainForHwnd(dev_.get(), hwnd, &sd, nullptr, nullptr, sc1.put())) &&
            SUCCEEDED(sc1->QueryInterface(__uuidof(IDXGISwapChain), reinterpret_cast<void**>(swap_.put()))))
            flipModel_ = true;
        f2->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    }
    if (!swap_) {   // Windows 7/8: blt model
        Com<IDXGIFactory> f;
        if (FAILED(adapter->GetParent(__uuidof(IDXGIFactory), reinterpret_cast<void**>(f.put())))) return false;
        DXGI_SWAP_CHAIN_DESC sd{};
        sd.BufferDesc.Width = w_; sd.BufferDesc.Height = h_; sd.BufferDesc.Format = kColor;
        sd.SampleDesc.Count = 1; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 1;
        sd.OutputWindow = hwnd; sd.Windowed = TRUE; sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        if (FAILED(f->CreateSwapChain(dev_.get(), &sd, swap_.put()))) { std::fprintf(stderr, "renderer: Direct3D 11 swap chain failed\n"); return false; }
        f->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);
    }

    if (!makeProgram(lit_, builtin::kHlslLit, "vs_main", builtin::kHlslLit, "ps_main", "lit") ||
        !makeProgram(ui_, builtin::kHlslUi, "vs_main", builtin::kHlslUi, "ps_main", "ui") ||
        !makeProgram(shadow_, builtin::kHlslShadow, "vs_main", nullptr, nullptr, "shadow")) return false;

    verts_.resize(kVertBytes / sizeof(Vertex));
    ubo_.resize(kUboBytes + kCustomCb);
    if (!makeBuffer(kVertBytes, D3D11_BIND_VERTEX_BUFFER, vb_) || !makeBuffer(80, D3D11_BIND_CONSTANT_BUFFER, cbSeg_) ||
        !makeBuffer(16, D3D11_BIND_CONSTANT_BUFFER, cbUi_) || !makeBuffer(64, D3D11_BIND_CONSTANT_BUFFER, cbShadow_) ||
        !makeBuffer(sizeof(LightsBlock), D3D11_BIND_CONSTANT_BUFFER, cbLights_) || !makeBuffer(kCustomCb, D3D11_BIND_CONSTANT_BUFFER, cbCustom_))
        return false;

    // shadow map: typeless so it can be both a depth target and a texture
    D3D11_TEXTURE2D_DESC td{};
    td.Width = td.Height = kShadowRes; td.MipLevels = td.ArraySize = 1; td.Format = DXGI_FORMAT_R32_TYPELESS;
    td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(dev_->CreateTexture2D(&td, nullptr, shadowTex_.put()))) return false;
    D3D11_DEPTH_STENCIL_VIEW_DESC dsv{};
    dsv.Format = DXGI_FORMAT_D32_FLOAT; dsv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format = DXGI_FORMAT_R32_FLOAT; srv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; srv.Texture2D.MipLevels = 1;
    if (FAILED(dev_->CreateDepthStencilView(shadowTex_.get(), &dsv, shadowDsv_.put())) ||
        FAILED(dev_->CreateShaderResourceView(shadowTex_.get(), &srv, shadowSrv_.put()))) return false;

    D3D11_SAMPLER_DESC ss{};
    ss.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    ss.AddressU = ss.AddressV = ss.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
    ss.BorderColor[0] = ss.BorderColor[1] = ss.BorderColor[2] = ss.BorderColor[3] = 1.0f;
    ss.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL; ss.MaxLOD = 0;
    if (FAILED(dev_->CreateSamplerState(&ss, shadowSampler_.put()))) return false;
    D3D11_SAMPLER_DESC ds{};
    ds.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; ds.AddressU = ds.AddressV = ds.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    ds.ComparisonFunc = D3D11_COMPARISON_NEVER; ds.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(dev_->CreateSamplerState(&ds, defaultSampler_.put()))) return false;

    for (int b = 0; b < 4; ++b) {
        D3D11_BLEND_DESC bd{};
        auto& rt = bd.RenderTarget[0];
        rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        rt.BlendOp = rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        switch (Blend(b)) {
            case Blend::Off: break;
            case Blend::Alpha:
                rt.BlendEnable = TRUE; rt.SrcBlend = rt.SrcBlendAlpha = D3D11_BLEND_SRC_ALPHA;
                rt.DestBlend = rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA; break;
            case Blend::Additive:
                rt.BlendEnable = TRUE; rt.SrcBlend = rt.SrcBlendAlpha = D3D11_BLEND_SRC_ALPHA;
                rt.DestBlend = rt.DestBlendAlpha = D3D11_BLEND_ONE; break;
            case Blend::Multiplied:
                rt.BlendEnable = TRUE; rt.SrcBlend = D3D11_BLEND_DEST_COLOR; rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
                rt.SrcBlendAlpha = D3D11_BLEND_DEST_ALPHA; rt.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA; break;
        }
        if (FAILED(dev_->CreateBlendState(&bd, blend_[b].put()))) return false;
    }
    return createSceneTargets();
}

bool D3D11Backend::makeProgram(Program& p, const char* vsSrc, const char* vsEntry, const char* psSrc, const char* psEntry, const char* name) {
    std::vector<uint8_t> vs, ps;
    if (!vsSrc || !d3d::compileHlsl(vsSrc, vsEntry, "vs_5_0", name, vs)) return false;
    if (psSrc && !d3d::compileHlsl(psSrc, psEntry, "ps_5_0", name, ps)) return false;
    if (FAILED(dev_->CreateVertexShader(vs.data(), vs.size(), nullptr, p.vs.put()))) return false;
    if (psSrc && FAILED(dev_->CreatePixelShader(ps.data(), ps.size(), nullptr, p.ps.put()))) return false;
    // Elements a shader doesn't read are ignored, so one layout description serves every shader.
    D3D11_INPUT_ELEMENT_DESC el[4] = {
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32_FLOAT, 0, 20, D3D11_INPUT_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 3, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 32, D3D11_INPUT_PER_VERTEX_DATA, 0}};
    if (FAILED(dev_->CreateInputLayout(el, 4, vs.data(), vs.size(), p.layout.put()))) {
        std::fprintf(stderr, "renderer: %s: vertex inputs don't match the vertex format\n", name);
        return false;
    }
    return true;
}

bool D3D11Backend::makeBuffer(UINT bytes, UINT bind, Com<ID3D11Buffer>& out, const void* init, bool dynamic) {
    D3D11_BUFFER_DESC bd{};
    bd.ByteWidth = bytes; bd.BindFlags = bind;
    bd.Usage = dynamic ? D3D11_USAGE_DYNAMIC : D3D11_USAGE_IMMUTABLE;
    bd.CPUAccessFlags = dynamic ? D3D11_CPU_ACCESS_WRITE : 0;
    D3D11_SUBRESOURCE_DATA sd{init, 0, 0};
    return SUCCEEDED(dev_->CreateBuffer(&bd, init ? &sd : nullptr, out.put()));
}

void D3D11Backend::upload(ID3D11Buffer* b, const void* data, size_t bytes) {
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx_->Map(b, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) return;
    std::memcpy(m.pData, data, bytes);
    ctx_->Unmap(b, 0);
}

bool D3D11Backend::createSceneTargets() {
    color_.reset(); colorMs_.reset(); depth_.reset(); colorRtv_.reset(); colorMsRtv_.reset(); depthDsv_.reset();
    D3D11_TEXTURE2D_DESC td{};
    td.Width = w_; td.Height = h_; td.MipLevels = td.ArraySize = 1; td.Format = kColor; td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(dev_->CreateTexture2D(&td, nullptr, color_.put())) || FAILED(dev_->CreateRenderTargetView(color_.get(), nullptr, colorRtv_.put())))
        return false;
    if (samples_ > 1) {
        td.SampleDesc.Count = samples_;
        if (FAILED(dev_->CreateTexture2D(&td, nullptr, colorMs_.put())) || FAILED(dev_->CreateRenderTargetView(colorMs_.get(), nullptr, colorMsRtv_.put())))
            return false;
    }
    td.Format = DXGI_FORMAT_D32_FLOAT; td.BindFlags = D3D11_BIND_DEPTH_STENCIL; td.SampleDesc.Count = samples_;
    return SUCCEEDED(dev_->CreateTexture2D(&td, nullptr, depth_.put())) && SUCCEEDED(dev_->CreateDepthStencilView(depth_.get(), nullptr, depthDsv_.put()));
}

ID3D11RasterizerState* D3D11Backend::raster(bool cull, bool ccw, bool bias) {
    const bool ms = samples_ > 1;
    uint32_t key = uint32_t(cull) | uint32_t(ccw) << 1 | uint32_t(bias) << 2 | uint32_t(ms) << 3;
    auto& r = raster_[key];
    if (!r) {
        D3D11_RASTERIZER_DESC rd{};
        rd.FillMode = D3D11_FILL_SOLID; rd.CullMode = cull ? D3D11_CULL_BACK : D3D11_CULL_NONE;
        rd.FrontCounterClockwise = ccw; rd.DepthClipEnable = TRUE; rd.ScissorEnable = TRUE; rd.MultisampleEnable = ms;
        if (bias) { rd.DepthBias = 2; rd.SlopeScaledDepthBias = 2.0f; }
        dev_->CreateRasterizerState(&rd, r.put());
    }
    return r.get();
}

ID3D11DepthStencilState* D3D11Backend::depthState(bool test, bool write) {
    auto& d = depthStates_[uint32_t(test) | uint32_t(write) << 1];
    if (!d) {
        D3D11_DEPTH_STENCIL_DESC dd{};
        // Vulkan/GL semantics: with the test off nothing is written either.
        dd.DepthEnable = test; dd.DepthWriteMask = write ? D3D11_DEPTH_WRITE_MASK_ALL : D3D11_DEPTH_WRITE_MASK_ZERO;
        dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
        dev_->CreateDepthStencilState(&dd, d.put());
    }
    return d.get();
}

void D3D11Backend::shutdown() {
    if (ctx_) { ctx_->ClearState(); ctx_->Flush(); }
    shaders_.clear(); textures_.clear(); meshes_.clear(); targets_.clear();
    raster_.clear(); depthStates_.clear();
    for (auto& b : blend_) b.reset();
    lit_ = Program{}; ui_ = Program{}; shadow_ = Program{};
    vb_.reset(); cbSeg_.reset(); cbUi_.reset(); cbShadow_.reset(); cbLights_.reset(); cbCustom_.reset();
    shadowSampler_.reset(); defaultSampler_.reset(); shadowSrv_.reset(); shadowDsv_.reset(); shadowTex_.reset();
    colorRtv_.reset(); colorMsRtv_.reset(); depthDsv_.reset(); color_.reset(); colorMs_.reset(); depth_.reset();
    swap_.reset(); ctx_.reset(); dev_.reset();
}

// ------------------------------------------------------------------------------------- resources
bool D3D11Backend::createShader(int id, const PortedShader& s) {
    if (s.blockSize > kCustomCb) { std::fprintf(stderr, "shader %s: uniform block too large\n", s.name); return false; }
    Program& p = slot(shaders_, id);
    p = Program{};
    p.block = s.blockSize;
    if (!s.hlslVs || !s.hlslFs) { std::fprintf(stderr, "shader %s: no HLSL version\n", s.name); return false; }
    return makeProgram(p, s.hlslVs, "main", s.hlslFs, "main", s.name);
}

void D3D11Backend::destroyShader(int id) {
    if (id >= 1 && size_t(id) <= shaders_.size()) shaders_[size_t(id - 1)] = Program{};
}

bool D3D11Backend::createTexture(int id, int w, int h, const void* rgba, int mips) {
    Texture t;
    t.mips = mips;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = UINT(w); td.Height = UINT(h); td.MipLevels = UINT(mips); td.ArraySize = 1; td.Format = kColor;
    td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | (mips > 1 ? D3D11_BIND_RENDER_TARGET : 0);
    td.MiscFlags = mips > 1 ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
    if (FAILED(dev_->CreateTexture2D(&td, nullptr, t.tex.put())) || FAILED(dev_->CreateShaderResourceView(t.tex.get(), nullptr, t.srv.put())))
        return false;
    std::vector<uint8_t> zero;
    if (!rgba) { zero.assign(size_t(w) * size_t(h) * 4, 0); rgba = zero.data(); }
    ctx_->UpdateSubresource(t.tex.get(), 0, nullptr, rgba, UINT(w) * 4, 0);
    if (mips > 1) ctx_->GenerateMips(t.srv.get());
    t.used = true;
    slot(textures_, id) = std::move(t);
    return true;
}

void D3D11Backend::updateTexture(int id, int x, int y, int w, int h, const void* pixels, int pitch) {
    Texture* t = tex(id);
    if (!t) return;
    D3D11_BOX box{UINT(x), UINT(y), 0, UINT(x + w), UINT(y + h), 1};
    ctx_->UpdateSubresource(t->tex.get(), 0, &box, pixels, UINT(pitch), 0);
}

void D3D11Backend::setSampler(int id, int filter, int wrap, bool useMips) {
    Texture* t = tex(id);
    if (!t) return;
    static const D3D11_TEXTURE_ADDRESS_MODE wraps[4] = {D3D11_TEXTURE_ADDRESS_WRAP, D3D11_TEXTURE_ADDRESS_CLAMP,
                                                        D3D11_TEXTURE_ADDRESS_MIRROR, D3D11_TEXTURE_ADDRESS_MIRROR_ONCE};
    D3D11_SAMPLER_DESC sd{};
    sd.Filter = filter == 0 ? D3D11_FILTER_MIN_MAG_MIP_POINT : filter == 1 ? D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = wraps[wrap & 3];
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = useMips ? float(t->mips - 1) : 0.0f;
    t->sampler.reset();
    dev_->CreateSamplerState(&sd, t->sampler.put());
}

void D3D11Backend::destroyTexture(int id) {
    if (Texture* t = tex(id)) *t = Texture{};
}

bool D3D11Backend::createRenderTarget(int id, int w, int h, int textureId) {
    Target t;
    t.w = w; t.h = h; t.texture = textureId;
    Texture tx;
    D3D11_TEXTURE2D_DESC td{};
    td.Width = UINT(w); td.Height = UINT(h); td.MipLevels = td.ArraySize = 1; td.Format = kColor; td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(dev_->CreateTexture2D(&td, nullptr, tx.tex.put())) || FAILED(dev_->CreateShaderResourceView(tx.tex.get(), nullptr, tx.srv.put())) ||
        FAILED(dev_->CreateRenderTargetView(tx.tex.get(), nullptr, t.rtv.put()))) return false;
    td.Format = DXGI_FORMAT_D32_FLOAT; td.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    if (FAILED(dev_->CreateTexture2D(&td, nullptr, t.depth.put())) || FAILED(dev_->CreateDepthStencilView(t.depth.get(), nullptr, t.dsv.put())))
        return false;
    const float z[4] = {0, 0, 0, 0};
    ctx_->ClearRenderTargetView(t.rtv.get(), z);   // start defined: transparent black
    tx.mips = 1; tx.used = true;
    slot(textures_, textureId) = std::move(tx);
    t.used = true;
    slot(targets_, id) = std::move(t);
    return true;
}

void D3D11Backend::destroyRenderTarget(int id) {
    if (id < 1 || size_t(id) > targets_.size() || !targets_[size_t(id - 1)].used) return;
    Target& t = targets_[size_t(id - 1)];
    destroyTexture(t.texture);
    t = Target{};
}

bool D3D11Backend::createMesh(int id, const Vertex* v, uint32_t n, bool dynamic) {
    GpuMesh m;
    m.dynamic = dynamic; m.n = n; m.used = true;
    if (n && !makeBuffer(UINT(n * sizeof(Vertex)), D3D11_BIND_VERTEX_BUFFER, m.buf, dynamic ? nullptr : v, dynamic)) return false;
    if (n && dynamic) upload(m.buf.get(), v, size_t(n) * sizeof(Vertex));
    slot(meshes_, id) = std::move(m);
    return true;
}

void D3D11Backend::updateMesh(int id, const Vertex* v, uint32_t n) {
    if (id < 1 || size_t(id) > meshes_.size() || !meshes_[size_t(id - 1)].used) return;
    GpuMesh& m = meshes_[size_t(id - 1)];
    if (!m.dynamic || !m.buf) return;
    upload(m.buf.get(), v, size_t(std::min(n, m.n)) * sizeof(Vertex));
}

void D3D11Backend::destroyMesh(int id) {
    if (id >= 1 && size_t(id) <= meshes_.size()) meshes_[size_t(id - 1)] = GpuMesh{};
}

// ------------------------------------------------------------------------------------- frames
bool D3D11Backend::beginFrame() {
    if (win_->minimized()) return false;
    if (win_->consumeResized() || UINT(win_->width()) != w_ || UINT(win_->height()) != h_) {
        w_ = UINT(win_->width()); h_ = UINT(win_->height());
        ctx_->OMSetRenderTargets(0, nullptr, nullptr);
        ctx_->ClearState();
        if (FAILED(swap_->ResizeBuffers(0, w_, h_, DXGI_FORMAT_UNKNOWN, 0)) || !createSceneTargets()) return false;
        presented_ = false;
    }
    return true;
}

void D3D11Backend::setMsaa(bool on) {
    UINT want = 1;
    if (on) {
        UINT q = 0;
        if (SUCCEEDED(dev_->CheckMultisampleQualityLevels(kColor, 4, &q)) && q > 0) want = 4;
    }
    if (want == samples_) return;
    samples_ = want;
    raster_.clear();
    createSceneTargets();
}

bool D3D11Backend::readBack(std::vector<uint8_t>& px, uint32_t& w, uint32_t& h) {
    if (!color_) return false;
    D3D11_TEXTURE2D_DESC td{};
    color_->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; td.MiscFlags = 0;
    Com<ID3D11Texture2D> st;
    if (FAILED(dev_->CreateTexture2D(&td, nullptr, st.put()))) return false;
    ctx_->CopyResource(st.get(), color_.get());
    D3D11_MAPPED_SUBRESOURCE m{};
    if (FAILED(ctx_->Map(st.get(), 0, D3D11_MAP_READ, 0, &m))) return false;
    w = td.Width; h = td.Height;
    px.resize(size_t(w) * size_t(h) * 4);
    for (uint32_t r = 0; r < h; ++r)
        std::memcpy(px.data() + size_t(r) * w * 4, static_cast<const uint8_t*>(m.pData) + size_t(r) * m.RowPitch, size_t(w) * 4);
    ctx_->Unmap(st.get(), 0);
    for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;   // the window is opaque
    return true;
}

void D3D11Backend::endFrame(const FrameInput& in) {
    ID3D11DeviceContext* c = ctx_.get();
    ID3D11ShaderResourceView* noSrv[2] = {nullptr, nullptr};
    c->PSSetShaderResources(0, 2, noSrv);
    if (in.nVerts) {
        D3D11_MAPPED_SUBRESOURCE m{};
        if (SUCCEEDED(c->Map(vb_.get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
            std::memcpy(m.pData, verts_.data(), size_t(in.nVerts) * sizeof(Vertex));
            c->Unmap(vb_.get(), 0);
        }
    }
    upload(cbLights_.get(), &in.lights, sizeof(LightsBlock));
    const UINT stride = sizeof(Vertex), zero = 0;
    ID3D11Buffer* vb = vb_.get();
    c->IASetVertexBuffers(0, 1, &vb, &stride, &zero);

    // ---- sun shadow map ----
    c->OMSetRenderTargets(0, nullptr, shadowDsv_.get());
    c->ClearDepthStencilView(shadowDsv_.get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
    if (in.shadowOn && (in.nVerts || (in.casters && !in.casters->empty()))) {
        D3D11_VIEWPORT svp{0, 0, float(kShadowRes), float(kShadowRes), 0, 1};
        D3D11_RECT ssc{0, 0, LONG(kShadowRes), LONG(kShadowRes)};
        c->RSSetViewports(1, &svp);
        c->RSSetScissorRects(1, &ssc);
        c->RSSetState(raster(false, true, true));
        c->OMSetDepthStencilState(depthState(true, true), 0);
        c->OMSetBlendState(blend_[0].get(), nullptr, 0xffffffff);
        upload(cbShadow_.get(), in.lights.shadowVP, 64);
        ID3D11Buffer* cb = cbShadow_.get();
        c->VSSetConstantBuffers(0, 1, &cb);
        c->VSSetShader(shadow_.vs.get(), nullptr, 0);
        c->PSSetShader(nullptr, nullptr, 0);
        c->IASetInputLayout(shadow_.layout.get());
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        for (const DrawCmd& d : in.cmds)   // only opaque built-in lit geometry casts shadows
            if (d.pass == 0 && d.kind == kLit && d.topo == Topo::Triangles && d.st.depthTest && d.st.depthWrite && !d.overlay)
                c->Draw(d.count, d.first);
        ID3D11Buffer* cur = vb_.get();
        for (const DrawCmd& d : in.cmds) {   // custom draws flagged as casters, each with its own light x model
            if (d.caster < 0 || !in.casters || size_t(d.caster) >= in.casters->size()) continue;
            ID3D11Buffer* want = vb_.get();
            if (d.mesh) {
                if (size_t(d.mesh) > meshes_.size() || !meshes_[size_t(d.mesh - 1)].used || !meshes_[size_t(d.mesh - 1)].buf) continue;
                want = meshes_[size_t(d.mesh - 1)].buf.get();
            }
            if (want != cur) { c->IASetVertexBuffers(0, 1, &want, &stride, &zero); cur = want; }
            upload(cbShadow_.get(), (*in.casters)[size_t(d.caster)].data(), 64);
            c->Draw(d.count, d.first);
        }
    }

    // ---- passes ----
    auto drawPass = [&](int passIndex, UINT W, UINT H) {
        D3D11_VIEWPORT fullVp{0, 0, float(W), float(H), 0, 1};
        D3D11_RECT fullSc{0, 0, LONG(W), LONG(H)};
        c->RSSetViewports(1, &fullVp);
        c->RSSetScissorRects(1, &fullSc);
        const float uiCb[4] = {float(W), float(H), passIndex ? -1.0f : 1.0f, 0};
        upload(cbUi_.get(), uiCb, sizeof uiCb);
        ID3D11Buffer* curVb = vb_.get();
        c->IASetVertexBuffers(0, 1, &curVb, &stride, &zero);
        int lastSeg = -2, lastTex = -1, lastKind = -1, lastShader = -1;
        uint32_t lastUbo = ~0u;
        int lastTopo = -1;
        ID3D11RasterizerState* curRs = nullptr;
        ID3D11DepthStencilState* curDs = nullptr;
        int curBlend = -1;
        bool scissored = false, vpCustom = false;
        int lastSc[4] = {-1, -1, -1, -1}, lastVp[4] = {-1, -1, -1, -1};
        const bool ccw = passIndex == 0;   // render targets flip y, which turns CCW triangles clockwise
        for (const DrawCmd& d : in.cmds) {
            if (d.pass != passIndex) continue;
            if (d.st.scissorOn != scissored || (d.st.scissorOn && std::memcmp(lastSc, d.st.sc, sizeof lastSc))) {
                D3D11_RECT r = fullSc;
                if (d.st.scissorOn) {
                    r.left = std::max(0, d.st.sc[0]); r.top = std::max(0, d.st.sc[1]);
                    r.right = r.left + std::max(0, d.st.sc[2]); r.bottom = r.top + std::max(0, d.st.sc[3]);
                    std::memcpy(lastSc, d.st.sc, sizeof lastSc);
                }
                c->RSSetScissorRects(1, &r);
                scissored = d.st.scissorOn;
            }
            if (d.st.vpOn != vpCustom || (d.st.vpOn && std::memcmp(lastVp, d.st.vp, sizeof lastVp))) {
                D3D11_VIEWPORT v = fullVp;
                if (d.st.vpOn) { v = {float(d.st.vp[0]), float(d.st.vp[1]), float(d.st.vp[2]), float(d.st.vp[3]), 0, 1}; std::memcpy(lastVp, d.st.vp, sizeof lastVp); }
                c->RSSetViewports(1, &v);
                vpCustom = d.st.vpOn;
            }
            ID3D11RasterizerState* rs = raster(d.kind == kCustom && d.st.cullBack, ccw, false);
            if (rs != curRs) { c->RSSetState(rs); curRs = rs; }
            ID3D11DepthStencilState* ds = depthState(d.st.depthTest, d.st.depthWrite);
            if (ds != curDs) { c->OMSetDepthStencilState(ds, 0); curDs = ds; }
            if (int(d.st.blend) != curBlend) { c->OMSetBlendState(blend_[int(d.st.blend)].get(), nullptr, 0xffffffff); curBlend = int(d.st.blend); }
            if (int(d.topo) != lastTopo) {
                c->IASetPrimitiveTopology(d.topo == Topo::Lines ? D3D11_PRIMITIVE_TOPOLOGY_LINELIST : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                lastTopo = int(d.topo);
            }
            if (d.kind == kLit) {
                if (lastKind != kLit) {
                    c->VSSetShader(lit_.vs.get(), nullptr, 0); c->PSSetShader(lit_.ps.get(), nullptr, 0); c->IASetInputLayout(lit_.layout.get());
                    ID3D11Buffer* cbs[2] = {cbSeg_.get(), cbLights_.get()};
                    c->VSSetConstantBuffers(0, 1, cbs); c->PSSetConstantBuffers(0, 2, cbs);
                    ID3D11ShaderResourceView* srv = shadowSrv_.get();
                    c->PSSetShaderResources(0, 1, &srv);
                    ID3D11SamplerState* smp = shadowSampler_.get();
                    c->PSSetSamplers(1, 1, &smp);
                    lastTex = -1; lastShader = -1;
                }
                if (d.segment != lastSeg) { upload(cbSeg_.get(), in.segs[size_t(d.segment)].data(), 80); lastSeg = d.segment; }
            } else if (d.kind == kUi) {
                if (lastKind != kUi) {
                    c->VSSetShader(ui_.vs.get(), nullptr, 0); c->PSSetShader(ui_.ps.get(), nullptr, 0); c->IASetInputLayout(ui_.layout.get());
                    ID3D11Buffer* cb = cbUi_.get();
                    c->VSSetConstantBuffers(0, 1, &cb);
                    lastShader = -1;
                }
            } else {
                if (d.shader < 1 || size_t(d.shader) > shaders_.size() || !shaders_[size_t(d.shader - 1)].vs) continue;
                const Program& p = shaders_[size_t(d.shader - 1)];
                if (d.shader != lastShader) {
                    c->VSSetShader(p.vs.get(), nullptr, 0); c->PSSetShader(p.ps.get(), nullptr, 0); c->IASetInputLayout(p.layout.get());
                    lastShader = d.shader;
                }
                if (lastKind != kCustom) {
                    ID3D11Buffer* cb = cbCustom_.get();
                    c->VSSetConstantBuffers(0, 1, &cb); c->PSSetConstantBuffers(0, 1, &cb);
                    ID3D11ShaderResourceView* ssrv = shadowSrv_.get();   // sun shadow map at t1/s1
                    ID3D11SamplerState* ssmp = shadowSampler_.get();
                    c->PSSetShaderResources(1, 1, &ssrv); c->PSSetSamplers(1, 1, &ssmp);
                    lastSeg = -2; lastTex = -1;
                }
                if (d.uboOffset != lastUbo) { upload(cbCustom_.get(), ubo_.data() + d.uboOffset, std::max<uint32_t>(p.block, 16)); lastUbo = d.uboOffset; }
                if (d.texture != lastTex) {
                    const Texture* t = tex(d.texture);
                    if (!t) t = tex(1);
                    ID3D11ShaderResourceView* srv = t ? t->srv.get() : nullptr;
                    ID3D11SamplerState* smp = t && t->sampler ? t->sampler.get() : defaultSampler_.get();
                    c->PSSetShaderResources(0, 1, &srv); c->PSSetSamplers(0, 1, &smp);
                    lastTex = d.texture;
                }
            }
            lastKind = d.kind;
            ID3D11Buffer* want = vb_.get();
            if (d.mesh) {
                if (size_t(d.mesh) > meshes_.size() || !meshes_[size_t(d.mesh - 1)].used || !meshes_[size_t(d.mesh - 1)].buf) continue;
                want = meshes_[size_t(d.mesh - 1)].buf.get();
            }
            if (want != curVb) { c->IASetVertexBuffers(0, 1, &want, &stride, &zero); curVb = want; }
            c->Draw(d.count, d.first);
        }
    };

    for (size_t pi = 1; pi < in.passes.size(); ++pi) {
        const PassInfo& pass = in.passes[pi];
        if (pass.target < 1 || size_t(pass.target) > targets_.size() || !targets_[size_t(pass.target - 1)].used) continue;
        Target& t = targets_[size_t(pass.target - 1)];
        c->PSSetShaderResources(0, 2, noSrv);
        ID3D11RenderTargetView* rtv = t.rtv.get();
        c->OMSetRenderTargets(1, &rtv, t.dsv.get());
        if (pass.clearSet) c->ClearRenderTargetView(rtv, pass.clear);
        c->ClearDepthStencilView(t.dsv.get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
        drawPass(int(pi), UINT(t.w), UINT(t.h));
    }

    c->PSSetShaderResources(0, 2, noSrv);
    ID3D11RenderTargetView* rtv = samples_ > 1 ? colorMsRtv_.get() : colorRtv_.get();
    c->OMSetRenderTargets(1, &rtv, depthDsv_.get());
    c->ClearRenderTargetView(rtv, in.passes[0].clear);
    c->ClearDepthStencilView(depthDsv_.get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
    drawPass(0, w_, h_);
    c->OMSetRenderTargets(0, nullptr, nullptr);
    if (samples_ > 1) c->ResolveSubresource(color_.get(), 0, colorMs_.get(), 0, kColor);

    Com<ID3D11Texture2D> back;
    if (SUCCEEDED(swap_->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(back.put())))) c->CopyResource(back.get(), color_.get());
    if (in.capture) captured_ = readBack(cap_, capW_, capH_);
    HRESULT hr = swap_->Present(vsync_ ? 1 : 0, 0);
    presented_ = true;
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
        std::fprintf(stderr, "renderer: Direct3D 11 device lost (0x%08lx)\n", dev_->GetDeviceRemovedReason());
}

} // namespace

std::unique_ptr<Backend> makeD3D11Backend() { return std::make_unique<D3D11Backend>(); }

} // namespace foundry::render
