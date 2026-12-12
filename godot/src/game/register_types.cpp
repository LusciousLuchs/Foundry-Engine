// GDExtension entry point: registers the game's node classes with Godot. The whole game is C++; there are no
// scripts in the project.
#include "FlightDeck.hpp"
#include "Hud.hpp"

#include <gdextension_interface.h>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace godot;

// Under Wine / Proton, Direct3D 12 is itself translated to Vulkan (vkd3d-proton), so go straight to Vulkan there.
// Real Windows keeps the project's D3D12 default. An explicit --rendering-driver on the command line always wins.
static void preferVulkanUnderWine() {
#ifdef _WIN32
    const HMODULE ntdll = GetModuleHandleA("ntdll.dll");
    if (!ntdll || !GetProcAddress(ntdll, "wine_get_version")) return;
    const PackedStringArray args = OS::get_singleton()->get_cmdline_args();
    for (int i = 0; i < args.size(); ++i)
        if (args[i] == "--rendering-driver" || args[i].begins_with("--rendering-driver=")) return;
    ProjectSettings::get_singleton()->set_setting("rendering/rendering_device/driver.windows", "vulkan");
    ProjectSettings::get_singleton()->set_setting("rendering/rendering_device/driver", "vulkan");
#endif
}

static void initialize(ModuleInitializationLevel level) {
    if (level == MODULE_INITIALIZATION_LEVEL_CORE) preferVulkanUnderWine();
    if (level != MODULE_INITIALIZATION_LEVEL_SCENE) return;
    GDREGISTER_CLASS(fd::FdHud);
    GDREGISTER_CLASS(fd::FlightDeck);
}
static void uninitialize(ModuleInitializationLevel) {}

extern "C" GDExtensionBool GDE_EXPORT flight_deck_library_init(GDExtensionInterfaceGetProcAddress get_proc, GDExtensionClassLibraryPtr lib,
                                                              GDExtensionInitialization* init) {
    GDExtensionBinding::InitObject obj(get_proc, lib, init);
    obj.register_initializer(initialize);
    obj.register_terminator(uninitialize);
    obj.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_CORE);
    return obj.init();
}
