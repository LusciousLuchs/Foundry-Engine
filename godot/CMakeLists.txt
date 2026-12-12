# Flight Deck: Pacific carrier flight sim on Godot 4.8 (C++ GDExtension, no GDScript).
#
#   Linux:    cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j
#   Windows:  cmake -B build-win -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake -DCMAKE_BUILD_TYPE=Release && cmake --build build-win -j
#             (or open this folder in Visual Studio / CLion with MSVC)
#
# The extension library is written to project/bin/, where project/flight_deck.gdextension expects it.
cmake_minimum_required(VERSION 3.17)
project(flight_deck LANGUAGES C CXX)

set(GODOTCPP_API_VERSION "4.8" CACHE STRING "Godot API the extension is built against")
if(NOT GODOTCPP_TARGET)
    set(GODOTCPP_TARGET "template_debug" CACHE STRING "template_debug | template_release | editor")
endif()
add_subdirectory(thirdparty/godot-cpp EXCLUDE_FROM_ALL)

# ---- the simulation: plain C++20, no Godot dependency (flight model, damage model, ships, AI, missions) ----
file(GLOB SIM_SOURCES CONFIGURE_DEPENDS src/sim/*.cpp)
add_library(fd_sim STATIC ${SIM_SOURCES})
target_include_directories(fd_sim PUBLIC src/sim)
set_target_properties(fd_sim PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(fd_sim PRIVATE /W3)
else()
    target_compile_options(fd_sim PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
endif()

# ---- the GDExtension: Godot front end (scene, models, camera, HUD, input, effects) ----
file(GLOB GAME_SOURCES CONFIGURE_DEPENDS src/game/*.cpp src/game/*.hpp)
add_library(flight_deck SHARED ${GAME_SOURCES})
target_link_libraries(flight_deck PRIVATE godot-cpp fd_sim)
get_target_property(GODOTCPP_SUFFIX godot-cpp GODOTCPP_SUFFIX)
set(FD_BIN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/project/bin/")
set_target_properties(flight_deck PROPERTIES
    CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
    CXX_VISIBILITY_PRESET hidden POSITION_INDEPENDENT_CODE ON
    LIBRARY_OUTPUT_DIRECTORY "$<1:${FD_BIN_DIR}>" RUNTIME_OUTPUT_DIRECTORY "$<1:${FD_BIN_DIR}>"
    PREFIX "lib" OUTPUT_NAME "flight_deck${GODOTCPP_SUFFIX}")
if(MINGW)
    target_link_options(flight_deck PRIVATE -static -static-libgcc -static-libstdc++)
endif()

# ---- native tests for the simulation ----
option(FD_BUILD_TESTS "Build the native simulation tests" ON)
if(FD_BUILD_TESTS AND NOT CMAKE_CROSSCOMPILING)
    add_executable(fd_sim_tests tests/sim_tests.cpp)
    target_link_libraries(fd_sim_tests PRIVATE fd_sim)
    set_target_properties(fd_sim_tests PROPERTIES CXX_STANDARD 20)
    # geometry dump for the Blender model builder: cmake --build build --target fd_dump && ./build/fd_dump blender/specs.json
    add_executable(fd_dump tools/fd_dump.cpp)
    target_link_libraries(fd_dump PRIVATE fd_sim)
    set_target_properties(fd_dump PROPERTIES CXX_STANDARD 20)
endif()
