#pragma once
// Access to the compat layer's window and renderer for companion modules (ImGui backend, tools).
#include "compat/raymath.hpp"
#include "platform/Window.hpp"
#include "render/Renderer.hpp"

namespace foundry::compat::internal {
render::Renderer& renderer();
platform::Window& window();
bool ready();                          // InitWindow succeeded
const Matrix* modelTransform();        // the rlPushMatrix/rlMultMatrixf transform for 3D draws, or nullptr
} // namespace foundry::compat::internal
