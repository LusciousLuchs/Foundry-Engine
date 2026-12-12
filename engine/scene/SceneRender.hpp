#pragma once
// Draws a Scene through the raylib-compat API. Windows/Vulkan only.
#include "compat/raylib.hpp"
#include "scene/Scene.hpp"
#include <map>
#include <string>

namespace foundry::scene {

class SceneRenderer {
public:
    SceneRenderer();
    ~SceneRenderer();
    // Applies sun/ambient/shadows and the point lights. Call between BeginDrawing and EndDrawing.
    void applyEnvironment(const Scene& scene);
    // Draw the entities (call inside BeginMode3D). showMarkers: lights, spawns, triggers and markers as editor gizmos.
    void drawEntities(const Scene& scene, bool showMarkers);
    // Editor helpers (call inside BeginMode3D).
    static void drawOutline(const Entity& e, foundry::compat::Color c, const ObjMesh* model = nullptr);
    static void drawGrid(float half, float step);

private:
    foundry::compat::Texture2D textureFor(const Scene& scene, const std::string& file);
    std::map<std::string, foundry::compat::Texture2D> textures_;
    foundry::compat::Mesh* meshFor(const Scene& scene, const std::string& file);
    std::map<std::string, foundry::compat::Mesh> models_;
    foundry::compat::Mesh cube_, sphere_, cylinder_, cone_, plane_;
    foundry::compat::Material mat_;
};

} // namespace foundry::scene
