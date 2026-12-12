#include "eaw/FileSystem.hpp"
#include "eaw/Common.hpp"
#include "eaw/Xml.hpp"
#include <algorithm>
#include <chrono>
#include <filesystem>

namespace fs = std::filesystem;

namespace foundry::eaw {

bool wildcardMatch(std::string_view p, std::string_view t) {
    size_t pi = 0, ti = 0, star = std::string_view::npos, mark = 0;
    while (ti < t.size()) {
        if (pi < p.size() && (p[pi] == '?' || p[pi] == t[ti])) { ++pi; ++ti; }
        else if (pi < p.size() && p[pi] == '*') { star = pi++; mark = ti; }
        else if (star != std::string_view::npos) { pi = star + 1; ti = ++mark; }
        else return false;
    }
    while (pi < p.size() && p[pi] == '*') ++pi;
    return pi == p.size();
}

std::vector<std::string> steamRoots(const std::string& steamapps, const std::string& workshopId) {
    fs::path game = fs::path(steamapps) / "common" / "Star Wars Empire at War";
    std::vector<std::string> r = {(game / "GameData").string(), (game / "corruption").string()};
    if (!workshopId.empty()) r.push_back((fs::path(steamapps) / "workshop" / "content" / "32470" / workshopId).string());
    return r;
}

void FileSystem::addLayer(Layer layer) {
    uint32_t id = uint32_t(layers_.size());
    layers_.push_back(std::make_unique<Layer>(std::move(layer)));
    Layer& L = *layers_.back();
    if (L.meg) {
        for (const MegEntry& e : L.meg->entries()) index_[normalizePath(e.name)] = Hit{id, &e, nullptr};
        stats_.megArchives++;
        stats_.megEntries += L.meg->entries().size();
    } else {
        for (const auto& [key, abs] : L.loose) index_[key] = Hit{id, nullptr, &abs};
        stats_.looseFiles += L.loose.size();
    }
    stats_.uniquePaths = index_.size();
}

void FileSystem::mountArchive(std::shared_ptr<MegArchive> meg) {
    Layer l;
    l.label = meg->path();
    l.meg = std::move(meg);
    addLayer(std::move(l));
}

bool FileSystem::mount(const std::string& rootDir, std::string* error) {
    auto t0 = std::chrono::steady_clock::now();
    std::error_code ec;
    fs::path root = fs::path(rootDir);
    if (!fs::is_directory(root, ec)) { if (error) *error = "not a directory: " + rootDir; return false; }
    roots_.push_back(root.string());

    // 1. Index loose files (one directory walk; lookups are then hash hits, not stat calls).
    Layer loose;
    loose.label = root.string() + " (loose files)";
    for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec)) continue;
        std::string rel = fs::relative(it->path(), root, ec).generic_string();
        if (ec) continue;
        loose.loose.emplace(normalizePath(rel), it->path().string());
    }

    // 2. MEGs listed in this root's Data\MegaFiles.xml, resolved against this root, then earlier roots.
    std::string megList;
    if (auto it = loose.loose.find("DATA\\MEGAFILES.XML"); it != loose.loose.end()) megList = it->second;
    if (!megList.empty()) {
        std::vector<uint8_t> bytes;
        XmlDocument doc;
        if (!readFile(megList, bytes) || !doc.parse(xmlTextFromBytes(bytes)) || !doc.root()) {
            log_.push_back("cannot parse " + megList);
        } else {
            for (const XmlNode* f : doc.root()->childrenNamed("File")) {
                std::string key = normalizePath(f->text);
                std::string found;
                if (auto it = loose.loose.find(key); it != loose.loose.end()) found = it->second;
                for (size_t i = layers_.size(); found.empty() && i-- > 0;)   // earlier roots, most recent first
                    if (!layers_[i]->meg) if (auto it = layers_[i]->loose.find(key); it != layers_[i]->loose.end()) found = it->second;
                if (found.empty()) { log_.push_back("MegaFiles.xml lists missing archive " + std::string(f->text)); continue; }
                std::string id = toLower(fs::weakly_canonical(found, ec).string());
                if (loadedMegs_.count(id)) continue;   // a mod's MegaFiles.xml usually repeats the base game's archives
                auto meg = std::make_shared<MegArchive>();
                std::string err;
                if (!meg->open(found, &err)) { log_.push_back(err); continue; }
                loadedMegs_[id] = true;
                mountArchive(std::move(meg));
            }
        }
    }
    addLayer(std::move(loose));
    stats_.mountSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return true;
}

bool FileSystem::exists(std::string_view path) const { return index_.count(normalizePath(path)) != 0; }

bool FileSystem::readHit(const Hit& h, std::vector<uint8_t>& out) const {
    if (h.entry) return layers_[h.layer]->meg->read(*h.entry, out);
    return readFile(*h.path, out);
}

bool FileSystem::read(std::string_view path, std::vector<uint8_t>& out) const {
    auto it = index_.find(normalizePath(path));
    if (it == index_.end()) return false;
    return readHit(it->second, out);
}

std::string FileSystem::describe(std::string_view path) const {
    auto it = index_.find(normalizePath(path));
    if (it == index_.end()) return "(not found)";
    const Hit& h = it->second;
    return h.entry ? layers_[h.layer]->meg->path() + " : " + h.entry->name : *h.path;
}

std::vector<std::string> FileSystem::which(std::string_view path) const {
    std::string key = normalizePath(path);
    std::vector<std::string> r;
    for (size_t i = layers_.size(); i-- > 0;) {
        const Layer& L = *layers_[i];
        if (L.meg) { if (const MegEntry* e = L.meg->find(key)) r.push_back(L.meg->path() + " : " + e->name); }
        else if (auto it = L.loose.find(key); it != L.loose.end()) r.push_back(it->second);
    }
    return r;
}

std::vector<std::string> FileSystem::list(std::string_view pattern) const {
    std::string p = normalizePath(pattern);
    std::vector<std::string> r;
    for (const auto& [k, h] : index_) if (wildcardMatch(p, k)) r.push_back(k);
    std::sort(r.begin(), r.end());
    return r;
}

}  // namespace foundry::eaw
