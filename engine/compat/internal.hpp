#pragma once
// Access to the compat layer's window and renderer for companion modules (ImGui backend, tools).
#include "compat/raylib.hpp"   // first: Windows headers would otherwise rename PlaySound
#include "platform/Window.hpp"
#include "render/Renderer.hpp"

namespace foundry::compat::internal {
render::Renderer& renderer();
platform::Window& window();
// Draw an uploaded mesh with its own texture coordinates (no box projection); tex 0 = untextured.
void drawMeshUV(const Mesh& m, Matrix t, Color tint, unsigned tex, const Material* mat = nullptr);
} // namespace foundry::compat::internal
