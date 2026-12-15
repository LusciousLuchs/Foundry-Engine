// Direct3D 12 backend. Two frames in flight; vertices, custom-shader uniforms and per-frame constants live in
// persistently mapped upload buffers, one set per frame. Every shader uses one root signature:
//   b0 root CBV (segment / screen / light matrix / custom block), b1 root CBV (lights),
//   t0 SRV table, s0 sampler table, s1 static comparison sampler (sun shadow).
// The window pass draws into an offscreen target (4x MSAA when on), resolved, copied to the swap chain and kept for
// screenshots. Textures, static meshes and texture updates are uploaded right away and waited for.
#include "render/Backend.hpp"
#include "render/BuiltinShaders.hpp"
#include "render/Renderer.hpp"
#include "render/d3d/Com.hpp"
#include "render/d3d/ShaderCompiler.hpp"
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <functional>
#include <unordered_map>

namespace foundry::render {
namespace {
using d3d::Com;

constexpr int kFrames = 2;
constexpr UINT kShadowRes = 2048;
constexpr uint32_t kVertBytes = 40u << 20, kUboBytes = 8u << 20, kMaxBlock = 4096, kConstBytes = 2u << 20;
constexpr uint32_t kCbvAlign = 256;
constexpr UINT kSrvSlots = 4096, kRtvSlots = 512, kDsvSlots = 512;
constexpr DXGI_FORMAT kColor = DXGI_FORMAT_R8G8B8A8_UNORM;

// Descriptor slots handed out from one heap.
struct DescHeap {
    Com<ID3D12DescriptorHeap> heap;
    UINT inc = 0, next = 0;
    std::vector<UINT> freeList;
    D3D12_CPU_DESCRIPTOR_HANDLE cpu0{};
    D3D12_GPU_DESCRIPTOR_HANDLE gpu0{};
    bool init(ID3D12Device* dev, D3D12_DESCRIPTOR_HEAP_TYPE type, UINT n, bool visible) {
        D3D12_DESCRIPTOR_HEAP_DESC d{type, n, visible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        if (FAILED(dev->CreateDescriptorHeap(&d, __uuidof(ID3D12DescriptorHeap), heap.putVoid()))) return false;
        inc = dev->GetDescriptorHandleIncrementSize(type);
        cpu0 = heap->GetCPUDescriptorHandleForHeapStart();
        if (visible) gpu0 = heap->GetGPUDescriptorHandleForHeapStart();
        capacity = n;
        return true;
    }
    UINT alloc() {
        if (!freeList.empty()) { UINT s = freeList.back(); freeList.pop_back(); return s; }
        return next < capacity ? next++ : ~0u;
    }
    void release(UINT s) { if (s != ~0u) freeList.push_back(s); }
    D3D12_CPU_DESCRIPTOR_HANDLE cpu(UINT s) const { return {cpu0.ptr + SIZE_T(s) * inc}; }
    D3D12_GPU_DESCRIPTOR_HANDLE gpu(UINT s) const { return {gpu0.ptr + UINT64(s) * inc}; }
    UINT capacity = 0;
};

D3D12_RESOURCE_BARRIER transition(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) {
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = r;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = from; b.Transition.StateAfter = to;
    return b;
}

class D3D12Backend final : public Backend {
public:
    ~D3D12Backend() override { shutdown(); }
    Api api() const override { return Api::D3D12; }
    bool init(platform::Window& win) override;
    void shutdown() override;
    const char* deviceName() const override { return name_.c_str(); }

    bool beginFrame() override;
    int width() const override { return int(w_); }
    int height() const override { return int(h_); }
    Vertex* vertexArena() override { return reinterpret_cast<Vertex*>(fr_[slot_].vertsPtr); }
    uint32_t vertexCapacity() const override { return kVertBytes / sizeof(Vertex); }
    uint8_t* uniformArena() override { return fr_[slot_].uboPtr; }
    uint32_t uniformCapacity() const override { return kUboBytes; }
    uint32_t uniformAlign() const override { return kCbvAlign; }
    void endFrame(const FrameInput& in) override;
    bool takeCapture(std::vector<uint8_t>& px, uint32_t& w, uint32_t& h) override {
        if (!captured_) return false;
        px = std::move(cap_); w = capW_; h = capH_; captured_ = false;
        return true;
    }
    bool captureLastPresented(std::vector<uint8_t>& px, uint32_t& w, uint32_t& h) override;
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
    struct Program { std::vector<uint8_t> vs, ps; bool used = false; };
    struct Texture { Com<ID3D12Resource> res; UINT srv = ~0u; UINT sampler = 0; int mips = 1; bool used = false; };
    struct GpuMesh {
        Com<ID3D12Resource> buf[kFrames];   // static: buf[0] in a default heap; dynamic: one upload copy per frame
        uint8_t* ptr[kFrames]{};
        std::vector<Vertex> cpu;
        uint32_t n = 0;
        bool dynamic = false, used = false, dirty[kFrames]{};
    };
    struct Target { Com<ID3D12Resource> depth; UINT rtv = ~0u, dsv = ~0u; int texture = 0, w = 0, h = 0; bool used = false; };
    struct FrameRes {
        Com<ID3D12CommandAllocator> alloc;
        Com<ID3D12Resource> verts, ubo, consts;
        uint8_t *vertsPtr = nullptr, *uboPtr = nullptr, *constPtr = nullptr;
        UINT64 fence = 0;
        std::vector<Com<ID3D12Resource>> dead;
        std::vector<UINT> deadSrv, deadRtv, deadDsv;
    };

    bool createSceneTargets();
    bool createBackBuffers();
    void releaseBackBuffers();
    void waitIdle();
    void waitFence(UINT64 v);
    void retire(FrameRes& f);
    bool immediate(const std::function<void(ID3D12GraphicsCommandList*)>& rec);
    bool makeBuffer(UINT64 bytes, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state, Com<ID3D12Resource>& out, uint8_t** mapped = nullptr);
    bool makeTexture2D(UINT w, UINT h, UINT16 mips, DXGI_FORMAT fmt, UINT samples, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state, Com<ID3D12Resource>& out, const D3D12_CLEAR_VALUE* clear = nullptr);
    bool uploadTexture(ID3D12Resource* tex, UINT mip0x, UINT mip0y, const std::vector<std::vector<uint8_t>>& levels, const std::vector<std::pair<UINT, UINT>>& sizes, D3D12_RESOURCE_STATES before);
    bool readBack(std::vector<uint8_t>& px, uint32_t& w, uint32_t& h, ID3D12GraphicsCommandList* list);
    void recordCopyToReadback(ID3D12GraphicsCommandList* list);
    ID3D12PipelineState* getPipeline(const DrawCmd& c);
    ID3D12PipelineState* buildPipeline(const DrawCmd& c);
    void deferRelease(Com<ID3D12Resource>& r) { if (r) fr_[slot_].dead.push_back(std::move(r)); }
    Texture* tex(int id) { return id >= 1 && size_t(id) <= textures_.size() && textures_[size_t(id - 1)].used ? &textures_[size_t(id - 1)] : nullptr; }
    template <class T> static T& slot(std::vector<T>& v, int id) { if (size_t(id) > v.size()) v.resize(size_t(id)); return v[size_t(id - 1)]; }

    platform::Window* win_ = nullptr;
    std::string name_ = "Direct3D 12";
    Com<ID3D12Device> dev_;
    Com<ID3D12CommandQueue> queue_;
    Com<IDXGISwapChain3> swap_;
    Com<ID3D12Fence> fence_;
    HANDLE fenceEvent_ = nullptr;
    UINT64 fenceValue_ = 0;
    Com<ID3D12GraphicsCommandList> list_;
    Com<ID3D12CommandAllocator> upAlloc_;
    Com<ID3D12GraphicsCommandList> upList_;
    Com<ID3D12RootSignature> root_;
    DescHeap srvHeap_, samplerHeap_, rtvHeap_, dsvHeap_;
    FrameRes fr_[kFrames];
    int slot_ = 0;
    uint64_t frameCount_ = 0;
    bool inFrame_ = false, vsync_ = true, presented_ = false, captured_ = false;
    UINT w_ = 0, h_ = 0, samples_ = 1;
    Com<ID3D12Resource> back_[2];
    UINT backRtv_[2]{~0u, ~0u};
    Com<ID3D12Resource> color_, colorMs_, depth_;
    UINT colorRtv_ = ~0u, colorMsRtv_ = ~0u, depthDsv_ = ~0u;
    Com<ID3D12Resource> shadow_;
    UINT shadowDsv_ = ~0u, shadowSrv_ = ~0u;
    Com<ID3D12Resource> readback_;
    UINT64 readbackBytes_ = 0;
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT readFoot_{};
    Program lit_, ui_, shadowProg_;
    Com<ID3D12PipelineState> shadowPso_;
    std::unordered_map<uint64_t, Com<ID3D12PipelineState>> pipes_;
    std::vector<Program> shaders_;
    std::vector<Texture> textures_;
    std::vector<GpuMesh> meshes_;
    std::vector<Target> targets_;
    std::vector<uint8_t> cap_;
    uint32_t capW_ = 0, capH_ = 0;
};

// ------------------------------------------------------------------------------------- helpers
bool D3D12Backend::makeBuffer(UINT64 bytes, D3D12_HEAP_TYPE heapType, D3D12_RESOURCE_STATES state, Com<ID3D12Resource>& out, uint8_t** mapped) {
    D3D12_HEAP_PROPERTIES hp{heapType, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 0, 0};
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; rd.Width = std::max<UINT64>(bytes, 1); rd.Height = 1; rd.DepthOrArraySize = 1;
    rd.MipLevels = 1; rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (FAILED(dev_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, state, nullptr, __uuidof(ID3D12Resource), out.putVoid()))) return false;
    if (mapped) {
        D3D12_RANGE none{0, 0};
        void* p = nullptr;
        if (FAILED(out->Map(0, &none, &p))) return false;
        *mapped = static_cast<uint8_t*>(p);
    }
    return true;
}

bool D3D12Backend::makeTexture2D(UINT w, UINT h, UINT16 mips, DXGI_FORMAT fmt, UINT samples, D3D12_RESOURCE_FLAGS flags,
                                 D3D12_RESOURCE_STATES state, Com<ID3D12Resource>& out, const D3D12_CLEAR_VALUE* clear) {
    D3D12_HEAP_PROPERTIES hp{D3D12_HEAP_TYPE_DEFAULT, D3D12_CPU_PAGE_PROPERTY_UNKNOWN, D3D12_MEMORY_POOL_UNKNOWN, 0, 0};
    D3D12_RESOURCE_DESC rd{};
    rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; rd.Width = w; rd.Height = h; rd.DepthOrArraySize = 1;
    rd.MipLevels = mips; rd.Format = fmt; rd.SampleDesc.Count = samples; rd.Flags = flags;
    return SUCCEEDED(dev_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd, state, clear, __uuidof(ID3D12Resource), out.putVoid()));
}

void D3D12Backend::waitFence(UINT64 v) {
    if (fence_->GetCompletedValue() >= v) return;
    fence_->SetEventOnCompletion(v, fenceEvent_);
    WaitForSingleObject(fenceEvent_, INFINITE);
}

void D3D12Backend::waitIdle() {
    if (!queue_ || !fence_) return;
    queue_->Signal(fence_.get(), ++fenceValue_);
    waitFence(fenceValue_);
    for (auto& f : fr_) retire(f);
}

void D3D12Backend::retire(FrameRes& f) {
    f.dead.clear();
    for (UINT s : f.deadSrv) srvHeap_.release(s);
    for (UINT s : f.deadRtv) rtvHeap_.release(s);
    for (UINT s : f.deadDsv) dsvHeap_.release(s);
    f.deadSrv.clear(); f.deadRtv.clear(); f.deadDsv.clear();
}

bool D3D12Backend::immediate(const std::function<void(ID3D12GraphicsCommandList*)>& rec) {
    if (FAILED(upAlloc_->Reset()) || FAILED(upList_->Reset(upAlloc_.get(), nullptr))) return false;
    rec(upList_.get());
    if (FAILED(upList_->Close())) return false;
    ID3D12CommandList* l = upList_.get();
    queue_->ExecuteCommandLists(1, &l);
    queue_->Signal(fence_.get(), ++fenceValue_);
    waitFence(fenceValue_);
    return true;
}

// ------------------------------------------------------------------------------------- init
bool D3D12Backend::init(platform::Window& win) {
    auto fail = [](const char* what) { std::fprintf(stderr, "renderer: Direct3D 12: %s failed\n", what); return false; };
    win_ = &win;
    if (!d3d::compilerAvailable()) { std::fprintf(stderr, "renderer: Direct3D 12: no HLSL compiler (d3dcompiler_47.dll)\n"); return false; }
    HMODULE d3d = LoadLibraryA("d3d12.dll");
    HMODULE dxgi = LoadLibraryA("dxgi.dll");
    if (!d3d || !dxgi) { std::fprintf(stderr, "renderer: Direct3D 12 not installed\n"); return false; }
    auto createDevice = reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(reinterpret_cast<void*>(GetProcAddress(d3d, "D3D12CreateDevice")));
    using SerializeRootFn = HRESULT(WINAPI*)(const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION, ID3DBlob**, ID3DBlob**);
    auto serializeRoot = reinterpret_cast<SerializeRootFn>(reinterpret_cast<void*>(GetProcAddress(d3d, "D3D12SerializeRootSignature")));
    using CreateFactoryFn = HRESULT(WINAPI*)(REFIID, void**);
    auto createFactory = reinterpret_cast<CreateFactoryFn>(reinterpret_cast<void*>(GetProcAddress(dxgi, "CreateDXGIFactory1")));
    if (!createDevice || !serializeRoot || !createFactory) { std::fprintf(stderr, "renderer: Direct3D 12 runtime incomplete\n"); return false; }

    Com<IDXGIFactory4> factory;
    if (FAILED(createFactory(__uuidof(IDXGIFactory4), factory.putVoid()))) { std::fprintf(stderr, "renderer: Direct3D 12 needs DXGI 1.4\n"); return false; }
    Com<IDXGIAdapter1> adapter;
    for (UINT i = 0; factory->EnumAdapters1(i, adapter.put()) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 ad{};
        adapter->GetDesc1(&ad);
        if (ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
        if (SUCCEEDED(createDevice(adapter.get(), D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), dev_.putVoid()))) {
            char buf[256]{};
            WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, buf, sizeof buf - 1, nullptr, nullptr);
            name_ = buf;
            break;
        }
    }
    if (!dev_ && SUCCEEDED(createDevice(nullptr, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), dev_.putVoid()))) name_ = "Direct3D 12 device";
    if (!dev_) { std::fprintf(stderr, "renderer: no Direct3D 12 (feature level 11_0) device\n"); return false; }

    D3D12_COMMAND_QUEUE_DESC qd{D3D12_COMMAND_LIST_TYPE_DIRECT, 0, D3D12_COMMAND_QUEUE_FLAG_NONE, 0};
    if (FAILED(dev_->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), queue_.putVoid()))) return fail("CreateCommandQueue");
    if (FAILED(dev_->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence), fence_.putVoid()))) return fail("CreateFence");
    fenceEvent_ = CreateEventA(nullptr, FALSE, FALSE, nullptr);

    w_ = UINT(std::max(1, win.width())); h_ = UINT(std::max(1, win.height()));
    HWND hwnd = static_cast<HWND>(win.nativeHandle());
    DXGI_SWAP_CHAIN_DESC1 sd{};
    sd.Width = w_; sd.Height = h_; sd.Format = kColor; sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.BufferCount = 2;
    sd.Scaling = DXGI_SCALING_STRETCH; sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    Com<IDXGISwapChain1> sc1;
    if (FAILED(factory->CreateSwapChainForHwnd(queue_.get(), hwnd, &sd, nullptr, nullptr, sc1.put())) ||
        FAILED(sc1->QueryInterface(__uuidof(IDXGISwapChain3), swap_.putVoid()))) {
        std::fprintf(stderr, "renderer: Direct3D 12 swap chain failed\n");
        return false;
    }
    factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

    if (!srvHeap_.init(dev_.get(), D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kSrvSlots, true) ||
        !samplerHeap_.init(dev_.get(), D3D12_DESCRIPTOR_HEAP_TYPE_SAMPLER, 32, true) ||
        !rtvHeap_.init(dev_.get(), D3D12_DESCRIPTOR_HEAP_TYPE_RTV, kRtvSlots, false) ||
        !dsvHeap_.init(dev_.get(), D3D12_DESCRIPTOR_HEAP_TYPE_DSV, kDsvSlots, false)) return fail("descriptor heaps");

    // Every sampler a texture can ask for: 3 filters x 4 wraps x (mips on / off).
    for (int f = 0; f < 3; ++f)
        for (int w = 0; w < 4; ++w)
            for (int m = 0; m < 2; ++m) {
                static const D3D12_TEXTURE_ADDRESS_MODE wraps[4] = {D3D12_TEXTURE_ADDRESS_MODE_WRAP, D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                                                                    D3D12_TEXTURE_ADDRESS_MODE_MIRROR, D3D12_TEXTURE_ADDRESS_MODE_MIRROR_ONCE};
                D3D12_SAMPLER_DESC d{};
                d.Filter = f == 0 ? D3D12_FILTER_MIN_MAG_MIP_POINT : f == 1 ? D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT : D3D12_FILTER_MIN_MAG_MIP_LINEAR;
                d.AddressU = d.AddressV = d.AddressW = wraps[w];
                d.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
                d.MaxLOD = m ? D3D12_FLOAT32_MAX : 0.0f;
                dev_->CreateSampler(&d, samplerHeap_.cpu(samplerHeap_.alloc()));
            }

    // root signature
    D3D12_DESCRIPTOR_RANGE srvRange{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND};
    D3D12_DESCRIPTOR_RANGE smpRange{D3D12_DESCRIPTOR_RANGE_TYPE_SAMPLER, 1, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND};
    D3D12_DESCRIPTOR_RANGE shadowRange{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND};   // t1: sun shadow map for custom shaders
    D3D12_ROOT_PARAMETER params[5]{};
    params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; params[0].Descriptor = {0, 0}; params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
    params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; params[1].Descriptor = {1, 0}; params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; params[2].DescriptorTable = {1, &srvRange}; params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    params[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; params[3].DescriptorTable = {1, &smpRange}; params[3].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    params[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; params[4].DescriptorTable = {1, &shadowRange}; params[4].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC shadowSmp{};
    shadowSmp.Filter = D3D12_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
    shadowSmp.AddressU = shadowSmp.AddressV = shadowSmp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
    shadowSmp.ComparisonFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    shadowSmp.BorderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
    shadowSmp.MaxLOD = 0; shadowSmp.ShaderRegister = 1; shadowSmp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC rsd{5, params, 1, &shadowSmp, D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT};
    Com<ID3DBlob> blob, err;
    if (FAILED(serializeRoot(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, blob.put(), err.put()))) {
        std::fprintf(stderr, "renderer: Direct3D 12 root signature: %s\n", err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
        return false;
    }
    if (FAILED(dev_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), __uuidof(ID3D12RootSignature), root_.putVoid()))) return fail("CreateRootSignature");

    // built-in shaders
    auto prog = [&](Program& p, const char* src, bool ps, const char* name) {
        return d3d::compileHlsl(src, "vs_main", "vs_5_0", name, p.vs) && (!ps || d3d::compileHlsl(src, "ps_main", "ps_5_0", name, p.ps));
    };
    if (!prog(lit_, builtin::kHlslLit, true, "lit") || !prog(ui_, builtin::kHlslUi, true, "ui") || !prog(shadowProg_, builtin::kHlslShadow, false, "shadow"))
        return fail("built-in shaders");

    // per-frame resources
    for (auto& f : fr_) {
        if (FAILED(dev_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), f.alloc.putVoid()))) return fail("CreateCommandAllocator");
        if (!makeBuffer(kVertBytes, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, f.verts, &f.vertsPtr) ||
            !makeBuffer(kUboBytes + kMaxBlock, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, f.ubo, &f.uboPtr) ||
            !makeBuffer(kConstBytes, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, f.consts, &f.constPtr)) return fail("makeBuffer");
    }
    if (FAILED(dev_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, fr_[0].alloc.get(), nullptr, __uuidof(ID3D12GraphicsCommandList), list_.putVoid())))
        return fail("CreateCommandList");
    list_->Close();
    if (FAILED(dev_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, __uuidof(ID3D12CommandAllocator), upAlloc_.putVoid())) ||
        FAILED(dev_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, upAlloc_.get(), nullptr, __uuidof(ID3D12GraphicsCommandList), upList_.putVoid())))
        return fail("CreateCommandList");
    upList_->Close();

    // shadow map
    D3D12_CLEAR_VALUE dc{};
    dc.Format = DXGI_FORMAT_D32_FLOAT; dc.DepthStencil.Depth = 1.0f;
    if (!makeTexture2D(kShadowRes, kShadowRes, 1, DXGI_FORMAT_R32_TYPELESS, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL,
                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, shadow_, &dc)) return fail("makeTexture2D");
    shadowDsv_ = dsvHeap_.alloc();
    D3D12_DEPTH_STENCIL_VIEW_DESC dsv{};
    dsv.Format = DXGI_FORMAT_D32_FLOAT; dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
    dev_->CreateDepthStencilView(shadow_.get(), &dsv, dsvHeap_.cpu(shadowDsv_));
    shadowSrv_ = srvHeap_.alloc();
    D3D12_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = DXGI_FORMAT_R32_FLOAT; sv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    sv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sv.Texture2D.MipLevels = 1;
    dev_->CreateShaderResourceView(shadow_.get(), &sv, srvHeap_.cpu(shadowSrv_));

    // shadow pipeline (depth only)
    D3D12_INPUT_ELEMENT_DESC el{"TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
    pd.pRootSignature = root_.get();
    pd.VS = {shadowProg_.vs.data(), shadowProg_.vs.size()};
    pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pd.SampleMask = 0xffffffff;
    pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID; pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pd.RasterizerState.DepthClipEnable = TRUE; pd.RasterizerState.DepthBias = 2; pd.RasterizerState.SlopeScaledDepthBias = 2.0f;
    pd.DepthStencilState.DepthEnable = TRUE; pd.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ALL;
    pd.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    pd.InputLayout = {&el, 1};
    pd.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets = 0; pd.DSVFormat = DXGI_FORMAT_D32_FLOAT; pd.SampleDesc.Count = 1;
    if (FAILED(dev_->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), shadowPso_.putVoid()))) {
        std::fprintf(stderr, "renderer: Direct3D 12 shadow pipeline failed\n");
        return fail("CreateGraphicsPipelineState");
    }
    return (createBackBuffers() && createSceneTargets()) || fail("swap chain targets");
}

bool D3D12Backend::createBackBuffers() {
    for (UINT i = 0; i < 2; ++i) {
        if (FAILED(swap_->GetBuffer(i, __uuidof(ID3D12Resource), back_[i].putVoid()))) return false;
    }
    return true;
}

void D3D12Backend::releaseBackBuffers() { for (auto& b : back_) b.reset(); }

bool D3D12Backend::createSceneTargets() {
    color_.reset(); colorMs_.reset(); depth_.reset(); readback_.reset();
    if (colorRtv_ == ~0u) { colorRtv_ = rtvHeap_.alloc(); colorMsRtv_ = rtvHeap_.alloc(); depthDsv_ = dsvHeap_.alloc(); }
    D3D12_CLEAR_VALUE cc{};
    cc.Format = kColor;
    if (!makeTexture2D(w_, h_, 1, kColor, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE, color_, &cc)) return false;
    dev_->CreateRenderTargetView(color_.get(), nullptr, rtvHeap_.cpu(colorRtv_));
    if (samples_ > 1) {
        if (!makeTexture2D(w_, h_, 1, kColor, samples_, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_RESOLVE_SOURCE, colorMs_, &cc)) return false;
        dev_->CreateRenderTargetView(colorMs_.get(), nullptr, rtvHeap_.cpu(colorMsRtv_));
    }
    D3D12_CLEAR_VALUE dc{};
    dc.Format = DXGI_FORMAT_D32_FLOAT; dc.DepthStencil.Depth = 1.0f;
    if (!makeTexture2D(w_, h_, 1, DXGI_FORMAT_D32_FLOAT, samples_, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL | D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE,
                       D3D12_RESOURCE_STATE_DEPTH_WRITE, depth_, &dc)) return false;
    dev_->CreateDepthStencilView(depth_.get(), nullptr, dsvHeap_.cpu(depthDsv_));
    // readback buffer for screenshots
    D3D12_RESOURCE_DESC rd = color_->GetDesc();
    UINT rows = 0; UINT64 rowBytes = 0;
    dev_->GetCopyableFootprints(&rd, 0, 1, 0, &readFoot_, &rows, &rowBytes, &readbackBytes_);
    return makeBuffer(readbackBytes_, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, readback_);
}

void D3D12Backend::shutdown() {
    if (!dev_) return;
    waitIdle();
    pipes_.clear(); shadowPso_.reset();
    shaders_.clear(); textures_.clear(); meshes_.clear(); targets_.clear();
    for (auto& f : fr_) {
        if (f.verts) f.verts->Unmap(0, nullptr);
        if (f.ubo) f.ubo->Unmap(0, nullptr);
        if (f.consts) f.consts->Unmap(0, nullptr);
        f = FrameRes{};
    }
    readback_.reset(); color_.reset(); colorMs_.reset(); depth_.reset(); shadow_.reset();
    releaseBackBuffers();
    list_.reset(); upList_.reset(); upAlloc_.reset(); root_.reset();
    srvHeap_ = DescHeap{}; samplerHeap_ = DescHeap{}; rtvHeap_ = DescHeap{}; dsvHeap_ = DescHeap{};
    swap_.reset(); fence_.reset(); queue_.reset(); dev_.reset();
    if (fenceEvent_) { CloseHandle(fenceEvent_); fenceEvent_ = nullptr; }
}

// ------------------------------------------------------------------------------------- pipelines
ID3D12PipelineState* D3D12Backend::getPipeline(const DrawCmd& c) {
    const bool ms = c.pass == 0 && samples_ > 1;
    uint64_t key = uint64_t(c.kind) | uint64_t(c.topo) << 2 | uint64_t(c.st.blend) << 3 | uint64_t(c.st.depthTest) << 5 |
                   uint64_t(c.st.depthWrite) << 6 | uint64_t(c.st.cullBack && c.kind == kCustom) << 7 | uint64_t(c.pass != 0) << 40 |
                   uint64_t(ms) << 41 | uint64_t(uint32_t(c.kind == kCustom ? c.shader : 0)) << 8;
    auto it = pipes_.find(key);
    if (it != pipes_.end()) return it->second.get();
    ID3D12PipelineState* p = buildPipeline(c);
    Com<ID3D12PipelineState> owned;
    *owned.put() = p;
    pipes_[key] = std::move(owned);
    return p;
}

ID3D12PipelineState* D3D12Backend::buildPipeline(const DrawCmd& c) {
    const Program* p = c.kind == kLit ? &lit_ : c.kind == kUi ? &ui_ : nullptr;
    if (c.kind == kCustom) {
        if (c.shader < 1 || size_t(c.shader) > shaders_.size() || !shaders_[size_t(c.shader - 1)].used) return nullptr;
        p = &shaders_[size_t(c.shader - 1)];
    }
    D3D12_INPUT_ELEMENT_DESC el[4] = {
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32G32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 2, DXGI_FORMAT_R32G32B32_FLOAT, 0, 20, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
        {"TEXCOORD", 3, DXGI_FORMAT_R8G8B8A8_UNORM, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0}};
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pd{};
    pd.pRootSignature = root_.get();
    pd.VS = {p->vs.data(), p->vs.size()};
    pd.PS = {p->ps.data(), p->ps.size()};
    auto& bt = pd.BlendState.RenderTarget[0];
    bt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    bt.BlendOp = bt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
    bt.SrcBlend = bt.SrcBlendAlpha = D3D12_BLEND_ONE; bt.DestBlend = bt.DestBlendAlpha = D3D12_BLEND_ZERO;
    bt.LogicOp = D3D12_LOGIC_OP_NOOP;
    switch (c.st.blend) {
        case Blend::Off: break;
        case Blend::Alpha:
            bt.BlendEnable = TRUE; bt.SrcBlend = bt.SrcBlendAlpha = D3D12_BLEND_SRC_ALPHA; bt.DestBlend = bt.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA; break;
        case Blend::Additive:
            bt.BlendEnable = TRUE; bt.SrcBlend = bt.SrcBlendAlpha = D3D12_BLEND_SRC_ALPHA; bt.DestBlend = bt.DestBlendAlpha = D3D12_BLEND_ONE; break;
        case Blend::Multiplied:
            bt.BlendEnable = TRUE; bt.SrcBlend = D3D12_BLEND_DEST_COLOR; bt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            bt.SrcBlendAlpha = D3D12_BLEND_DEST_ALPHA; bt.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA; break;
    }
    pd.SampleMask = 0xffffffff;
    auto& rs = pd.RasterizerState;
    rs.FillMode = D3D12_FILL_MODE_SOLID;
    rs.CullMode = (c.kind == kCustom && c.st.cullBack) ? D3D12_CULL_MODE_BACK : D3D12_CULL_MODE_NONE;
    rs.FrontCounterClockwise = c.pass == 0;   // render targets flip y, turning CCW triangles clockwise
    rs.DepthClipEnable = TRUE;
    rs.MultisampleEnable = c.pass == 0 && samples_ > 1;
    pd.DepthStencilState.DepthEnable = c.st.depthTest;
    pd.DepthStencilState.DepthWriteMask = c.st.depthWrite ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
    pd.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_LESS_EQUAL;
    pd.InputLayout = {el, 4};
    pd.PrimitiveTopologyType = c.topo == Topo::Lines ? D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE : D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pd.NumRenderTargets = 1; pd.RTVFormats[0] = kColor; pd.DSVFormat = DXGI_FORMAT_D32_FLOAT;
    pd.SampleDesc.Count = c.pass == 0 ? samples_ : 1;
    ID3D12PipelineState* pso = nullptr;
    if (FAILED(dev_->CreateGraphicsPipelineState(&pd, __uuidof(ID3D12PipelineState), reinterpret_cast<void**>(&pso)))) {
        std::fprintf(stderr, "renderer: pipeline creation failed\n");
        return nullptr;
    }
    return pso;
}

// ------------------------------------------------------------------------------------- shaders
bool D3D12Backend::createShader(int id, const PortedShader& s) {
    if (s.blockSize > kMaxBlock) { std::fprintf(stderr, "shader %s: uniform block too large\n", s.name); return false; }
    Program& p = slot(shaders_, id);
    p = Program{};
    if (!s.hlslVs || !s.hlslFs) { std::fprintf(stderr, "shader %s: no HLSL version\n", s.name); return false; }
    if (!d3d::compileHlsl(s.hlslVs, "main", "vs_5_0", s.name, p.vs) || !d3d::compileHlsl(s.hlslFs, "main", "ps_5_0", s.name, p.ps)) return false;
    p.used = true;
    return true;
}

void D3D12Backend::destroyShader(int id) {
    if (id >= 1 && size_t(id) <= shaders_.size()) shaders_[size_t(id - 1)] = Program{};   // its pipelines stay until shutdown
}

// ------------------------------------------------------------------------------------- textures
bool D3D12Backend::uploadTexture(ID3D12Resource* t, UINT x, UINT y, const std::vector<std::vector<uint8_t>>& levels,
                                 const std::vector<std::pair<UINT, UINT>>& sizes, D3D12_RESOURCE_STATES before) {
    D3D12_RESOURCE_DESC rd = t->GetDesc();
    const UINT n = UINT(levels.size());
    std::vector<D3D12_PLACED_SUBRESOURCE_FOOTPRINT> fp(n);
    UINT64 total = 0, offset = 0;
    for (UINT i = 0; i < n; ++i) {   // footprints of each region (the whole level, or the updated rectangle)
        D3D12_RESOURCE_DESC sub = rd;
        sub.Width = sizes[i].first; sub.Height = sizes[i].second; sub.MipLevels = 1;
        UINT64 bytes = 0;
        dev_->GetCopyableFootprints(&sub, 0, 1, offset, &fp[i], nullptr, nullptr, &bytes);
        offset = (fp[i].Offset + bytes + D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1) & ~UINT64(D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1);
        total = offset;
    }
    Com<ID3D12Resource> up;
    uint8_t* map = nullptr;
    if (!makeBuffer(total, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, up, &map)) return false;
    for (UINT i = 0; i < n; ++i) {
        const UINT rowBytes = sizes[i].first * 4;
        for (UINT r = 0; r < sizes[i].second; ++r)
            std::memcpy(map + fp[i].Offset + UINT64(r) * fp[i].Footprint.RowPitch, levels[i].data() + size_t(r) * rowBytes, rowBytes);
    }
    up->Unmap(0, nullptr);
    return immediate([&](ID3D12GraphicsCommandList* l) {
        if (before != D3D12_RESOURCE_STATE_COPY_DEST) { auto b = transition(t, before, D3D12_RESOURCE_STATE_COPY_DEST); l->ResourceBarrier(1, &b); }
        for (UINT i = 0; i < n; ++i) {
            D3D12_TEXTURE_COPY_LOCATION dst{t, D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
            dst.SubresourceIndex = i;   // one level per region; a single region may be a sub-rectangle of level 0
            D3D12_TEXTURE_COPY_LOCATION src{up.get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
            src.PlacedFootprint = fp[i];
            l->CopyTextureRegion(&dst, n > 1 ? 0 : x, n > 1 ? 0 : y, 0, &src, nullptr);
        }
        auto b = transition(t, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        l->ResourceBarrier(1, &b);
    });
}

bool D3D12Backend::createTexture(int id, int w, int h, const void* rgba, int mips) {
    Texture t;
    t.mips = mips;
    if (!makeTexture2D(UINT(w), UINT(h), UINT16(mips), kColor, 1, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST, t.res)) return false;
    // level 0 and a box-filtered chain (Direct3D 12 has no mip generation of its own)
    std::vector<std::vector<uint8_t>> levels(static_cast<size_t>(mips));
    std::vector<std::pair<UINT, UINT>> sizes(static_cast<size_t>(mips));
    levels[0].assign(size_t(w) * size_t(h) * 4, 0);
    if (rgba) std::memcpy(levels[0].data(), rgba, levels[0].size());
    sizes[0] = {UINT(w), UINT(h)};
    for (int i = 1; i < mips; ++i) {
        const UINT pw = sizes[size_t(i - 1)].first, ph = sizes[size_t(i - 1)].second;
        const UINT nw = std::max(1u, pw / 2), nh = std::max(1u, ph / 2);
        sizes[size_t(i)] = {nw, nh};
        const auto& src = levels[size_t(i - 1)];
        auto& dst = levels[size_t(i)];
        dst.resize(size_t(nw) * nh * 4);
        for (UINT yy = 0; yy < nh; ++yy)
            for (UINT xx = 0; xx < nw; ++xx)
                for (int ch = 0; ch < 4; ++ch) {
                    UINT x0 = std::min(xx * 2, pw - 1), x1 = std::min(xx * 2 + 1, pw - 1), y0 = std::min(yy * 2, ph - 1), y1 = std::min(yy * 2 + 1, ph - 1);
                    unsigned s = src[(size_t(y0) * pw + x0) * 4 + ch] + src[(size_t(y0) * pw + x1) * 4 + ch] +
                                 src[(size_t(y1) * pw + x0) * 4 + ch] + src[(size_t(y1) * pw + x1) * 4 + ch];
                    dst[(size_t(yy) * nw + xx) * 4 + ch] = uint8_t((s + 2) / 4);
                }
    }
    if (!uploadTexture(t.res.get(), 0, 0, levels, sizes, D3D12_RESOURCE_STATE_COPY_DEST)) return false;
    t.srv = srvHeap_.alloc();
    if (t.srv == ~0u) { std::fprintf(stderr, "renderer: too many textures\n"); return false; }
    dev_->CreateShaderResourceView(t.res.get(), nullptr, srvHeap_.cpu(t.srv));
    t.sampler = 2 * 4 * 2 + 1 * 2 + 0;   // trilinear, clamp, no mips (as a default)
    t.used = true;
    slot(textures_, id) = std::move(t);
    return true;
}

void D3D12Backend::updateTexture(int id, int x, int y, int w, int h, const void* pixels, int pitch) {
    Texture* t = tex(id);
    if (!t) return;
    std::vector<std::vector<uint8_t>> lv(1);
    lv[0].resize(size_t(w) * size_t(h) * 4);
    for (int r = 0; r < h; ++r) std::memcpy(lv[0].data() + size_t(r) * size_t(w) * 4, static_cast<const uint8_t*>(pixels) + size_t(r) * size_t(pitch), size_t(w) * 4);
    std::vector<std::pair<UINT, UINT>> sz{{UINT(w), UINT(h)}};
    uploadTexture(t->res.get(), UINT(x), UINT(y), lv, sz, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
}

void D3D12Backend::setSampler(int id, int filter, int wrap, bool useMips) {
    if (Texture* t = tex(id)) t->sampler = UINT(std::min(filter, 2) * 8 + (wrap & 3) * 2 + (useMips ? 1 : 0));
}

void D3D12Backend::destroyTexture(int id) {
    Texture* t = tex(id);
    if (!t) return;
    deferRelease(t->res);
    fr_[slot_].deadSrv.push_back(t->srv);
    *t = Texture{};
}

// ------------------------------------------------------------------------------------- render targets
bool D3D12Backend::createRenderTarget(int id, int w, int h, int textureId) {
    Target t;
    t.w = w; t.h = h; t.texture = textureId;
    Texture tx;
    D3D12_CLEAR_VALUE cc{};
    cc.Format = kColor;
    if (!makeTexture2D(UINT(w), UINT(h), 1, kColor, 1, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, D3D12_RESOURCE_STATE_RENDER_TARGET, tx.res, &cc)) return false;
    D3D12_CLEAR_VALUE dc{};
    dc.Format = DXGI_FORMAT_D32_FLOAT; dc.DepthStencil.Depth = 1.0f;
    if (!makeTexture2D(UINT(w), UINT(h), 1, DXGI_FORMAT_D32_FLOAT, 1, D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL | D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE,
                       D3D12_RESOURCE_STATE_DEPTH_WRITE, t.depth, &dc)) return false;
    t.rtv = rtvHeap_.alloc(); t.dsv = dsvHeap_.alloc(); tx.srv = srvHeap_.alloc();
    if (t.rtv == ~0u || t.dsv == ~0u || tx.srv == ~0u) { std::fprintf(stderr, "renderer: too many render targets\n"); return false; }
    dev_->CreateRenderTargetView(tx.res.get(), nullptr, rtvHeap_.cpu(t.rtv));
    dev_->CreateDepthStencilView(t.depth.get(), nullptr, dsvHeap_.cpu(t.dsv));
    dev_->CreateShaderResourceView(tx.res.get(), nullptr, srvHeap_.cpu(tx.srv));
    ID3D12Resource* r = tx.res.get();
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_.cpu(t.rtv);
    immediate([&](ID3D12GraphicsCommandList* l) {   // start defined: transparent black, readable
        const float z[4] = {0, 0, 0, 0};
        l->ClearRenderTargetView(rtv, z, 0, nullptr);
        auto b = transition(r, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        l->ResourceBarrier(1, &b);
    });
    tx.sampler = 2 * 4 * 2 + 1 * 2;
    tx.used = true;
    slot(textures_, textureId) = std::move(tx);
    t.used = true;
    slot(targets_, id) = std::move(t);
    return true;
}

void D3D12Backend::destroyRenderTarget(int id) {
    if (id < 1 || size_t(id) > targets_.size() || !targets_[size_t(id - 1)].used) return;
    Target& t = targets_[size_t(id - 1)];
    destroyTexture(t.texture);
    deferRelease(t.depth);
    fr_[slot_].deadRtv.push_back(t.rtv);
    fr_[slot_].deadDsv.push_back(t.dsv);
    t = Target{};
}

// ------------------------------------------------------------------------------------- meshes
bool D3D12Backend::createMesh(int id, const Vertex* v, uint32_t n, bool dynamic) {
    GpuMesh m;
    m.dynamic = dynamic; m.n = n; m.used = true;
    const UINT64 bytes = UINT64(std::max(n, 1u)) * sizeof(Vertex);
    if (dynamic) {
        m.cpu.assign(v, v + n);
        for (int i = 0; i < kFrames; ++i) {
            if (!makeBuffer(bytes, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, m.buf[i], &m.ptr[i])) return false;
            std::memcpy(m.ptr[i], v, size_t(n) * sizeof(Vertex));
        }
    } else {
        Com<ID3D12Resource> up;
        uint8_t* map = nullptr;
        if (!makeBuffer(bytes, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, up, &map) ||
            !makeBuffer(bytes, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COPY_DEST, m.buf[0])) return false;
        std::memcpy(map, v, size_t(n) * sizeof(Vertex));
        up->Unmap(0, nullptr);
        ID3D12Resource* dst = m.buf[0].get();
        if (!immediate([&](ID3D12GraphicsCommandList* l) {
                l->CopyBufferRegion(dst, 0, up.get(), 0, bytes);
                auto b = transition(dst, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER);
                l->ResourceBarrier(1, &b);
            })) return false;
    }
    slot(meshes_, id) = std::move(m);
    return true;
}

void D3D12Backend::updateMesh(int id, const Vertex* v, uint32_t n) {
    if (id < 1 || size_t(id) > meshes_.size() || !meshes_[size_t(id - 1)].used) return;
    GpuMesh& m = meshes_[size_t(id - 1)];
    if (!m.dynamic) return;
    m.cpu.assign(v, v + std::min(n, m.n));
    // This frame's copy is refreshed now (its previous use has retired); the other when its frame comes.
    std::memcpy(m.ptr[slot_], m.cpu.data(), m.cpu.size() * sizeof(Vertex));
    for (int i = 0; i < kFrames; ++i) m.dirty[i] = i != slot_;
}

void D3D12Backend::destroyMesh(int id) {
    if (id < 1 || size_t(id) > meshes_.size() || !meshes_[size_t(id - 1)].used) return;
    GpuMesh& m = meshes_[size_t(id - 1)];
    for (auto& b : m.buf) deferRelease(b);
    m = GpuMesh{};
}

// ------------------------------------------------------------------------------------- frames
bool D3D12Backend::beginFrame() {
    if (win_->minimized()) return false;
    if (win_->consumeResized() || UINT(win_->width()) != w_ || UINT(win_->height()) != h_) {
        waitIdle();
        w_ = UINT(win_->width()); h_ = UINT(win_->height());
        releaseBackBuffers();
        if (FAILED(swap_->ResizeBuffers(2, w_, h_, kColor, 0)) || !createBackBuffers() || !createSceneTargets()) return false;
        presented_ = false;
    }
    slot_ = int(frameCount_ % kFrames);
    FrameRes& f = fr_[slot_];
    waitFence(f.fence);
    retire(f);
    for (auto& m : meshes_)   // dynamic meshes changed while this frame's copies were in use
        if (m.used && m.dynamic && m.dirty[slot_]) { std::memcpy(m.ptr[slot_], m.cpu.data(), m.cpu.size() * sizeof(Vertex)); m.dirty[slot_] = false; }
    inFrame_ = true;
    return true;
}

void D3D12Backend::setMsaa(bool on) {
    UINT want = 1;
    if (on) {
        D3D12_FEATURE_DATA_MULTISAMPLE_QUALITY_LEVELS q{kColor, 4, D3D12_MULTISAMPLE_QUALITY_LEVELS_FLAG_NONE, 0};
        if (SUCCEEDED(dev_->CheckFeatureSupport(D3D12_FEATURE_MULTISAMPLE_QUALITY_LEVELS, &q, sizeof q)) && q.NumQualityLevels > 0) want = 4;
    }
    if (want == samples_) return;
    waitIdle();
    samples_ = want;
    pipes_.clear();
    createSceneTargets();
}

void D3D12Backend::recordCopyToReadback(ID3D12GraphicsCommandList* l) {
    D3D12_TEXTURE_COPY_LOCATION dst{readback_.get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, {}};
    dst.PlacedFootprint = readFoot_;
    D3D12_TEXTURE_COPY_LOCATION src{color_.get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, {}};
    src.SubresourceIndex = 0;
    l->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);   // colour is in COPY_SOURCE between frames
}

bool D3D12Backend::readBack(std::vector<uint8_t>& px, uint32_t& w, uint32_t& h, ID3D12GraphicsCommandList*) {
    void* p = nullptr;
    D3D12_RANGE r{0, SIZE_T(readbackBytes_)};
    if (FAILED(readback_->Map(0, &r, &p))) return false;
    w = w_; h = h_;
    px.resize(size_t(w) * h * 4);
    for (uint32_t y = 0; y < h; ++y)
        std::memcpy(px.data() + size_t(y) * w * 4, static_cast<const uint8_t*>(p) + readFoot_.Offset + size_t(y) * readFoot_.Footprint.RowPitch, size_t(w) * 4);
    D3D12_RANGE none{0, 0};
    readback_->Unmap(0, &none);
    for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
    return true;
}

bool D3D12Backend::captureLastPresented(std::vector<uint8_t>& px, uint32_t& w, uint32_t& h) {
    if (!presented_) return false;
    waitIdle();
    if (!immediate([&](ID3D12GraphicsCommandList* l) { recordCopyToReadback(l); })) return false;
    return readBack(px, w, h, nullptr);
}

void D3D12Backend::endFrame(const FrameInput& in) {
    inFrame_ = false;
    FrameRes& F = fr_[slot_];
    ID3D12GraphicsCommandList* l = list_.get();
    if (FAILED(F.alloc->Reset()) || FAILED(l->Reset(F.alloc.get(), nullptr))) return;
    ID3D12DescriptorHeap* heaps[2] = {srvHeap_.heap.get(), samplerHeap_.heap.get()};
    l->SetDescriptorHeaps(2, heaps);
    l->SetGraphicsRootSignature(root_.get());

    // per-frame constants: lights, shadow matrix, then one 256-byte slot per segment and per pass (2D screen size)
    const D3D12_GPU_VIRTUAL_ADDRESS cbase = F.consts->GetGPUVirtualAddress();
    uint32_t cused = 0;
    auto putConst = [&](const void* data, uint32_t bytes) -> D3D12_GPU_VIRTUAL_ADDRESS {
        if (cused + kCbvAlign > kConstBytes) return cbase;   // out of room: reuse the first slot
        std::memcpy(F.constPtr + cused, data, bytes);
        D3D12_GPU_VIRTUAL_ADDRESS a = cbase + cused;
        cused += (bytes + kCbvAlign - 1) / kCbvAlign * kCbvAlign;
        return a;
    };
    const D3D12_GPU_VIRTUAL_ADDRESS lightsCb = putConst(&in.lights, sizeof(LightsBlock));
    const D3D12_GPU_VIRTUAL_ADDRESS shadowCb = putConst(in.lights.shadowVP, 64);
    std::vector<D3D12_GPU_VIRTUAL_ADDRESS> segCb(in.segs.size());
    for (size_t i = 0; i < in.segs.size(); ++i) segCb[i] = putConst(in.segs[i].data(), 80);

    D3D12_VERTEX_BUFFER_VIEW arenaView{F.verts->GetGPUVirtualAddress(), std::max<UINT>(in.nVerts, 1) * UINT(sizeof(Vertex)), UINT(sizeof(Vertex))};
    const D3D12_GPU_VIRTUAL_ADDRESS uboBase = F.ubo->GetGPUVirtualAddress();

    // ---- sun shadow map ----
    {
        auto b = transition(shadow_.get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
        l->ResourceBarrier(1, &b);
        D3D12_CPU_DESCRIPTOR_HANDLE dsv = dsvHeap_.cpu(shadowDsv_);
        l->OMSetRenderTargets(0, nullptr, FALSE, &dsv);
        l->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        if (in.shadowOn && (in.nVerts || (in.casters && !in.casters->empty()))) {
            D3D12_VIEWPORT vp{0, 0, float(kShadowRes), float(kShadowRes), 0, 1};
            D3D12_RECT sc{0, 0, LONG(kShadowRes), LONG(kShadowRes)};
            l->RSSetViewports(1, &vp);
            l->RSSetScissorRects(1, &sc);
            l->SetPipelineState(shadowPso_.get());
            l->SetGraphicsRootConstantBufferView(0, shadowCb);
            l->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            l->IASetVertexBuffers(0, 1, &arenaView);
            for (const DrawCmd& d : in.cmds)   // only opaque built-in lit geometry casts shadows
                if (d.pass == 0 && d.kind == kLit && d.topo == Topo::Triangles && d.st.depthTest && d.st.depthWrite && !d.overlay)
                    l->DrawInstanced(d.count, 1, d.first, 0);
            D3D12_GPU_VIRTUAL_ADDRESS cur = arenaView.BufferLocation;
            for (const DrawCmd& d : in.cmds) {   // custom draws flagged as casters, each with its own light x model
                if (d.caster < 0 || !in.casters || size_t(d.caster) >= in.casters->size()) continue;
                D3D12_VERTEX_BUFFER_VIEW view = arenaView;
                if (d.mesh) {
                    if (size_t(d.mesh) > meshes_.size() || !meshes_[size_t(d.mesh - 1)].used) continue;
                    const GpuMesh& gm = meshes_[size_t(d.mesh - 1)];
                    ID3D12Resource* mb = gm.dynamic ? gm.buf[slot_].get() : gm.buf[0].get();
                    view = {mb->GetGPUVirtualAddress(), std::max(gm.n, 1u) * UINT(sizeof(Vertex)), UINT(sizeof(Vertex))};
                }
                if (view.BufferLocation != cur) { l->IASetVertexBuffers(0, 1, &view); cur = view.BufferLocation; }
                l->SetGraphicsRootConstantBufferView(0, putConst((*in.casters)[size_t(d.caster)].data(), 64));
                l->DrawInstanced(d.count, 1, d.first, 0);
            }
        }
        b = transition(shadow_.get(), D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        l->ResourceBarrier(1, &b);
    }
    l->SetGraphicsRootDescriptorTable(4, srvHeap_.gpu(shadowSrv_));   // custom shaders read the shadow map at t1

    // ---- passes ----
    auto drawPass = [&](int passIndex, UINT W, UINT H) {
        D3D12_VIEWPORT fullVp{0, 0, float(W), float(H), 0, 1};
        D3D12_RECT fullSc{0, 0, LONG(W), LONG(H)};
        l->RSSetViewports(1, &fullVp);
        l->RSSetScissorRects(1, &fullSc);
        const float uiConsts[4] = {float(W), float(H), passIndex ? -1.0f : 1.0f, 0};
        const D3D12_GPU_VIRTUAL_ADDRESS uiCb = putConst(uiConsts, sizeof uiConsts);
        l->IASetVertexBuffers(0, 1, &arenaView);
        D3D12_GPU_VIRTUAL_ADDRESS curVb = arenaView.BufferLocation;
        ID3D12PipelineState* bound = nullptr;
        int lastSeg = -2, lastTex = -1, lastKind = -1, lastTopo = -1;
        UINT lastSampler = ~0u;
        uint32_t lastUbo = ~0u;
        bool scissored = false, vpCustom = false;
        int lastSc[4] = {-1, -1, -1, -1}, lastVp[4] = {-1, -1, -1, -1};
        for (const DrawCmd& d : in.cmds) {
            if (d.pass != passIndex) continue;
            if (d.st.scissorOn != scissored || (d.st.scissorOn && std::memcmp(lastSc, d.st.sc, sizeof lastSc))) {
                D3D12_RECT r = fullSc;
                if (d.st.scissorOn) {
                    r.left = std::max(0, d.st.sc[0]); r.top = std::max(0, d.st.sc[1]);
                    r.right = r.left + std::max(0, d.st.sc[2]); r.bottom = r.top + std::max(0, d.st.sc[3]);
                    std::memcpy(lastSc, d.st.sc, sizeof lastSc);
                }
                l->RSSetScissorRects(1, &r);
                scissored = d.st.scissorOn;
            }
            if (d.st.vpOn != vpCustom || (d.st.vpOn && std::memcmp(lastVp, d.st.vp, sizeof lastVp))) {
                D3D12_VIEWPORT v = fullVp;
                if (d.st.vpOn) { v = {float(d.st.vp[0]), float(d.st.vp[1]), float(d.st.vp[2]), float(d.st.vp[3]), 0, 1}; std::memcpy(lastVp, d.st.vp, sizeof lastVp); }
                l->RSSetViewports(1, &v);
                vpCustom = d.st.vpOn;
            }
            ID3D12PipelineState* p = getPipeline(d);
            if (!p) continue;
            if (p != bound) { l->SetPipelineState(p); bound = p; }
            if (int(d.topo) != lastTopo) {
                l->IASetPrimitiveTopology(d.topo == Topo::Lines ? D3D_PRIMITIVE_TOPOLOGY_LINELIST : D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                lastTopo = int(d.topo);
            }
            if (d.kind == kLit) {
                if (lastKind != kLit) {
                    l->SetGraphicsRootConstantBufferView(1, lightsCb);
                    l->SetGraphicsRootDescriptorTable(2, srvHeap_.gpu(shadowSrv_));
                    lastSeg = -2; lastTex = -1;
                }
                if (d.segment != lastSeg) { l->SetGraphicsRootConstantBufferView(0, segCb[size_t(d.segment)]); lastSeg = d.segment; }
            } else if (d.kind == kUi) {
                if (lastKind != kUi) l->SetGraphicsRootConstantBufferView(0, uiCb);
                lastSeg = -2;
            } else {
                if (lastKind != kCustom) { lastUbo = ~0u; lastTex = -1; }
                if (d.uboOffset != lastUbo) { l->SetGraphicsRootConstantBufferView(0, uboBase + d.uboOffset); lastUbo = d.uboOffset; }
                lastSeg = -2;
                if (d.texture != lastTex) {
                    const Texture* t = tex(d.texture);
                    if (!t) t = tex(1);
                    if (!t) continue;
                    l->SetGraphicsRootDescriptorTable(2, srvHeap_.gpu(t->srv));
                    if (t->sampler != lastSampler) { l->SetGraphicsRootDescriptorTable(3, samplerHeap_.gpu(t->sampler)); lastSampler = t->sampler; }
                    lastTex = d.texture;
                }
            }
            lastKind = d.kind;
            D3D12_VERTEX_BUFFER_VIEW view = arenaView;
            if (d.mesh) {
                if (size_t(d.mesh) > meshes_.size() || !meshes_[size_t(d.mesh - 1)].used) continue;
                const GpuMesh& gm = meshes_[size_t(d.mesh - 1)];
                ID3D12Resource* b = gm.dynamic ? gm.buf[slot_].get() : gm.buf[0].get();
                view = {b->GetGPUVirtualAddress(), std::max(gm.n, 1u) * UINT(sizeof(Vertex)), UINT(sizeof(Vertex))};
            }
            if (view.BufferLocation != curVb) { l->IASetVertexBuffers(0, 1, &view); curVb = view.BufferLocation; }
            l->DrawInstanced(d.count, 1, d.first, 0);
        }
    };

    for (size_t pi = 1; pi < in.passes.size(); ++pi) {
        const PassInfo& pass = in.passes[pi];
        if (pass.target < 1 || size_t(pass.target) > targets_.size() || !targets_[size_t(pass.target - 1)].used) continue;
        Target& t = targets_[size_t(pass.target - 1)];
        Texture* tx = tex(t.texture);
        if (!tx) continue;
        auto b = transition(tx->res.get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        l->ResourceBarrier(1, &b);
        D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_.cpu(t.rtv), dsv = dsvHeap_.cpu(t.dsv);
        l->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
        if (pass.clearSet) l->ClearRenderTargetView(rtv, pass.clear, 0, nullptr);
        l->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        drawPass(int(pi), UINT(t.w), UINT(t.h));
        b = transition(tx->res.get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        l->ResourceBarrier(1, &b);
    }

    // window pass
    const bool ms = samples_ > 1;
    ID3D12Resource* target = ms ? colorMs_.get() : color_.get();
    {
        auto b = transition(target, ms ? D3D12_RESOURCE_STATE_RESOLVE_SOURCE : D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        l->ResourceBarrier(1, &b);
    }
    D3D12_CPU_DESCRIPTOR_HANDLE rtv = rtvHeap_.cpu(ms ? colorMsRtv_ : colorRtv_), dsv = dsvHeap_.cpu(depthDsv_);
    l->OMSetRenderTargets(1, &rtv, FALSE, &dsv);
    l->ClearRenderTargetView(rtv, in.passes[0].clear, 0, nullptr);
    l->ClearDepthStencilView(dsv, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
    drawPass(0, w_, h_);
    if (ms) {
        D3D12_RESOURCE_BARRIER b[2] = {transition(colorMs_.get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_RESOLVE_SOURCE),
                                       transition(color_.get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RESOLVE_DEST)};
        l->ResourceBarrier(2, b);
        l->ResolveSubresource(color_.get(), 0, colorMs_.get(), 0, kColor);
        auto c = transition(color_.get(), D3D12_RESOURCE_STATE_RESOLVE_DEST, D3D12_RESOURCE_STATE_COPY_SOURCE);
        l->ResourceBarrier(1, &c);
    } else {
        auto c = transition(color_.get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
        l->ResourceBarrier(1, &c);
    }
    ID3D12Resource* back = back_[swap_->GetCurrentBackBufferIndex()].get();
    {
        auto b = transition(back, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST);
        l->ResourceBarrier(1, &b);
        l->CopyResource(back, color_.get());
        b = transition(back, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PRESENT);
        l->ResourceBarrier(1, &b);
    }
    if (in.capture) recordCopyToReadback(l);
    if (FAILED(l->Close())) { std::fprintf(stderr, "renderer: Direct3D 12 command list failed\n"); return; }
    ID3D12CommandList* lists[1] = {l};
    queue_->ExecuteCommandLists(1, lists);
    HRESULT hr = swap_->Present(vsync_ ? 1 : 0, 0);
    queue_->Signal(fence_.get(), ++fenceValue_);
    F.fence = fenceValue_;
    ++frameCount_;
    presented_ = true;
    if (in.capture) { waitFence(F.fence); captured_ = readBack(cap_, capW_, capH_, nullptr); }
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
        std::fprintf(stderr, "renderer: Direct3D 12 device lost (0x%08lx)\n", dev_->GetDeviceRemovedReason());
}

} // namespace

std::unique_ptr<Backend> makeD3D12Backend() { return std::make_unique<D3D12Backend>(); }

} // namespace foundry::render
