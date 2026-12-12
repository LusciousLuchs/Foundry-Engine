#include <gdextension_interface.h>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/mesh_instance3d.hpp>
#include <godot_cpp/classes/box_mesh.hpp>
#include <godot_cpp/classes/directional_light3d.hpp>

using namespace godot;

class FlightDeck : public Node3D {
    GDCLASS(FlightDeck, Node3D)
protected:
    static void _bind_methods() {}
public:
    void _ready() override {
        UtilityFunctions::print("FlightDeck ready");
        auto* cam = memnew(Camera3D); add_child(cam); cam->set_position(Vector3(3, 2, 4)); cam->look_at(Vector3());
        auto* mi = memnew(MeshInstance3D); mi->set_mesh(memnew(BoxMesh)); add_child(mi);
        auto* l = memnew(DirectionalLight3D); add_child(l); l->set_rotation_degrees(Vector3(-50, 30, 0));
    }
};

static void initialize(ModuleInitializationLevel level) {
    if (level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
    GDREGISTER_CLASS(FlightDeck);
}
static void uninitialize(ModuleInitializationLevel) {}

extern "C" GDExtensionBool GDE_EXPORT flight_deck_library_init(GDExtensionInterfaceGetProcAddress get_proc, GDExtensionClassLibraryPtr lib,
                                                              GDExtensionInitialization* init) {
    GDExtensionBinding::InitObject obj(get_proc, lib, init);
    obj.register_initializer(initialize);
    obj.register_terminator(uninitialize);
    obj.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
    return obj.init();
}
