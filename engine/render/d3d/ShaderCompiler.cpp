#include "render/d3d/ShaderCompiler.hpp"
#include <windows.h>
#include <d3dcompiler.h>
#include <cstdio>
#include <cstring>

namespace foundry::render::d3d {
namespace {
using CompileFn = HRESULT(WINAPI*)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO*, ID3DInclude*, LPCSTR, LPCSTR, UINT, UINT,
                                   ID3DBlob**, ID3DBlob**);
CompileFn loadCompiler() {
    static CompileFn fn = [] {
        for (const char* dll : {"d3dcompiler_47.dll", "d3dcompiler_46.dll", "d3dcompiler_43.dll"})
            if (HMODULE m = LoadLibraryA(dll))
                if (auto f = reinterpret_cast<CompileFn>(reinterpret_cast<void*>(GetProcAddress(m, "D3DCompile")))) return f;
        return CompileFn(nullptr);
    }();
    return fn;
}
} // namespace

bool compilerAvailable() { return loadCompiler() != nullptr; }

bool compileHlsl(const char* src, const char* entry, const char* target, const char* name, std::vector<uint8_t>& out) {
    CompileFn fn = loadCompiler();
    if (!fn || !src) return false;
    ID3DBlob* code = nullptr;
    ID3DBlob* err = nullptr;
    HRESULT hr = fn(src, std::strlen(src), name, nullptr, nullptr, entry, target, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
    if (FAILED(hr) || !code) {
        std::fprintf(stderr, "renderer: HLSL %s (%s) failed: %s\n", name, entry,
                     err ? static_cast<const char*>(err->GetBufferPointer()) : "no compiler output");
        if (err) err->Release();
        if (code) code->Release();
        return false;
    }
    if (err) err->Release();
    const auto* p = static_cast<const uint8_t*>(code->GetBufferPointer());
    out.assign(p, p + code->GetBufferSize());
    code->Release();
    return true;
}

} // namespace foundry::render::d3d
