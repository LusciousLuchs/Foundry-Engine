#include "eaw/TextDb.hpp"
#include "eaw/Common.hpp"
#include <algorithm>

namespace foundry::eaw {

std::string utf16ToUtf8(const char16_t* s, size_t n) {
    std::string out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        uint32_t c = s[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (s[++i] - 0xDC00);
        if (c < 0x80) out.push_back(char(c));
        else if (c < 0x800) { out.push_back(char(0xC0 | (c >> 6))); out.push_back(char(0x80 | (c & 0x3F))); }
        else if (c < 0x10000) { out.push_back(char(0xE0 | (c >> 12))); out.push_back(char(0x80 | ((c >> 6) & 0x3F))); out.push_back(char(0x80 | (c & 0x3F))); }
        else { out.push_back(char(0xF0 | (c >> 18))); out.push_back(char(0x80 | ((c >> 12) & 0x3F))); out.push_back(char(0x80 | ((c >> 6) & 0x3F))); out.push_back(char(0x80 | (c & 0x3F))); }
    }
    return out;
}

bool TextDb::parse(const std::vector<uint8_t>& bytes, std::string* error) {
    entries_.clear(); byKey_.clear();
    Reader r(bytes.data(), bytes.size());
    uint32_t n = r.u32();
    if (!r.ok || uint64_t(n) * 12 > bytes.size()) { if (error) *error = "not a DAT string table"; return false; }
    struct Rec { uint32_t crc, vlen, klen; };
    std::vector<Rec> recs(n);
    uint64_t total = 0;
    for (Rec& x : recs) { x.crc = r.u32(); x.vlen = r.u32(); x.klen = r.u32(); total += uint64_t(x.vlen) * 2 + x.klen; }
    if (!r.ok || total > r.remaining()) { if (error) *error = "DAT table sizes exceed the file"; return false; }
    std::vector<std::string> values(n);
    std::u16string tmp;
    for (uint32_t i = 0; i < n; ++i) {
        tmp.resize(recs[i].vlen);
        const uint8_t* b = r.bytes(size_t(recs[i].vlen) * 2);
        for (uint32_t k = 0; k < recs[i].vlen; ++k) tmp[k] = char16_t(b[k * 2] | (b[k * 2 + 1] << 8));
        values[i] = utf16ToUtf8(tmp.data(), tmp.size());
    }
    entries_.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
        std::string key = r.str(recs[i].klen);
        byKey_[toUpper(key)] = uint32_t(entries_.size());
        entries_.emplace_back(std::move(key), std::move(values[i]));
    }
    return r.ok;
}

const std::string* TextDb::find(std::string_view key) const {
    auto it = byKey_.find(toUpper(key));
    return it == byKey_.end() ? nullptr : &entries_[it->second].second;
}

std::string TextDb::get(std::string_view key) const {
    const std::string* v = find(key);
    return v ? *v : std::string(key);
}

std::vector<uint8_t> TextDb::build(const std::vector<std::pair<std::string, std::u16string>>& in) {
    std::vector<const std::pair<std::string, std::u16string>*> e;
    for (const auto& x : in) e.push_back(&x);
    std::stable_sort(e.begin(), e.end(), [](auto* a, auto* b) { return crc32(a->first) < crc32(b->first); });
    Writer w;
    w.u32(uint32_t(e.size()));
    for (auto* x : e) { w.u32(crc32(x->first)); w.u32(uint32_t(x->second.size())); w.u32(uint32_t(x->first.size())); }
    for (auto* x : e) for (char16_t c : x->second) w.u16(uint16_t(c));
    for (auto* x : e) w.str(x->first);
    return std::move(w.buf);
}

}  // namespace foundry::eaw
