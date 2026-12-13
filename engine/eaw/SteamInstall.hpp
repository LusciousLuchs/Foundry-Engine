#pragma once
// Locating and verifying the player's Steam copy of Star Wars: Empire at War (Gold Pack, Steam app 32470).
//
// The engine ships no game content. All game data comes from the player's own Steam install, and nothing is mounted
// until that install passes these checks:
//   1. Steam is found (Windows registry, default paths, or a path the player gives) and one of its libraries holds
//      steamapps\appmanifest_32470.acf, which Steam writes for an installed app; it must name app 32470 and say
//      the install is complete (StateFlags bit 4).
//   2. The install folder holds both games' data: GameData\Data\MegaFiles.xml (EaW) and corruption\Data\MegaFiles.xml
//      (Forces of Corruption).
//   3. Every archive those MegaFiles.xml list exists and its file table reads correctly, and the core files the
//      engine needs (GameObjectFiles.xml, a MasterTextFile) are present.
// This proves an intact, Steam-managed install is on disk. It is not DRM: the only check Steam itself guarantees is
// its API running as app 32470, which is the publisher's app ID and not ours to use. A copy-protection scheme is
// deliberately out of scope; the point is that the engine runs from the files Steam installed for the player.
#include "eaw/FileSystem.hpp"
#include <string>
#include <string_view>
#include <vector>

namespace foundry::eaw {

// Valve KeyValues text ("VDF"): "key" "value" pairs and "key" { ... } blocks, // comments, \\ \" \n escapes.
struct VdfNode {
    std::string key, value;
    std::vector<VdfNode> children;
    const VdfNode* find(std::string_view k) const;           // case-insensitive, direct children
    std::string_view get(std::string_view k) const;           // value of a direct child, empty if absent
};
bool parseVdf(std::string_view text, VdfNode& root, std::string* error = nullptr);

constexpr const char* kEawAppId = "32470";

struct SteamGame {
    std::string library;      // the steamapps folder holding the manifest
    std::string installDir;   // <library>\common\<installdir>
    std::string gameData;     // installDir\GameData   (Empire at War)
    std::string corruption;   // installDir\corruption (Forces of Corruption)
    std::string buildId, name;
    std::vector<std::string> searched;   // where we looked, for the error report
    std::vector<std::string> problems;   // empty = verified
    bool found() const { return !installDir.empty(); }
    bool verified() const { return found() && problems.empty(); }
    std::string report() const;          // human-readable summary
    std::string workshopPath(const std::string& itemId) const;   // <library>\workshop\content\32470\<id>
    std::string modPath(const std::string& modDir) const;        // MODPATH-style: relative to corruption\ unless absolute
};

// Candidate Steam roots: registry (Windows), then default install paths. Used when the player gives none.
std::vector<std::string> defaultSteamRoots();
// hint: a Steam root, a library root, or a steamapps folder; empty = defaultSteamRoots().
SteamGame locateEmpireAtWar(const std::string& hint = {});
// Steps 2 and 3 above; fills `fs` with GameData then corruption when it passes (problems are appended to `game`).
bool verifyAndMount(SteamGame& game, FileSystem& fs);

// What a player asks to run: an optional Steam folder, then mods in load order (later wins), each either a Steam
// Workshop item id (--workshop) or a folder (--mod; relative paths are relative to corruption\, like MODPATH).
struct LaunchRequest {
    std::string steamHint;
    struct Mod { bool workshop; std::string value; };
    std::vector<Mod> mods;
};
// Locate + verify the Steam install, mount EaW, FoC, then the mods. On failure `message` explains what to fix.
bool mountGame(const LaunchRequest& req, FileSystem& fs, SteamGame& game, std::string& message);

}  // namespace foundry::eaw
