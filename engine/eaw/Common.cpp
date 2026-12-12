#include "eaw/Common.hpp"
#include <array>
#include <cstdio>

namespace foundry::eaw {

static const std::array<uint32_t, 256>& crcTable() {
    static const std::array<uint32_t, 256> t = [] {
        std::array<uint32_t, 256> r{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            r[i] = c;
        }
        return r;
    }();
    return t;
}

uint32_t crc32(const void* data, size_t size, uint32_t crc) {
    const auto& t = crcTable();
    const uint8_t* p = static_cast<const uint8_t*>(data);
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) crc = t[(crc ^ p[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

static char up(char c) { return (c >= 'a' && c <= 'z') ? char(c - 32) : c; }
static char lo(char c) { return (c >= 'A' && c <= 'Z') ? char(c + 32) : c; }

std::string toUpper(std::string_view s) { std::string r(s); for (char& c : r) c = up(c); return r; }
std::string toLower(std::string_view s) { std::string r(s); for (char& c : r) c = lo(c); return r; }

bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) if (up(a[i]) != up(b[i])) return false;
    return true;
}

std::string_view trim(std::string_view s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

std::string normalizePath(std::string_view path) {
    std::string r;
    r.reserve(path.size());
    for (char c : trim(path)) {
        c = (c == '/') ? '\\' : up(c);
        if (c == '\\' && !r.empty() && r.back() == '\\') continue;   // collapse "\\"
        r.push_back(c);
    }
    while (r.size() >= 2 && r[0] == '.' && r[1] == '\\') r.erase(0, 2);
    while (!r.empty() && r[0] == '\\') r.erase(0, 1);
    return r;
}

std::string replaceExtension(std::string_view path, std::string_view ext) {
    size_t slash = path.find_last_of("/\\");
    size_t dot = path.find_last_of('.');
    if (dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash)) return std::string(path) + std::string(ext);
    return std::string(path.substr(0, dot)) + std::string(ext);
}

std::string_view fileName(std::string_view path) {
    size_t slash = path.find_last_of("/\\");
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

bool readFile(const std::string& path, std::vector<uint8_t>& out) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::fseek(f, 0, SEEK_END);
    long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (n < 0) { std::fclose(f); return false; }
    out.resize(size_t(n));
    size_t got = n ? std::fread(out.data(), 1, size_t(n), f) : 0;
    std::fclose(f);
    return got == size_t(n);
}

bool writeFile(const std::string& path, const void* data, size_t size) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    size_t put = size ? std::fwrite(data, 1, size, f) : 0;
    return std::fclose(f) == 0 && put == size;
}

}  // namespace foundry::eaw
