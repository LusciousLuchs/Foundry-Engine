#include "eaw/SteamInstall.hpp"
#include "eaw/Common.hpp"
#include "eaw/Xml.hpp"
#include <cstdlib>
#include <filesystem>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace foundry::eaw {

const VdfNode* VdfNode::find(std::string_view k) const {
    for (const VdfNode& c : children) if (iequals(c.key, k)) return &c;
    return nullptr;
}
std::string_view VdfNode::get(std::string_view k) const {
    const VdfNode* n = find(k);
    return n ? std::string_view(n->value) : std::string_view();
}

bool parseVdf(std::string_view s, VdfNode& root, std::string* error) {
    root = {};
    size_t i = 0;
    auto fail = [&](const std::string& m) { if (error) *error = m; return false; };
    auto skipWs = [&] {
        for (;;) {
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
            if (i + 1 < s.size() && s[i] == '/' && s[i + 1] == '/') { while (i < s.size() && s[i] != '\n') ++i; continue; }
            return;
        }
    };
    auto token = [&](std::string& out) -> bool {   // quoted (with escapes) or bare word
        out.clear();
        if (i >= s.size()) return false;
        if (s[i] == '"') {
            for (++i; i < s.size() && s[i] != '"'; ++i) {
                if (s[i] == '\\' && i + 1 < s.size()) {
                    char e = s[++i];
                    out.push_back(e == 'n' ? '\n' : e == 't' ? '\t' : e);
                } else out.push_back(s[i]);
            }
            if (i >= s.size()) return false;
            ++i;
            return true;
        }
        while (i < s.size() && s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n' && s[i] != '{' && s[i] != '}' && s[i] != '"') out.push_back(s[i++]);
        return !out.empty();
    };
    std::vector<VdfNode*> stack{&root};
    while (true) {
        skipWs();
        if (i >= s.size()) break;
        if (s[i] == '}') {
            if (stack.size() == 1) return fail("unbalanced '}'");
            stack.pop_back(); ++i; continue;
        }
        VdfNode n;
        if (!token(n.key)) return fail("bad key");
        skipWs();
        if (i < s.size() && s[i] == '{') {
            ++i;
            stack.back()->children.push_back(std::move(n));
            stack.push_back(&stack.back()->children.back());
            if (stack.size() > 64) return fail("nesting too deep");
            continue;
        }
        if (!token(n.value)) return fail("missing value for \"" + n.key + "\"");
        stack.back()->children.push_back(std::move(n));
    }
    if (stack.size() != 1) return fail("unterminated block");
    return true;
}

static bool readText(const fs::path& p, std::string& out) {
    std::vector<uint8_t> b;
    if (!readFile(p.string(), b)) return false;
    out.assign(b.begin(), b.end());
    return true;
}

#ifdef _WIN32
static std::string regString(HKEY root, const char* key, const char* value) {
    char buf[1024];
    DWORD size = sizeof buf;
    if (RegGetValueA(root, key, value, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS) return {};
    return std::string(buf);
}
#endif

std::vector<std::string> defaultSteamRoots() {
    std::vector<std::string> r;
#ifdef _WIN32
    for (std::string p : {regString(HKEY_CURRENT_USER, "Software\\Valve\\Steam", "SteamPath"),
                          regString(HKEY_LOCAL_MACHINE, "SOFTWARE\\WOW6432Node\\Valve\\Steam", "InstallPath"),
                          regString(HKEY_LOCAL_MACHINE, "SOFTWARE\\Valve\\Steam", "InstallPath")})
        if (!p.empty()) r.push_back(p);
    r.push_back("C:\\Program Files (x86)\\Steam");
    r.push_back("C:\\Program Files\\Steam");
#else
    if (const char* home = std::getenv("HOME")) {
        r.push_back(std::string(home) + "/.local/share/Steam");
        r.push_back(std::string(home) + "/.steam/steam");
    }
#endif
    return r;
}

// steamapps folders reachable from a hint: the folder itself, <hint>\steamapps, and every library that
// <steamapps>\libraryfolders.vdf lists.
static std::vector<fs::path> librariesFrom(const fs::path& hint) {
    std::vector<fs::path> libs;
    std::error_code ec;
    fs::path sa = iequals(hint.filename().string(), "steamapps") ? hint : hint / "steamapps";
    if (!fs::is_directory(sa, ec)) return libs;
    libs.push_back(sa);
    std::string text;
    VdfNode root;
    if (readText(sa / "libraryfolders.vdf", text) && parseVdf(text, root)) {
        const VdfNode* lf = root.find("libraryfolders");
        if (!lf) lf = root.find("LibraryFolders");
        if (lf)
            for (const VdfNode& c : lf->children) {
                std::string path = c.children.empty() ? c.value : std::string(c.get("path"));   // old format: "1" "D:\\Lib"
                if (path.empty()) continue;
                fs::path lib = fs::path(path) / "steamapps";
                if (fs::is_directory(lib, ec)) libs.push_back(lib);
            }
    }
    return libs;
}

SteamGame locateEmpireAtWar(const std::string& hint) {
    SteamGame g;
    std::vector<std::string> roots = hint.empty() ? defaultSteamRoots() : std::vector<std::string>{hint};
    std::vector<fs::path> libs;
    for (const std::string& r : roots) for (fs::path& l : librariesFrom(r)) libs.push_back(std::move(l));
    for (const std::string& r : roots) g.searched.push_back(r);
    std::error_code ec;
    for (const fs::path& lib : libs) {
        fs::path acf = lib / (std::string("appmanifest_") + kEawAppId + ".acf");
        std::string text;
        if (!readText(acf, text)) continue;
        VdfNode root;
        std::string err;
        g.library = lib.string();
        if (!parseVdf(text, root, &err)) { g.problems.push_back(acf.string() + ": cannot parse (" + err + ")"); return g; }
        const VdfNode* st = root.find("AppState");
        if (!st || st->get("appid") != kEawAppId) { g.problems.push_back(acf.string() + ": not the manifest of app 32470"); return g; }
        g.name = std::string(st->get("name"));
        g.buildId = std::string(st->get("buildid"));
        std::string installdir(st->get("installdir"));
        if (installdir.empty()) { g.problems.push_back(acf.string() + ": no installdir"); return g; }
        unsigned long flags = std::strtoul(std::string(st->get("StateFlags")).c_str(), nullptr, 10);
        if (!(flags & 4)) g.problems.push_back("Steam reports the install as incomplete (StateFlags " + std::string(st->get("StateFlags")) +
                                               "); let Steam finish installing or verify the game files");
        fs::path dir = lib / "common" / installdir;
        g.installDir = dir.string();
        g.gameData = (dir / "GameData").string();
        g.corruption = (dir / "corruption").string();
        if (!fs::is_directory(dir, ec)) g.problems.push_back("install folder missing: " + dir.string());
        return g;
    }
    g.problems.push_back("Star Wars: Empire at War (Steam app 32470) is not installed in any Steam library found. "
                         "Install it from Steam, or pass the Steam folder with --steam <path>.");
    return g;
}

bool verifyAndMount(SteamGame& g, FileSystem& vfs) {
    if (!g.found()) return false;
    std::error_code ec;
    for (const std::string& root : {g.gameData, g.corruption}) {
        fs::path list = fs::path(root) / "Data" / "MegaFiles.xml";
        if (!fs::is_regular_file(list, ec)) { g.problems.push_back("missing " + list.string()); continue; }
        size_t logBefore = vfs.log().size(), megsBefore = vfs.stats().megArchives;
        std::string err;
        if (!vfs.mount(root, &err)) { g.problems.push_back(err); continue; }
        for (size_t k = logBefore; k < vfs.log().size(); ++k) g.problems.push_back(vfs.log()[k]);   // missing or unreadable archives
        if (vfs.stats().megArchives == megsBefore) g.problems.push_back(list.string() + " lists no readable archives");
    }
    if (g.problems.empty()) {
        if (!vfs.exists("Data\\XML\\GameObjectFiles.xml")) g.problems.push_back("game data lacks Data\\XML\\GameObjectFiles.xml");
        if (vfs.list("DATA\\TEXT\\MASTERTEXTFILE_*.DAT").empty()) g.problems.push_back("game data lacks Data\\Text\\MasterTextFile_*.dat");
    }
    return g.problems.empty();
}

bool mountGame(const LaunchRequest& req, FileSystem& vfs, SteamGame& game, std::string& message) {
    game = locateEmpireAtWar(req.steamHint);
    if (!game.found() || !game.problems.empty() || !verifyAndMount(game, vfs)) {
        message = game.report() + "The engine runs only from a complete Steam install of Star Wars: Empire at War (Gold Pack).\n";
        return false;
    }
    std::error_code ec;
    for (const LaunchRequest::Mod& m : req.mods) {
        std::string dir = m.workshop ? game.workshopPath(m.value) : game.modPath(m.value);
        if (!fs::is_directory(dir, ec)) {
            message = std::string(m.workshop ? "workshop item " + m.value + " is not downloaded: " : "mod folder not found: ") + dir + "\n";
            return false;
        }
        std::string err;
        if (!vfs.mount(dir, &err)) { message = err + "\n"; return false; }
    }
    return true;
}

std::string SteamGame::report() const {
    std::string r;
    if (found()) {
        r += "Steam app 32470" + (name.empty() ? std::string() : " (" + name + ")") + (buildId.empty() ? "" : ", build " + buildId) + "\n";
        r += "  library:     " + library + "\n  install:     " + installDir + "\n";
    } else {
        r += "Empire at War not found. Searched:\n";
        for (const std::string& s : searched) r += "  " + s + "\n";
    }
    if (problems.empty() && found()) r += "  verified: yes\n";
    for (const std::string& p : problems) r += "  problem: " + p + "\n";
    return r;
}

std::string SteamGame::workshopPath(const std::string& id) const {
    return (fs::path(library) / "workshop" / "content" / kEawAppId / id).string();
}

std::string SteamGame::modPath(const std::string& mod) const {
    fs::path p(mod);
    if (p.is_absolute()) return p.string();
    return (fs::path(corruption) / p).string();   // like the game's MODPATH=Mods\Name, relative to the FoC folder
}

}  // namespace foundry::eaw
