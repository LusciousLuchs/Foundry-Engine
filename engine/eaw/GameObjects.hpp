#pragma once
// Game object types from Data\XML\GameObjectFiles.xml (units, structures, hardpoints, projectiles, planets, ...).
// Each listed file holds elements like <SpaceUnit Name="..."> whose child elements are properties.
// <Variant_Of_Existing_Type>Base</Variant_Of_Existing_Type> inherits every property of Base; the variant's own tags
// override. Files are parsed in parallel (the game itself does this serially, which is a large part of the load time
// of XML-heavy mods).
#include "eaw/Xml.hpp"
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace foundry::eaw {

class FileSystem;

struct GameObjectType {
    std::string name;
    std::string category;                   // element tag: SpaceUnit, Squadron, GroundInfantry, HardPoint, ...
    std::string file;                       // file it came from
    const XmlNode* node = nullptr;
    std::string baseName;                   // Variant_Of_Existing_Type, empty if none
    const GameObjectType* base = nullptr;   // resolved variant base

    const XmlNode* property(std::string_view tag) const;   // own value first, then the variant chain; last occurrence wins
    std::string_view get(std::string_view tag, std::string_view fallback = {}) const;
    float getFloat(std::string_view tag, float fallback = 0) const;
    std::vector<std::pair<std::string, std::string>> resolvedProperties() const;   // flattened, sorted by tag
};

class GameObjectDb {
public:
    struct Report {
        size_t files = 0, objects = 0, xmlNodes = 0;
        std::vector<std::string> missingFiles, duplicates, unresolvedVariants, xmlWarnings;
        double readSeconds = 0, parseSeconds = 0, resolveSeconds = 0;
        int threads = 1;
    };

    // threads <= 0: hardware concurrency.
    bool load(const FileSystem& fs, std::string_view listFile = "Data\\XML\\GameObjectFiles.xml", int threads = 0);
    const GameObjectType* find(std::string_view name) const;        // case-insensitive
    const std::vector<std::unique_ptr<GameObjectType>>& all() const { return types_; }
    const Report& report() const { return report_; }

    // The model a type uses in a given mode ("Space", "Land", "Galactic"), as a VFS path, or empty.
    static std::string modelPath(const GameObjectType& t, std::string_view mode = "Space");

private:
    std::vector<std::unique_ptr<XmlDocument>> docs_;
    std::vector<std::unique_ptr<GameObjectType>> types_;
    std::unordered_map<std::string, GameObjectType*> byName_;
    Report report_;
};

}  // namespace foundry::eaw
