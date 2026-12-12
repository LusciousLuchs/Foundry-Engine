#pragma once
// MEG ("Mega file") archives: the containers Empire at War / Forces of Corruption ship their data in.
//
// Version 1 (EaW, FoC, and what mod tools produce):
//   u32 nameCount, u32 fileCount
//   nameCount x { u16 length, char[length] }               file names, e.g. "DATA\XML\UNITS.XML"
//   fileCount x { u32 crc, u32 index, u32 size, u32 start, u32 nameIndex }   sorted by crc
// Version 2/3 (later Petroglyph games) add a header { u32 0xFFFFFFFF, f32 0.99, u32 dataStart, ... }; they are
// read when unencrypted. Encrypted v3 archives are rejected with an error.
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace foundry::eaw {

struct MegEntry {
    std::string name;      // as stored (game style: upper case, backslashes)
    uint32_t crc = 0;
    uint32_t size = 0;
    uint64_t offset = 0;   // absolute offset in the .meg
};

class MegArchive {
public:
    // Reads only the header and file table; data is read on demand.
    bool open(const std::string& path, std::string* error = nullptr);
    const std::string& path() const { return path_; }
    int version() const { return version_; }
    const std::vector<MegEntry>& entries() const { return entries_; }
    const MegEntry* find(const std::string& normalizedName) const;
    bool read(const MegEntry& e, std::vector<uint8_t>& out) const;   // thread-safe

    // Builds a version-1 archive in memory. Names are normalised; records are CRC-sorted like the game's tools.
    static std::vector<uint8_t> build(const std::vector<std::pair<std::string, std::vector<uint8_t>>>& files);
    // Parses an archive held in memory (used by tests and by archives nested in other containers).
    bool openMemory(std::vector<uint8_t> data, std::string* error = nullptr);

private:
    bool parse(const uint8_t* data, size_t size, uint64_t fileSize, std::string* error);
    std::string path_;
    int version_ = 0;
    std::vector<MegEntry> entries_;
    std::unordered_map<std::string, uint32_t> byName_;
    std::vector<uint8_t> memory_;                 // set for openMemory()
    mutable std::mutex mutex_;
    mutable std::shared_ptr<void> file_;           // FILE*, opened lazily
};

}  // namespace foundry::eaw
