#pragma once
#include "Common.hpp"

namespace fd {

void updateCamera(CameraState& cam, const pac::World& w, float dt, const PointerState& ptr);
// Screen position of a world point with the scene's camera; false when it is behind the eye.
bool project(const CameraState& cam, godot::Vector2 screenSize, V3 world, godot::Vector2& out);

}  // namespace fd
