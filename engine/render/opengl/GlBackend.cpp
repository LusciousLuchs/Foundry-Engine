// OpenGL 3.3 core backend (WGL). The window pass draws into an offscreen framebuffer (multisampled when MSAA is on),
// which is resolved into a plain one, blitted to the window and kept for screenshots. Ported shaders run their
// original GLSL 330; their uniform block is set with glUniform* from the same CPU-side std140 layout the other
// backends upload whole.
#include "render/Backend.hpp"
#include "render/BuiltinShaders.hpp"
#include "render/Renderer.hpp"
#include <windows.h>
#include <GL/glcorearb.h>
#include <GL/wglext.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace foundry::render {
namespace {

#define FOUNDRY_GL_FUNCS(X)                                                                                            \
    X(PFNGLGETSTRINGPROC, glGetString) X(PFNGLGETINTEGERVPROC, glGetIntegerv) X(PFNGLENABLEPROC, glEnable)             \
    X(PFNGLDISABLEPROC, glDisable) X(PFNGLVIEWPORTPROC, glViewport) X(PFNGLSCISSORPROC, glScissor)                     \
    X(PFNGLCLEARCOLORPROC, glClearColor) X(PFNGLCLEARDEPTHPROC, glClearDepth) X(PFNGLCLEARPROC, glClear)               \
    X(PFNGLDEPTHMASKPROC, glDepthMask) X(PFNGLDEPTHFUNCPROC, glDepthFunc) X(PFNGLCULLFACEPROC, glCullFace)             \
    X(PFNGLFRONTFACEPROC, glFrontFace) X(PFNGLBLENDFUNCSEPARATEPROC, glBlendFuncSeparate)                              \
    X(PFNGLBLENDEQUATIONPROC, glBlendEquation) X(PFNGLPOLYGONOFFSETPROC, glPolygonOffset)                              \
    X(PFNGLCOLORMASKPROC, glColorMask) X(PFNGLDRAWARRAYSPROC, glDrawArrays) X(PFNGLREADPIXELSPROC, glReadPixels)       \
    X(PFNGLPIXELSTOREIPROC, glPixelStorei) X(PFNGLGENTEXTURESPROC, glGenTextures)                                      \
    X(PFNGLDELETETEXTURESPROC, glDeleteTextures) X(PFNGLBINDTEXTUREPROC, glBindTexture)                                \
    X(PFNGLTEXIMAGE2DPROC, glTexImage2D) X(PFNGLTEXSUBIMAGE2DPROC, glTexSubImage2D)                                    \
    X(PFNGLTEXPARAMETERIPROC, glTexParameteri) X(PFNGLTEXPARAMETERFPROC, glTexParameterf)                              \
    X(PFNGLTEXPARAMETERFVPROC, glTexParameterfv) X(PFNGLACTIVETEXTUREPROC, glActiveTexture)                            \
    X(PFNGLGENERATEMIPMAPPROC, glGenerateMipmap) X(PFNGLGENBUFFERSPROC, glGenBuffers)                                  \
    X(PFNGLDELETEBUFFERSPROC, glDeleteBuffers) X(PFNGLBINDBUFFERPROC, glBindBuffer) X(PFNGLBUFFERDATAPROC, glBufferData) \
    X(PFNGLBUFFERSUBDATAPROC, glBufferSubData) X(PFNGLBINDBUFFERBASEPROC, glBindBufferBase)                            \
    X(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays) X(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray)                      \
    X(PFNGLDELETEVERTEXARRAYSPROC, glDeleteVertexArrays) X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray) \
    X(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer) X(PFNGLCREATESHADERPROC, glCreateShader)                    \
    X(PFNGLSHADERSOURCEPROC, glShaderSource) X(PFNGLCOMPILESHADERPROC, glCompileShader)                                \
    X(PFNGLGETSHADERIVPROC, glGetShaderiv) X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog)                            \
    X(PFNGLDELETESHADERPROC, glDeleteShader) X(PFNGLCREATEPROGRAMPROC, glCreateProgram)                                \
    X(PFNGLATTACHSHADERPROC, glAttachShader) X(PFNGLBINDATTRIBLOCATIONPROC, glBindAttribLocation)                      \
    X(PFNGLLINKPROGRAMPROC, glLinkProgram) X(PFNGLGETPROGRAMIVPROC, glGetProgramiv)                                    \
    X(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog) X(PFNGLDELETEPROGRAMPROC, glDeleteProgram)                      \
    X(PFNGLUSEPROGRAMPROC, glUseProgram) X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation)                          \
    X(PFNGLGETUNIFORMBLOCKINDEXPROC, glGetUniformBlockIndex) X(PFNGLUNIFORMBLOCKBINDINGPROC, glUniformBlockBinding)    \
    X(PFNGLUNIFORM1IPROC, glUniform1i) X(PFNGLUNIFORM1FVPROC, glUniform1fv) X(PFNGLUNIFORM2FVPROC, glUniform2fv)       \
    X(PFNGLUNIFORM3FVPROC, glUniform3fv) X(PFNGLUNIFORM4FVPROC, glUniform4fv) X(PFNGLUNIFORM1IVPROC, glUniform1iv)     \
    X(PFNGLUNIFORM2IVPROC, glUniform2iv) X(PFNGLUNIFORM3IVPROC, glUniform3iv) X(PFNGLUNIFORM4IVPROC, glUniform4iv)     \
    X(PFNGLUNIFORMMATRIX4FVPROC, glUniformMatrix4fv) X(PFNGLGENFRAMEBUFFERSPROC, glGenFramebuffers)                    \
    X(PFNGLDELETEFRAMEBUFFERSPROC, glDeleteFramebuffers) X(PFNGLBINDFRAMEBUFFERPROC, glBindFramebuffer)                \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, glFramebufferTexture2D) X(PFNGLFRAMEBUFFERRENDERBUFFERPROC, glFramebufferRenderbuffer) \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, glCheckFramebufferStatus) X(PFNGLGENRENDERBUFFERSPROC, glGenRenderbuffers)      \
    X(PFNGLDELETERENDERBUFFERSPROC, glDeleteRenderbuffers) X(PFNGLBINDRENDERBUFFERPROC, glBindRenderbuffer)            \
    X(PFNGLRENDERBUFFERSTORAGEPROC, glRenderbufferStorage)                                                             \
    X(PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC, glRenderbufferStorageMultisample)                                       \
    X(PFNGLBLITFRAMEBUFFERPROC, glBlitFramebuffer) X(PFNGLDRAWBUFFERPROC, glDrawBuffer)                                \
    X(PFNGLREADBUFFERPROC, glReadBuffer) X(PFNGLFINISHPROC, glFinish)

#define X(type, name) type name = nullptr;
FOUNDRY_GL_FUNCS(X)
#undef X

using WglCreateContext = HGLRC(WINAPI*)(HDC);
using WglDeleteContext = BOOL(WINAPI*)(HGLRC);
using WglMakeCurrent = BOOL(WINAPI*)(HDC, HGLRC);
using WglGetProcAddress = PROC(WINAPI*)(LPCSTR);
WglCreateContext pwglCreateContext = nullptr;
WglDeleteContext pwglDeleteContext = nullptr;
WglMakeCurrent pwglMakeCurrent = nullptr;
WglGetProcAddress pwglGetProcAddress = nullptr;
HMODULE glLib = nullptr;

void* glProc(const char* name) {
    void* p = reinterpret_cast<void*>(pwglGetProcAddress(name));
    const auto v = reinterpret_cast<intptr_t>(p);
    if (v == 0 || v == 1 || v == 2 || v == 3 || v == -1) p = reinterpret_cast<void*>(GetProcAddress(glLib, name));   // GL 1.1 entry points
    return p;
}

constexpr GLsizei kShadowRes = 2048;
constexpr GLint kShadowUnit = 7;   // custom shaders read the shadow map here (built-in lit: unit 1)
constexpr uint32_t kVertBytes = 40u << 20, kUboBytes = 8u << 20, kMaxBlock = 4096;

struct Fbo { GLuint fbo = 0, color = 0, depth = 0; bool colorIsTexture = false; };

class GlBackend final : public Backend {
public:
    ~GlBackend() override { shutdown(); }
    Api api() const override { return Api::OpenGL; }
    bool init(platform::Window& win) override;
    void shutdown() override;
    const char* deviceName() const override { return name_.c_str(); }

    bool beginFrame() override;
    int width() const override { return w_; }
    int height() const override { return h_; }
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
    ClipConvention clipConvention(bool) const override { return {false, false}; }   // matrices are already OpenGL's
    void setVsync(bool on) override { if (swapInterval_) swapInterval_(on ? 1 : 0); }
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
    struct Uniform { GLint loc[64]; uint8_t type; uint16_t count; uint32_t offset, bytes; };
    struct Program {
        GLuint prog = 0;
        uint32_t block = 0;
        std::vector<Uniform> uniforms;
        std::vector<uint8_t> last;   // block contents last set, to skip unchanged uniforms
        bool used = false;
    };
    struct Texture { GLuint tex = 0; int mips = 1; bool used = false; };
    struct GpuMesh { GLuint buf = 0; uint32_t n = 0; bool dynamic = false, used = false; };
    struct Target { Fbo fb; int texture = 0, w = 0, h = 0; bool used = false; };

    GLuint compile(const char* vs, const char* fs, const char* name);
    bool createSceneTargets();
    void destroyFbo(Fbo& f);
    bool readBack(std::vector<uint8_t>& px, uint32_t& w, uint32_t& h);
    void setAttribs(GLuint buffer);
    void applyUniforms(Program& p, const uint8_t* block);
    Texture* tex(int id) { return id >= 1 && size_t(id) <= textures_.size() && textures_[size_t(id - 1)].used ? &textures_[size_t(id - 1)] : nullptr; }
    template <class T> static T& slot(std::vector<T>& v, int id) { if (size_t(id) > v.size()) v.resize(size_t(id)); return v[size_t(id - 1)]; }

    platform::Window* win_ = nullptr;
    HDC dc_ = nullptr;
    HGLRC rc_ = nullptr;
    PFNWGLSWAPINTERVALEXTPROC swapInterval_ = nullptr;
    std::string name_ = "OpenGL";
    int w_ = 0, h_ = 0, samples_ = 1, glMajor_ = 3, glMinor_ = 3;
    bool presented_ = false, captured_ = false;
    Fbo scene_, sceneMs_;
    GLuint shadowTex_ = 0, shadowFbo_ = 0;
    GLuint vao_ = 0, vb_ = 0, lightsUbo_ = 0;
    GLuint litProg_ = 0, uiProg_ = 0, shadowProg_ = 0;
    GLint litViewProj_ = -1, litCamPos_ = -1, uiScreen_ = -1, shadowVP_ = -1;
    std::vector<Vertex> verts_;
    std::vector<uint8_t> ubo_;
    std::vector<Program> shaders_;
    std::vector<Texture> textures_;
    std::vector<GpuMesh> meshes_;
    std::vector<Target> targets_;
    std::vector<uint8_t> cap_;
    uint32_t capW_ = 0, capH_ = 0;
};

// ------------------------------------------------------------------------------------- init
bool GlBackend::init(platform::Window& win) {
    win_ = &win;
    glLib = LoadLibraryA("opengl32.dll");
    if (!glLib) { std::fprintf(stderr, "renderer: OpenGL not installed\n"); return false; }
    pwglCreateContext = reinterpret_cast<WglCreateContext>(reinterpret_cast<void*>(GetProcAddress(glLib, "wglCreateContext")));
    pwglDeleteContext = reinterpret_cast<WglDeleteContext>(reinterpret_cast<void*>(GetProcAddress(glLib, "wglDeleteContext")));
    pwglMakeCurrent = reinterpret_cast<WglMakeCurrent>(reinterpret_cast<void*>(GetProcAddress(glLib, "wglMakeCurrent")));
    pwglGetProcAddress = reinterpret_cast<WglGetProcAddress>(reinterpret_cast<void*>(GetProcAddress(glLib, "wglGetProcAddress")));
    if (!pwglCreateContext || !pwglDeleteContext || !pwglMakeCurrent || !pwglGetProcAddress) return false;

    HWND hwnd = static_cast<HWND>(win.nativeHandle());
    dc_ = GetDC(hwnd);
    PIXELFORMATDESCRIPTOR pfd{};
    pfd.nSize = sizeof pfd; pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA; pfd.cColorBits = 32; pfd.cAlphaBits = 8; pfd.iLayerType = PFD_MAIN_PLANE;
    int pf = ChoosePixelFormat(dc_, &pfd);
    if (!pf || (!GetPixelFormat(dc_) && !SetPixelFormat(dc_, pf, &pfd))) { std::fprintf(stderr, "renderer: OpenGL: no pixel format\n"); return false; }

    HGLRC legacy = pwglCreateContext(dc_);
    if (!legacy || !pwglMakeCurrent(dc_, legacy)) { std::fprintf(stderr, "renderer: OpenGL: no context\n"); if (legacy) pwglDeleteContext(legacy); return false; }
    auto createAttribs = reinterpret_cast<PFNWGLCREATECONTEXTATTRIBSARBPROC>(glProc("wglCreateContextAttribsARB"));
    const int attrs[] = {WGL_CONTEXT_MAJOR_VERSION_ARB, 3, WGL_CONTEXT_MINOR_VERSION_ARB, 3,
                         WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB, 0};
    rc_ = createAttribs ? createAttribs(dc_, nullptr, attrs) : nullptr;
    pwglMakeCurrent(nullptr, nullptr);
    pwglDeleteContext(legacy);
    if (!rc_ || !pwglMakeCurrent(dc_, rc_)) { std::fprintf(stderr, "renderer: OpenGL 3.3 core not available\n"); return false; }

    bool ok = true;
#define X(type, name) name = reinterpret_cast<type>(glProc(#name)); if (!name) { std::fprintf(stderr, "renderer: OpenGL: missing %s\n", #name); ok = false; }
    FOUNDRY_GL_FUNCS(X)
#undef X
    if (!ok) return false;
    swapInterval_ = reinterpret_cast<PFNWGLSWAPINTERVALEXTPROC>(glProc("wglSwapIntervalEXT"));
    if (const char* r = reinterpret_cast<const char*>(glGetString(GL_RENDERER))) name_ = r;
    glGetIntegerv(GL_MAJOR_VERSION, &glMajor_);
    glGetIntegerv(GL_MINOR_VERSION, &glMinor_);

    litProg_ = compile(builtin::kGlslLitVs, builtin::kGlslLitFs, "lit");
    uiProg_ = compile(builtin::kGlslUiVs, builtin::kGlslUiFs, "ui");
    shadowProg_ = compile(builtin::kGlslShadowVs, builtin::kGlslShadowFs, "shadow");
    if (!litProg_ || !uiProg_ || !shadowProg_) return false;
    litViewProj_ = glGetUniformLocation(litProg_, "viewProj");
    litCamPos_ = glGetUniformLocation(litProg_, "camPos");
    uiScreen_ = glGetUniformLocation(uiProg_, "screen");
    shadowVP_ = glGetUniformLocation(shadowProg_, "lightViewProj");
    glUseProgram(litProg_);
    glUniform1i(glGetUniformLocation(litProg_, "shadowMap"), 1);
    GLuint bi = glGetUniformBlockIndex(litProg_, "Lights");
    if (bi != GL_INVALID_INDEX) glUniformBlockBinding(litProg_, bi, 0);
    glUseProgram(0);

    verts_.resize(kVertBytes / sizeof(Vertex));
    ubo_.resize(kUboBytes + kMaxBlock);
    glGenVertexArrays(1, &vao_);
    glBindVertexArray(vao_);
    glGenBuffers(1, &vb_);
    glGenBuffers(1, &lightsUbo_);
    glBindBuffer(GL_UNIFORM_BUFFER, lightsUbo_);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(LightsBlock), nullptr, GL_DYNAMIC_DRAW);

    glGenTextures(1, &shadowTex_);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT32F, kShadowRes, kShadowRes, 0, GL_DEPTH_COMPONENT, GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const float white[4] = {1, 1, 1, 1};
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, white);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glGenFramebuffers(1, &shadowFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadowTex_, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { std::fprintf(stderr, "renderer: OpenGL: shadow framebuffer incomplete\n"); return false; }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glDepthFunc(GL_LEQUAL);
    glFrontFace(GL_CCW);
    glCullFace(GL_BACK);
    glBlendEquation(GL_FUNC_ADD);
    w_ = std::max(1, win.width()); h_ = std::max(1, win.height());
    if (swapInterval_) swapInterval_(1);
    return createSceneTargets();
}

GLuint GlBackend::compile(const char* vsSrc, const char* fsSrc, const char* name) {
    auto stage = [&](GLenum type, const char* src) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[2048]{};
            glGetShaderInfoLog(s, sizeof log - 1, nullptr, log);
            std::fprintf(stderr, "renderer: GLSL %s (%s) failed: %s\n", name, type == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
            glDeleteShader(s);
            return 0;
        }
        return s;
    };
    if (!vsSrc || !fsSrc) return 0;
    GLuint vs = stage(GL_VERTEX_SHADER, vsSrc), fs = stage(GL_FRAGMENT_SHADER, fsSrc);
    if (!vs || !fs) { if (vs) glDeleteShader(vs); if (fs) glDeleteShader(fs); return 0; }
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    // raylib's attribute names and locations (built-in shaders set theirs with layout qualifiers)
    const char* attrs[] = {"vertexPosition", "vertexTexCoord", "vertexNormal", "vertexColor", "vertexTangent", "vertexTexCoord2"};
    for (GLuint i = 0; i < 6; ++i) glBindAttribLocation(p, i, attrs[i]);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048]{};
        glGetProgramInfoLog(p, sizeof log - 1, nullptr, log);
        std::fprintf(stderr, "renderer: GLSL %s link failed: %s\n", name, log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

void GlBackend::destroyFbo(Fbo& f) {
    if (f.fbo) glDeleteFramebuffers(1, &f.fbo);
    if (f.color) { if (f.colorIsTexture) glDeleteTextures(1, &f.color); else glDeleteRenderbuffers(1, &f.color); }
    if (f.depth) glDeleteRenderbuffers(1, &f.depth);
    f = Fbo{};
}

bool GlBackend::createSceneTargets() {
    destroyFbo(scene_);
    destroyFbo(sceneMs_);
    auto make = [&](Fbo& f, int samples) {
        glGenFramebuffers(1, &f.fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, f.fbo);
        glGenRenderbuffers(1, &f.color);
        glBindRenderbuffer(GL_RENDERBUFFER, f.color);
        if (samples > 1) glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, w_, h_);
        else glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w_, h_);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, f.color);
        glGenRenderbuffers(1, &f.depth);
        glBindRenderbuffer(GL_RENDERBUFFER, f.depth);
        if (samples > 1) glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT32F, w_, h_);
        else glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, w_, h_);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, f.depth);
        bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return ok;
    };
    if (!make(scene_, 1)) { std::fprintf(stderr, "renderer: OpenGL: window framebuffer incomplete\n"); return false; }
    if (samples_ > 1 && !make(sceneMs_, samples_)) { destroyFbo(sceneMs_); samples_ = 1; }
    return true;
}

void GlBackend::shutdown() {
    if (!rc_) { if (dc_) { ReleaseDC(static_cast<HWND>(win_->nativeHandle()), dc_); dc_ = nullptr; } return; }
    for (auto& p : shaders_) if (p.prog) glDeleteProgram(p.prog);
    for (auto& t : textures_) if (t.tex) glDeleteTextures(1, &t.tex);
    for (auto& m : meshes_) if (m.buf) glDeleteBuffers(1, &m.buf);
    for (auto& t : targets_) { t.fb.color = 0; destroyFbo(t.fb); }   // colour textures went with textures_
    shaders_.clear(); textures_.clear(); meshes_.clear(); targets_.clear();
    destroyFbo(scene_); destroyFbo(sceneMs_);
    if (shadowFbo_) glDeleteFramebuffers(1, &shadowFbo_);
    if (shadowTex_) glDeleteTextures(1, &shadowTex_);
    for (GLuint p : {litProg_, uiProg_, shadowProg_}) if (p) glDeleteProgram(p);
    if (vb_) glDeleteBuffers(1, &vb_);
    if (lightsUbo_) glDeleteBuffers(1, &lightsUbo_);
    if (vao_) glDeleteVertexArrays(1, &vao_);
    shadowFbo_ = shadowTex_ = litProg_ = uiProg_ = shadowProg_ = vb_ = lightsUbo_ = vao_ = 0;
    pwglMakeCurrent(nullptr, nullptr);
    pwglDeleteContext(rc_);
    rc_ = nullptr;
    ReleaseDC(static_cast<HWND>(win_->nativeHandle()), dc_);
    dc_ = nullptr;
}

// ------------------------------------------------------------------------------------- resources
bool GlBackend::createShader(int id, const PortedShader& s) {
    if (s.blockSize > kMaxBlock) { std::fprintf(stderr, "shader %s: uniform block too large\n", s.name); return false; }
    Program& p = slot(shaders_, id);
    if (p.prog) glDeleteProgram(p.prog);
    p = Program{};
    p.prog = compile(s.glslVs, s.glslFs, s.name);
    if (!p.prog) return false;
    p.block = s.blockSize;
    glUseProgram(p.prog);
    for (int i = 0; i < 7; ++i) {   // textureN samples unit N
        std::string n = "texture" + std::to_string(i);
        GLint l = glGetUniformLocation(p.prog, n.c_str());
        if (l >= 0) glUniform1i(l, i);
    }
    if (GLint l = glGetUniformLocation(p.prog, "shadowMap"); l >= 0) glUniform1i(l, kShadowUnit);   // the sun's shadow map
    static const uint32_t kBytes[10] = {4, 8, 12, 16, 4, 8, 12, 16, 0, 64};
    for (int i = 0; i < s.nUniforms; ++i) {
        const ShaderUniformInfo& u = s.uniforms[i];
        if (u.type > 9 || u.type == 8) continue;
        Uniform un{};
        un.type = u.type; un.count = std::min<uint16_t>(u.count, 64); un.offset = u.offset;
        bool any = false;
        for (int e = 0; e < un.count; ++e) {
            std::string n = un.count > 1 ? std::string(u.name) + "[" + std::to_string(e) + "]" : std::string(u.name);
            un.loc[e] = glGetUniformLocation(p.prog, n.c_str());
            any |= un.loc[e] >= 0;
        }
        if (!any) continue;   // unused, or engine-only (_screen)
        // std140: array elements are 16 bytes apart (mat4: 64)
        un.bytes = un.count > 1 ? (u.type == 9 ? 64u : 16u) * (un.count - 1) + kBytes[u.type] : kBytes[u.type];
        p.uniforms.push_back(un);
    }
    glUseProgram(0);
    p.used = true;
    return true;
}

void GlBackend::destroyShader(int id) {
    if (id < 1 || size_t(id) > shaders_.size()) return;
    Program& p = shaders_[size_t(id - 1)];
    if (p.prog) glDeleteProgram(p.prog);
    p = Program{};
}

void GlBackend::applyUniforms(Program& p, const uint8_t* block) {
    const bool first = p.last.size() != p.block;
    if (first) p.last.assign(p.block, 0);
    for (const Uniform& u : p.uniforms) {
        const uint8_t* src = block + u.offset;
        if (!first && !std::memcmp(p.last.data() + u.offset, src, u.bytes)) continue;
        std::memcpy(p.last.data() + u.offset, src, u.bytes);
        const uint32_t stride = u.type == 9 ? 64 : 16;
        for (int e = 0; e < u.count; ++e) {
            if (u.loc[e] < 0) continue;
            const auto* f = reinterpret_cast<const float*>(src + size_t(e) * stride);
            const auto* iv = reinterpret_cast<const GLint*>(f);
            switch (u.type) {
                case 0: glUniform1fv(u.loc[e], 1, f); break;
                case 1: glUniform2fv(u.loc[e], 1, f); break;
                case 2: glUniform3fv(u.loc[e], 1, f); break;
                case 3: glUniform4fv(u.loc[e], 1, f); break;
                case 4: glUniform1iv(u.loc[e], 1, iv); break;
                case 5: glUniform2iv(u.loc[e], 1, iv); break;
                case 6: glUniform3iv(u.loc[e], 1, iv); break;
                case 7: glUniform4iv(u.loc[e], 1, iv); break;
                case 9: glUniformMatrix4fv(u.loc[e], 1, GL_FALSE, f); break;
                default: break;
            }
        }
    }
}

bool GlBackend::createTexture(int id, int w, int h, const void* rgba, int mips) {
    Texture t;
    t.mips = mips;
    glGenTextures(1, &t.tex);
    glBindTexture(GL_TEXTURE_2D, t.tex);
    std::vector<uint8_t> zero;
    if (!rgba) { zero.assign(size_t(w) * size_t(h) * 4, 0); rgba = zero.data(); }
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, mips - 1);
    if (mips > 1) glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    t.used = true;
    slot(textures_, id) = t;
    return true;
}

void GlBackend::updateTexture(int id, int x, int y, int w, int h, const void* pixels, int pitch) {
    Texture* t = tex(id);
    if (!t) return;
    glBindTexture(GL_TEXTURE_2D, t->tex);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, pitch / 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

void GlBackend::setSampler(int id, int filter, int wrap, bool useMips) {
    Texture* t = tex(id);
    if (!t) return;
    const bool mipped = useMips && t->mips > 1;
    GLint minF = filter == 0 ? (mipped ? GL_NEAREST_MIPMAP_NEAREST : GL_NEAREST)
               : filter == 1 ? (mipped ? GL_LINEAR_MIPMAP_NEAREST : GL_LINEAR)
                             : (mipped ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    const bool mirrorClamp = glMajor_ > 4 || (glMajor_ == 4 && glMinor_ >= 4);
    const GLint wraps[4] = {GL_REPEAT, GL_CLAMP_TO_EDGE, GL_MIRRORED_REPEAT, mirrorClamp ? GL_MIRROR_CLAMP_TO_EDGE : GL_CLAMP_TO_EDGE};
    glBindTexture(GL_TEXTURE_2D, t->tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minF);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter == 0 ? GL_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wraps[wrap & 3]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wraps[wrap & 3]);
}

void GlBackend::destroyTexture(int id) {
    Texture* t = tex(id);
    if (!t) return;
    if (t->tex) glDeleteTextures(1, &t->tex);
    *t = Texture{};
}

bool GlBackend::createRenderTarget(int id, int w, int h, int textureId) {
    if (!createTexture(textureId, w, h, nullptr, 1)) return false;
    Target t;
    t.w = w; t.h = h; t.texture = textureId;
    t.fb.color = tex(textureId)->tex; t.fb.colorIsTexture = true;
    glGenFramebuffers(1, &t.fb.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fb.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t.fb.color, 0);
    glGenRenderbuffers(1, &t.fb.depth);
    glBindRenderbuffer(GL_RENDERBUFFER, t.fb.depth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t.fb.depth);
    const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) { t.fb.color = 0; destroyFbo(t.fb); destroyTexture(textureId); return false; }
    t.used = true;
    slot(targets_, id) = t;
    return true;
}

void GlBackend::destroyRenderTarget(int id) {
    if (id < 1 || size_t(id) > targets_.size() || !targets_[size_t(id - 1)].used) return;
    Target& t = targets_[size_t(id - 1)];
    t.fb.color = 0;   // the texture owns it
    destroyFbo(t.fb);
    destroyTexture(t.texture);
    t = Target{};
}

bool GlBackend::createMesh(int id, const Vertex* v, uint32_t n, bool dynamic) {
    GpuMesh m;
    m.n = n; m.dynamic = dynamic; m.used = true;
    glGenBuffers(1, &m.buf);
    glBindBuffer(GL_ARRAY_BUFFER, m.buf);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(n) * GLsizeiptr(sizeof(Vertex)), v, dynamic ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
    slot(meshes_, id) = m;
    return true;
}

void GlBackend::updateMesh(int id, const Vertex* v, uint32_t n) {
    if (id < 1 || size_t(id) > meshes_.size() || !meshes_[size_t(id - 1)].used) return;
    GpuMesh& m = meshes_[size_t(id - 1)];
    if (!m.dynamic) return;
    glBindBuffer(GL_ARRAY_BUFFER, m.buf);
    glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(m.n) * GLsizeiptr(sizeof(Vertex)), nullptr, GL_DYNAMIC_DRAW);   // orphan
    glBufferSubData(GL_ARRAY_BUFFER, 0, GLsizeiptr(std::min(n, m.n)) * GLsizeiptr(sizeof(Vertex)), v);
}

void GlBackend::destroyMesh(int id) {
    if (id < 1 || size_t(id) > meshes_.size()) return;
    GpuMesh& m = meshes_[size_t(id - 1)];
    if (m.buf) glDeleteBuffers(1, &m.buf);
    m = GpuMesh{};
}

// ------------------------------------------------------------------------------------- frames
bool GlBackend::beginFrame() {
    if (win_->minimized()) return false;
    if (win_->consumeResized() || win_->width() != w_ || win_->height() != h_) {
        w_ = win_->width(); h_ = win_->height();
        if (!createSceneTargets()) return false;
        presented_ = false;
    }
    return true;
}

void GlBackend::setMsaa(bool on) {
    GLint maxS = 1;
    glGetIntegerv(GL_MAX_SAMPLES, &maxS);
    int want = on && maxS >= 4 ? 4 : 1;
    if (want == samples_) return;
    samples_ = want;
    createSceneTargets();
}

void GlBackend::setAttribs(GLuint buffer) {
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    const GLsizei s = sizeof(Vertex);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, s, reinterpret_cast<void*>(0));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, s, reinterpret_cast<void*>(12));
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, s, reinterpret_cast<void*>(20));
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, s, reinterpret_cast<void*>(32));
    for (GLuint i = 0; i < 4; ++i) glEnableVertexAttribArray(i);
}

bool GlBackend::readBack(std::vector<uint8_t>& px, uint32_t& w, uint32_t& h) {
    if (!scene_.fbo) return false;
    w = uint32_t(w_); h = uint32_t(h_);
    std::vector<uint8_t> raw(size_t(w) * h * 4);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, scene_.fbo);
    glReadPixels(0, 0, w_, h_, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    px.resize(raw.size());
    for (uint32_t r = 0; r < h; ++r)   // GL rows start at the bottom
        std::memcpy(px.data() + size_t(r) * w * 4, raw.data() + size_t(h - 1 - r) * w * 4, size_t(w) * 4);
    for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
    return true;
}

void GlBackend::endFrame(const FrameInput& in) {
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vb_);
    if (in.nVerts) glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(in.nVerts) * GLsizeiptr(sizeof(Vertex)), verts_.data(), GL_STREAM_DRAW);
    glBindBuffer(GL_UNIFORM_BUFFER, lightsUbo_);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(LightsBlock), &in.lights);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, lightsUbo_);
    setAttribs(vb_);

    // ---- sun shadow map ----
    glBindFramebuffer(GL_FRAMEBUFFER, shadowFbo_);
    glViewport(0, 0, kShadowRes, kShadowRes);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glClearDepth(1.0);
    glClear(GL_DEPTH_BUFFER_BIT);
    if (in.shadowOn && (in.nVerts || (in.casters && !in.casters->empty()))) {
        glEnable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_BLEND);
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(2.0f, 1.5f);
        glUseProgram(shadowProg_);
        glUniformMatrix4fv(shadowVP_, 1, GL_FALSE, in.lights.shadowVP);
        for (const DrawCmd& d : in.cmds)   // opaque built-in lit geometry casts shadows
            if (d.pass == 0 && d.kind == kLit && d.topo == Topo::Triangles && d.st.depthTest && d.st.depthWrite && !d.overlay)
                glDrawArrays(GL_TRIANGLES, GLint(d.first), GLsizei(d.count));
        // ... and custom draws marked to: each through its own model matrix, from the arena or its mesh.
        GLuint curVb = vb_;
        for (const DrawCmd& d : in.cmds) {
            if (d.caster < 0 || !in.casters || size_t(d.caster) >= in.casters->size()) continue;
            GLuint want = vb_;
            if (d.mesh) {
                if (size_t(d.mesh) > meshes_.size() || !meshes_[size_t(d.mesh - 1)].used) continue;
                want = meshes_[size_t(d.mesh - 1)].buf;
            }
            if (want != curVb) { setAttribs(want); curVb = want; }
            glUniformMatrix4fv(shadowVP_, 1, GL_FALSE, (*in.casters)[size_t(d.caster)].data());
            glDrawArrays(GL_TRIANGLES, GLint(d.first), GLsizei(d.count));
        }
        if (curVb != vb_) setAttribs(vb_);
        glDisable(GL_POLYGON_OFFSET_FILL);
    }
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    glActiveTexture(GL_TEXTURE0 + kShadowUnit);
    glBindTexture(GL_TEXTURE_2D, shadowTex_);
    glActiveTexture(GL_TEXTURE0);

    // ---- passes ----
    auto clearTarget = [&](const float* rgba, bool color) {
        glDisable(GL_SCISSOR_TEST);
        glDepthMask(GL_TRUE);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        GLbitfield bits = GL_DEPTH_BUFFER_BIT;
        if (color) { glClearColor(rgba[0], rgba[1], rgba[2], rgba[3]); bits |= GL_COLOR_BUFFER_BIT; }
        glClear(bits);
    };
    auto drawPass = [&](int passIndex, int W, int H) {
        // Scissor and viewport rectangles count rows from the top in the window (as in Vulkan and Direct3D) and from
        // row 0 in render targets; GL counts from the bottom, so only the window needs flipping.
        auto flipY = [&](int y, int h) { return passIndex == 0 ? H - y - h : y; };
        glViewport(0, 0, W, H);
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, 0, W, H);
        GLuint curVb = vb_;
        setAttribs(vb_);
        int lastSeg = -2, lastTex = -1, lastKind = -1, lastShader = -1, lastBlend = -1;
        int depthTest = -1, depthWrite = -1, cull = -1;
        bool scissored = false, vpCustom = false;
        int lastSc[4] = {-1, -1, -1, -1}, lastVp[4] = {-1, -1, -1, -1};
        for (const DrawCmd& d : in.cmds) {
            if (d.pass != passIndex) continue;
            if (d.st.scissorOn != scissored || (d.st.scissorOn && std::memcmp(lastSc, d.st.sc, sizeof lastSc))) {
                if (d.st.scissorOn) {
                    int x = std::max(0, d.st.sc[0]), y = std::max(0, d.st.sc[1]), w = std::max(0, d.st.sc[2]), h = std::max(0, d.st.sc[3]);
                    glScissor(x, flipY(y, h), w, h);
                    std::memcpy(lastSc, d.st.sc, sizeof lastSc);
                } else glScissor(0, 0, W, H);
                scissored = d.st.scissorOn;
            }
            if (d.st.vpOn != vpCustom || (d.st.vpOn && std::memcmp(lastVp, d.st.vp, sizeof lastVp))) {
                if (d.st.vpOn) { glViewport(d.st.vp[0], flipY(d.st.vp[1], d.st.vp[3]), d.st.vp[2], d.st.vp[3]); std::memcpy(lastVp, d.st.vp, sizeof lastVp); }
                else glViewport(0, 0, W, H);
                vpCustom = d.st.vpOn;
            }
            if (int(d.st.depthTest) != depthTest) { d.st.depthTest ? glEnable(GL_DEPTH_TEST) : glDisable(GL_DEPTH_TEST); depthTest = d.st.depthTest; }
            if (int(d.st.depthWrite) != depthWrite) { glDepthMask(d.st.depthWrite ? GL_TRUE : GL_FALSE); depthWrite = d.st.depthWrite; }
            const int wantCull = d.kind == kCustom && d.st.cullBack;
            if (wantCull != cull) { wantCull ? glEnable(GL_CULL_FACE) : glDisable(GL_CULL_FACE); cull = wantCull; }
            if (int(d.st.blend) != lastBlend) {
                switch (d.st.blend) {
                    case Blend::Off: glDisable(GL_BLEND); break;
                    case Blend::Alpha: glEnable(GL_BLEND); glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
                    case Blend::Additive: glEnable(GL_BLEND); glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_SRC_ALPHA, GL_ONE); break;
                    case Blend::Multiplied: glEnable(GL_BLEND); glBlendFuncSeparate(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA, GL_DST_ALPHA, GL_ONE_MINUS_SRC_ALPHA); break;
                }
                lastBlend = int(d.st.blend);
            }
            if (d.kind == kLit) {
                if (lastKind != kLit) { glUseProgram(litProg_); lastShader = -1; }
                if (d.segment != lastSeg) {
                    const float* s = in.segs[size_t(d.segment)].data();
                    glUniformMatrix4fv(litViewProj_, 1, GL_FALSE, s);
                    glUniform4fv(litCamPos_, 1, s + 16);
                    lastSeg = d.segment;
                }
            } else if (d.kind == kUi) {
                if (lastKind != kUi) {
                    glUseProgram(uiProg_);
                    const float sc[4] = {float(W), float(H), 1, 0};
                    glUniform4fv(uiScreen_, 1, sc);
                    lastShader = -1;
                }
            } else {
                if (d.shader < 1 || size_t(d.shader) > shaders_.size() || !shaders_[size_t(d.shader - 1)].prog) continue;
                Program& p = shaders_[size_t(d.shader - 1)];
                if (d.shader != lastShader) { glUseProgram(p.prog); lastShader = d.shader; }
                applyUniforms(p, ubo_.data() + d.uboOffset);
                if (d.texture != lastTex) {
                    const Texture* t = tex(d.texture);
                    if (!t) t = tex(1);
                    glBindTexture(GL_TEXTURE_2D, t ? t->tex : 0);
                    lastTex = d.texture;
                }
            }
            lastKind = d.kind;
            GLuint want = vb_;
            if (d.mesh) {
                if (size_t(d.mesh) > meshes_.size() || !meshes_[size_t(d.mesh - 1)].used) continue;
                want = meshes_[size_t(d.mesh - 1)].buf;
            }
            if (want != curVb) { setAttribs(want); curVb = want; }
            glDrawArrays(d.topo == Topo::Lines ? GL_LINES : GL_TRIANGLES, GLint(d.first), GLsizei(d.count));
        }
    };

    for (size_t pi = 1; pi < in.passes.size(); ++pi) {
        const PassInfo& pass = in.passes[pi];
        if (pass.target < 1 || size_t(pass.target) > targets_.size() || !targets_[size_t(pass.target - 1)].used) continue;
        Target& t = targets_[size_t(pass.target - 1)];
        glBindFramebuffer(GL_FRAMEBUFFER, t.fb.fbo);
        clearTarget(pass.clear, pass.clearSet);
        drawPass(int(pi), t.w, t.h);
    }

    const Fbo& win = samples_ > 1 && sceneMs_.fbo ? sceneMs_ : scene_;
    glBindFramebuffer(GL_FRAMEBUFFER, win.fbo);
    clearTarget(in.passes[0].clear, true);
    drawPass(0, w_, h_);
    glDisable(GL_SCISSOR_TEST);
    if (&win != &scene_) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, sceneMs_.fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, scene_.fbo);
        glBlitFramebuffer(0, 0, w_, h_, 0, 0, w_, h_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, scene_.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
    glBlitFramebuffer(0, 0, w_, h_, 0, 0, w_, h_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (in.capture) captured_ = readBack(cap_, capW_, capH_);
    SwapBuffers(dc_);
    presented_ = true;
}

} // namespace

std::unique_ptr<Backend> makeOpenGLBackend() { return std::make_unique<GlBackend>(); }

} // namespace foundry::render
