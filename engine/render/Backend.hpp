#pragma once
// The renderer's graphics-API layer. Renderer (Renderer.hpp) batches draws, tracks state and owns resource ids;
// a Backend turns a finished frame into API calls. One backend per API: Vulkan 1.3, Direct3D 12, Direct3D 11 and
// OpenGL 3.3. They all draw the same thing:
//
//   * Vertices of built-in draws go into the backend's per-frame vertex arena; custom-shader uniform blocks into its
//     per-frame uniform arena (each slice aligned to uboAlign()).
//   * Matrices arrive in raylib/OpenGL convention. Built-in shaders convert clip space themselves; for custom shaders
//     the front end converts the `mvp` uniform as clipConvention() asks.
//   * Render-target contents keep OpenGL's orientation (row 0 = bottom), whatever the API, so games that flip render
//     textures for OpenGL look the same everywhere.
#include "platform/Window.hpp"
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace foundry::render {

struct Vertex;
struct PortedShader;

enum class Api : uint8_t { Auto, Vulkan, D3D12, D3D11, OpenGL };
const char* apiName(Api a);           // "Vulkan", "Direct3D 12", ...
const char* apiId(Api a);             // "auto", "vulkan", "d3d12", "d3d11", "opengl"
bool apiFromId(const char* id, Api& out);

enum class Blend : uint8_t { Off, Alpha, Additive, Multiplied };
enum class Topo : uint8_t { Triangles, Lines };
constexpr int kMaxPointLights = 8;

struct DrawState {
    bool depthTest = false, depthWrite = true, cullBack = true, scissorOn = false;   // raylib defaults (depth test is on only inside begin3D)
    Blend blend = Blend::Alpha;
    int sc[4]{0, 0, 0, 0};
    bool vpOn = false;
    int vp[4]{0, 0, 0, 0};
};

enum DrawKind : uint8_t { kLit = 0, kUi = 1, kCustom = 2 };

struct DrawCmd {
    DrawKind kind; Topo topo; DrawState st;
    bool overlay = false;
    int shader = 0, segment = -1, texture = 0, mesh = 0;
    uint8_t pass = 0;                // 0 = window, k > 0 = passes[k], 0xFF = the shadow map only (a caster)
    uint32_t first = 0, count = 0, uboOffset = 0;
    int32_t caster = -1;             // custom draws that cast sun shadows: index into FrameInput::casters
};

struct PassInfo { int target = 0; float clear[4]{0, 0, 0, 1}; bool clearSet = false; };

// 3D segment of a frame: GL-convention view-projection (column-major), camera position, and w = 1 for the window
// pass or -1 for a render-target pass.
using Segment = std::array<float, 20>;

// The built-in lit shader's lights (std140; the HLSL and GLSL versions declare the same layout).
struct LightsBlock {
    float sunDir[4], sunColor[4], ambSky[4], ambGround[4], counts[4];
    float shadowVP[16], shadowParams[4];   // shadowVP: GL convention
    float pts[kMaxPointLights][8];
};

struct FrameInput {
    const std::vector<DrawCmd>& cmds;
    const std::vector<Segment>& segs;
    const std::vector<PassInfo>& passes;
    uint32_t nVerts = 0, uboUsed = 0;
    const LightsBlock& lights;
    bool shadowOn = false;
    bool capture = false;            // read the presented image back (takeCapture)
    // Custom draws that cast sun shadows (DrawCmd::caster): the sun's view-projection times each one's model matrix
    // (GL convention, like LightsBlock::shadowVP), for drawing its vertices into the shadow map.
    const std::vector<std::array<float, 16>>* casters = nullptr;
};

// Custom shaders that take the sun's shadow declare `uniform sampler2DShadow shadowMap;` (the backend binds the shadow
// map to it), `uniform mat4 shadowMatrix;` (world -> the map's texture coordinates and depth, for whichever API runs)
// and `uniform vec4 shadowParams;` (x: 1 when shadows are on, y: one texel in texture coordinates, z: one texel in
// world units, w: how dark the game wants them, 0..1); the front end fills the last two. Look-up: c = (shadowMatrix * vec4(world, 1)).xyz, then
// texture(shadowMap, vec3(c.xy, c.z)), lit where 1.

struct ClipConvention { bool flipY = false, halfZ = false; };

class Backend {
public:
    virtual ~Backend() = default;
    virtual Api api() const = 0;
    // False (with a message on stderr) if the API isn't available; the caller then tries the next one.
    virtual bool init(platform::Window& win) = 0;
    virtual void shutdown() = 0;
    virtual const char* deviceName() const = 0;

    // ---- frames ----
    virtual bool beginFrame() = 0;                        // false: skip this frame (minimized, swap chain lost)
    virtual int width() const = 0;                        // window size of the current frame
    virtual int height() const = 0;
    virtual Vertex* vertexArena() = 0;                    // this frame's vertex storage
    virtual uint32_t vertexCapacity() const = 0;
    virtual uint8_t* uniformArena() = 0;                  // this frame's custom-shader uniform storage
    virtual uint32_t uniformCapacity() const = 0;
    virtual uint32_t uniformAlign() const = 0;
    virtual void endFrame(const FrameInput& in) = 0;      // draws, presents
    virtual bool takeCapture(std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h) = 0;          // after a capture frame
    virtual bool captureLastPresented(std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h) = 0;
    virtual ClipConvention clipConvention(bool renderTarget) const = 0;

    virtual void setVsync(bool on) = 0;
    virtual void setMsaa(bool on) = 0;
    virtual bool msaa() const = 0;

    // ---- resources (ids are chosen by the front end, starting at 1) ----
    virtual bool createShader(int id, const PortedShader& s) = 0;
    virtual void destroyShader(int id) = 0;
    // RGBA8, row 0 first. `mips` levels are allocated and generated from level 0.
    virtual bool createTexture(int id, int w, int h, const void* rgba, int mips) = 0;
    virtual void updateTexture(int id, int x, int y, int w, int h, const void* pixels, int pitchBytes) = 0;
    // filter: raylib TEXTURE_FILTER_* (0 point, 1 bilinear, 2+ trilinear); wrap: TEXTURE_WRAP_*; useMips: sample the chain
    virtual void setSampler(int id, int filter, int wrap, bool useMips) = 0;
    virtual void destroyTexture(int id) = 0;
    // A colour + depth target; its colour is also texture `textureId` (created here, destroyed with the target).
    virtual bool createRenderTarget(int id, int w, int h, int textureId) = 0;
    virtual void destroyRenderTarget(int id) = 0;
    virtual bool createMesh(int id, const Vertex* v, uint32_t n, bool dynamic) = 0;
    virtual void updateMesh(int id, const Vertex* v, uint32_t n) = 0;   // dynamic meshes: the whole new contents
    virtual void destroyMesh(int id) = 0;
};

std::unique_ptr<Backend> makeVulkanBackend();
std::unique_ptr<Backend> makeD3D12Backend();   // null where not built
std::unique_ptr<Backend> makeD3D11Backend();
std::unique_ptr<Backend> makeOpenGLBackend();

} // namespace foundry::render
