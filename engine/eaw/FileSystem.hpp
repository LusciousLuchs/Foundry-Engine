#pragma once
// Layered virtual file system over game and mod directories, like the game's own:
//
//   mount("…/GameData")                      base EaW (FoC falls back to it)
//   mount("…/corruption")                    Forces of Corruption
//   mount("…/workshop/content/32470/<id>")   a mod (e.g. Thrawn's Revenge); mods mount last
//
// A root is the directory that contains "Data". Each mount loads the MEGs listed in that root's
// Data\MegaFiles.xml (a listed MEG is looked up in that root first, then in earlier roots) and indexes every
// loose file under the root. Priority, highest first:
//   last root's loose files > last root's MEGs (later-listed MEG wins) > previous root's loose files > ...
// Paths are case-insensitive and use the game's form ("Data\Art\Models\x.alo" == "DATA/ART/MODELS/X.ALO").
#include "eaw/Meg.hpp"
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace foundry::eaw {

class FileSystem {
public:
    struct Stats { size_t looseFiles = 0, megArchives = 0, megEntries = 0, uniquePaths = 0; double mountSeconds = 0; };

    bool mount(const std::string& rootDir, std::string* error = nullptr);
    void mountArchive(std::shared_ptr<MegArchive> meg);   // extra archive at top priority (tests, tools)

    bool exists(std::string_view path) const;
    bool read(std::string_view path, std::vector<uint8_t>& out) const;   // thread-safe
    std::string describe(std::string_view path) const;                    // where the winning copy lives
    std::vector<std::string> which(std::string_view path) const;          // every copy, highest priority first
    std::vector<std::string> list(std::string_view pattern) const;        // wildcard ('*', '?'), case-insensitive, sorted

    const Stats& stats() const { return stats_; }
    const std::vector<std::string>& log() const { return log_; }          // mount messages (missing MEGs, ...)
    const std::vector<std::string>& roots() const { return roots_; }

private:
    struct Layer {
        std::string label;
        std::shared_ptr<MegArchive> meg;                                  // set for MEG layers
        std::unordered_map<std::string, std::string> loose;               // key -> absolute path, for loose layers
    };
    struct Hit { uint32_t layer; const MegEntry* entry; const std::string* path; };
    void addLayer(Layer layer);
    bool readHit(const Hit& h, std::vector<uint8_t>& out) const;

    std::vector<std::string> roots_;
    std::vector<std::unique_ptr<Layer>> layers_;
    std::unordered_map<std::string, Hit> index_;
    std::unordered_map<std::string, bool> loadedMegs_;   // absolute path (lower-case) -> loaded
    std::vector<std::string> log_;
    Stats stats_;
};

bool wildcardMatch(std::string_view pattern, std::string_view text);   // both already normalised

// Data roots of a Steam install, in mount order: GameData (EaW), corruption (FoC), then the workshop mod if given.
// steamapps is the library's "steamapps" folder; workshopId is the mod's workshop item (app 32470).
std::vector<std::string> steamRoots(const std::string& steamapps, const std::string& workshopId = {});

}  // namespace foundry::eaw
