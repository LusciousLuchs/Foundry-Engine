#pragma once
// Localised string tables (Data\Text\MasterTextFile_<Language>.dat).
//   u32 count
//   count x { u32 crc32(key), u32 valueLength (UTF-16 code units), u32 keyLength (bytes) }
//   values: UTF-16LE, back to back, in record order
//   keys:   ASCII, back to back, in record order
// The master text file is sorted by CRC; the credits file is not. Both are read the same way.
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace foundry::eaw {

class TextDb {
public:
    bool parse(const std::vector<uint8_t>& bytes, std::string* error = nullptr);
    const std::string* find(std::string_view key) const;          // UTF-8 value; key is case-insensitive
    std::string get(std::string_view key) const;                   // value, or the key itself when missing (as the game shows it)
    size_t size() const { return byKey_.size(); }
    const std::vector<std::pair<std::string, std::string>>& entries() const { return entries_; }

    static std::vector<uint8_t> build(const std::vector<std::pair<std::string, std::u16string>>& entries);   // CRC-sorted

private:
    std::vector<std::pair<std::string, std::string>> entries_;
    std::unordered_map<std::string, uint32_t> byKey_;   // upper-case key -> entries_ index
};

std::string utf16ToUtf8(const char16_t* s, size_t n);

}  // namespace foundry::eaw
