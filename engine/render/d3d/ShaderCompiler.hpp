#pragma once
// HLSL compiler for the Direct3D backends: D3DCompile from d3dcompiler_47.dll (part of Windows 10 and later),
// loaded at run time so the engine starts without it and simply skips Direct3D.
#include <cstdint>
#include <vector>

namespace foundry::render::d3d {

bool compilerAvailable();
// target: "vs_5_0" / "ps_5_0". Errors go to stderr with `name` in front.
bool compileHlsl(const char* source, const char* entry, const char* target, const char* name, std::vector<uint8_t>& out);

} // namespace foundry::render::d3d
