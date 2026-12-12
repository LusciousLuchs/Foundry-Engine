#include "eaw/Meg.hpp"
#include "eaw/Common.hpp"
#include <algorithm>
#include <cstdio>

namespace foundry::eaw {

namespace {
constexpr uint32_t kV2Magic = 0xFFFFFFFFu, kV3EncryptedMagic = 0x8FFFFFFFu, kV2Id = 0x3F7D70A4u;   // 0x3F7D70A4 == 0.99f

bool fail(std::string* error, const std::string& msg) { if (error) *error = msg; return false; }

// Reads `n` names into `names`; returns false on truncation or absurd lengths.
bool readNames(Reader& r, uint32_t n, std::vector<std::string>& names) {
    names.resize(n);
    for (uint32_t i = 0; i < n; ++i) {
        uint16_t len = r.u16();
        const uint8_t* b = r.bytes(len);
        if (!r.ok) return false;
        names[i].assign(reinterpret_cast<const char*>(b), len);
    }
    return true;
}
}  // namespace

bool MegArchive::parse(const uint8_t* data, size_t size, uint64_t fileSize, std::string* error) {
    entries_.clear(); byName_.clear(); version_ = 0;
    Reader r(data, size);
    uint32_t a = r.u32(), b = r.u32();
    if (!r.ok) return fail(error, "file too small for a MEG header");
    if (a == kV3EncryptedMagic && b == kV2Id) return fail(error, "encrypted MEG (v3) archives are not supported");

    struct Rec { uint32_t crc, index, size, start, nameIndex; };
    std::vector<std::string> names;
    std::vector<Rec> recs;

    auto readRecs = [&](Reader& rr, uint32_t n, bool v3) {
        recs.resize(n);
        for (uint32_t i = 0; i < n; ++i) {
            Rec& x = recs[i];
            if (v3) {
                uint16_t flags = rr.u16();
                if (flags) { rr.ok = false; return; }   // per-file encryption
                x.crc = rr.u32(); x.index = rr.u32(); x.size = rr.u32(); x.start = rr.u32(); x.nameIndex = rr.u16();
            } else {
                x.crc = rr.u32(); x.index = rr.u32(); x.size = rr.u32(); x.start = rr.u32(); x.nameIndex = rr.u32();
            }
        }
    };

    if (a == kV2Magic && b == kV2Id) {
        // v2: dataStart, nameCount, fileCount. v3: same plus nameTableSize. Try v2 first and check dataStart lines up.
        Reader save = r;
        uint32_t dataStart = r.u32(), nNames = r.u32(), nFiles = r.u32();
        if (uint64_t(nNames) * 2 + uint64_t(nFiles) * 20 > fileSize) return fail(error, "not a MEG archive (counts exceed file size)");
        bool good = r.ok && readNames(r, nNames, names);
        if (good) { readRecs(r, nFiles, false); good = r.ok && r.pos == dataStart; }
        if (good) version_ = 2;
        else {
            r = save;
            dataStart = r.u32(); nNames = r.u32(); nFiles = r.u32(); r.u32();   // name table size
            names.clear();
            if (!r.ok || !readNames(r, nNames, names)) return fail(error, "truncated v2/v3 MEG name table");
            readRecs(r, nFiles, true);
            if (!r.ok) return fail(error, "truncated or encrypted v3 MEG file table");
            version_ = 3;
        }
    } else {
        uint32_t nNames = a, nFiles = b;
        // Sanity bound: every name costs at least 2 bytes and every record 20.
        if (uint64_t(nNames) * 2 + uint64_t(nFiles) * 20 > fileSize) return fail(error, "not a MEG archive (counts exceed file size)");
        if (!readNames(r, nNames, names)) return fail(error, "truncated MEG name table");
        readRecs(r, nFiles, false);
        if (!r.ok) return fail(error, "truncated MEG file table");
        version_ = 1;
    }

    entries_.reserve(recs.size());
    for (const Rec& x : recs) {
        if (x.nameIndex >= names.size()) return fail(error, "MEG record references a missing file name");
        if (uint64_t(x.start) + x.size > fileSize) return fail(error, "MEG record points past the end of the archive: " + names[x.nameIndex]);
        MegEntry e;
        e.name = names[x.nameIndex];
        e.crc = x.crc; e.size = x.size; e.offset = x.start;
        std::string key = normalizePath(e.name);
        auto it = byName_.find(key);
        if (it == byName_.end()) byName_.emplace(std::move(key), uint32_t(entries_.size()));
        else it->second = uint32_t(entries_.size());   // duplicate inside one archive: the later record wins
        entries_.push_back(std::move(e));
    }
    return true;
}

bool MegArchive::open(const std::string& path, std::string* error) {
    path_ = path;
    memory_.clear();
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return fail(error, "cannot open " + path);
    file_.reset(f, [](void* p) { std::fclose(static_cast<FILE*>(p)); });
    std::fseek(f, 0, SEEK_END);
    long long fileSize = 0;
#ifdef _WIN32
    fileSize = _ftelli64(f);
#else
    fileSize = std::ftell(f);
#endif
    std::fseek(f, 0, SEEK_SET);
    // The table sits at the front. Read it incrementally: 64 KiB, grow until it parses (tables of big mods run to a few MiB).
    std::vector<uint8_t> head;
    size_t want = 1 << 16;
    for (;;) {
        size_t n = size_t(std::min<long long>(fileSize, (long long)want));
        head.resize(n);
        std::fseek(f, 0, SEEK_SET);
        if (std::fread(head.data(), 1, n, f) != n) return fail(error, "read error in " + path);
        std::string err;
        if (parse(head.data(), n, uint64_t(fileSize), &err)) return true;
        if ((long long)n >= fileSize || err.rfind("truncated", 0) != 0) return fail(error, path + ": " + err);
        want *= 4;
    }
}

bool MegArchive::openMemory(std::vector<uint8_t> data, std::string* error) {
    path_ = "<memory>";
    file_.reset();
    memory_ = std::move(data);
    return parse(memory_.data(), memory_.size(), memory_.size(), error);
}

const MegEntry* MegArchive::find(const std::string& normalizedName) const {
    auto it = byName_.find(normalizedName);
    return it == byName_.end() ? nullptr : &entries_[it->second];
}

bool MegArchive::read(const MegEntry& e, std::vector<uint8_t>& out) const {
    out.resize(e.size);
    if (!memory_.empty() || !file_) {
        if (e.offset + e.size > memory_.size()) return false;
        std::copy_n(memory_.data() + e.offset, e.size, out.data());
        return true;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    FILE* f = static_cast<FILE*>(file_.get());
#ifdef _WIN32
    if (_fseeki64(f, (long long)e.offset, SEEK_SET) != 0) return false;
#else
    if (std::fseek(f, long(e.offset), SEEK_SET) != 0) return false;
#endif
    return e.size == 0 || std::fread(out.data(), 1, e.size, f) == e.size;
}

std::vector<uint8_t> MegArchive::build(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files) {
    struct Item { std::string name; uint32_t crc; const std::vector<uint8_t>* data; };
    std::vector<Item> items;
    for (const auto& [name, data] : files) {
        std::string n = normalizePath(name);
        items.push_back({n, crc32(n), &data});
    }
    std::stable_sort(items.begin(), items.end(), [](const Item& x, const Item& y) { return x.crc < y.crc; });

    Writer w;
    w.u32(uint32_t(items.size())); w.u32(uint32_t(items.size()));
    for (const Item& it : items) { w.u16(uint16_t(it.name.size())); w.str(it.name); }
    size_t tableAt = w.buf.size();
    size_t dataStart = tableAt + items.size() * 20;
    w.buf.resize(dataStart);
    for (size_t i = 0; i < items.size(); ++i) {
        size_t start = w.buf.size();
        w.bytes(items[i].data->data(), items[i].data->size());
        size_t at = tableAt + i * 20;
        w.patch32(at, items[i].crc);
        w.patch32(at + 4, uint32_t(i));
        w.patch32(at + 8, uint32_t(items[i].data->size()));
        w.patch32(at + 12, uint32_t(start));
        w.patch32(at + 16, uint32_t(i));
    }
    return std::move(w.buf);
}

}  // namespace foundry::eaw
