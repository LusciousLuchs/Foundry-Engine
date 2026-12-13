// Backends this build leaves out answer "not available", so Renderer::init moves on to the next API.
#include "render/Backend.hpp"

namespace foundry::render {
#ifndef FOUNDRY_HAS_D3D12
std::unique_ptr<Backend> makeD3D12Backend() { return nullptr; }
#endif
#ifndef FOUNDRY_HAS_D3D11
std::unique_ptr<Backend> makeD3D11Backend() { return nullptr; }
#endif
#ifndef FOUNDRY_HAS_OPENGL
std::unique_ptr<Backend> makeOpenGLBackend() { return nullptr; }
#endif
} // namespace foundry::render
