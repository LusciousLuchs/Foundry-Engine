#pragma once
// Shared helpers for the Empire at War (Alamo engine) data layer: CRC32 as the game uses it,
// path normalisation, and a bounds-checked little-endian reader. Pure C++, no platform code.
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

static_assert(sizeof(void*) == 8, "the Empire at War engine is 64-bit only");

namespace foundry::eaw {

// Standard CRC-32 (IEEE 802.3, reflected 0xEDB88320). The game hashes upper-cased names with it
// (MEG file tables, DAT string keys, object-type lookups).
uint32_t crc32(const void* data, size_t size, uint32_t crc = 0);
inline uint32_t crc32(std::string_view s) { return crc32(s.data(), s.size()); }

// Game-style path key: upper case, '/' -> '\', no leading ".\" or "\". "Data/Art/Models/x.alo" -> "DATA\ART\MODELS\X.ALO".
std::string normalizePath(std::string_view path);
std::string toUpper(std::string_view s);
std::string toLower(std::string_view s);
bool iequals(std::string_view a, std::string_view b);
std::string_view trim(std::string_view s);
// Replace the extension (".tga" -> ".dds"); adds one when there is none.
std::string replaceExtension(std::string_view path, std::string_view ext);
std::string_view fileName(std::string_view path);   // after the last '/' or '\'

// Little-endian reader over a byte span. Reads past the end set `ok = false` and return zeros,
// so parsers can read a whole record and check once.
struct Reader {
    const uint8_t* p = nullptr;
    size_t size = 0, pos = 0;
    bool ok = true;

    Reader() = default;
    Reader(const void* data, size_t n) : p(static_cast<const uint8_t*>(data)), size(n) {}
    size_t remaining() const { return pos <= size ? size - pos : 0; }
    bool need(size_t n) { if (remaining() < n) { ok = false; pos = size; return false; } return true; }
    template <class T> T read() {
        T v{};
        if (need(sizeof(T))) { std::memcpy(&v, p + pos, sizeof(T)); pos += sizeof(T); }
        return v;
    }
    uint8_t u8() { return read<uint8_t>(); }
    uint16_t u16() { return read<uint16_t>(); }
    uint32_t u32() { return read<uint32_t>(); }
    int32_t i32() { return read<int32_t>(); }
    float f32() { return read<float>(); }
    void skip(size_t n) { if (need(n)) pos += n; }
    const uint8_t* bytes(size_t n) { if (!need(n)) return nullptr; const uint8_t* r = p + pos; pos += n; return r; }
    std::string str(size_t n) {   // fixed-length; stops at the first NUL
        const uint8_t* b = bytes(n);
        if (!b) return {};
        size_t len = 0; while (len < n && b[len]) ++len;
        return std::string(reinterpret_cast<const char*>(b), len);
    }
    Reader sub(size_t n) { const uint8_t* b = bytes(n); return b ? Reader(b, n) : Reader(); }
};

// Little-endian writer (used by the MEG packer and by tests that synthesise game files).
struct Writer {
    std::vector<uint8_t> buf;
    template <class T> void put(T v) { size_t o = buf.size(); buf.resize(o + sizeof(T)); std::memcpy(buf.data() + o, &v, sizeof(T)); }
    void u8(uint8_t v) { put(v); }
    void u16(uint16_t v) { put(v); }
    void u32(uint32_t v) { put(v); }
    void f32(float v) { put(v); }
    void bytes(const void* d, size_t n) { const uint8_t* b = static_cast<const uint8_t*>(d); buf.insert(buf.end(), b, b + n); }
    void str(std::string_view s) { bytes(s.data(), s.size()); }
    void patch32(size_t at, uint32_t v) { std::memcpy(buf.data() + at, &v, 4); }
};

bool readFile(const std::string& path, std::vector<uint8_t>& out);
bool writeFile(const std::string& path, const void* data, size_t size);

}  // namespace foundry::eaw
