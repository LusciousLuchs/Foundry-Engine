#include "eaw/GameObjects.hpp"
#include "eaw/Common.hpp"
#include "eaw/FileSystem.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <map>
#include <thread>

namespace foundry::eaw {

using Clock = std::chrono::steady_clock;
static double secs(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double>(b - a).count(); }

const XmlNode* GameObjectType::property(std::string_view tag) const {
    int depth = 0;
    for (const GameObjectType* t = this; t && depth < 64; t = t->base, ++depth) {
        const XmlNode* found = nullptr;
        for (const XmlNode* c : t->node->children) if (iequals(c->name, tag)) found = c;
        if (found) return found;
    }
    return nullptr;
}

std::string_view GameObjectType::get(std::string_view tag, std::string_view fallback) const {
    const XmlNode* n = property(tag);
    return n ? std::string_view(n->text) : fallback;
}

float GameObjectType::getFloat(std::string_view tag, float fallback) const {
    const XmlNode* n = property(tag);
    if (!n) return fallback;
    char* end = nullptr;
    float v = std::strtof(n->text.c_str(), &end);
    return end == n->text.c_str() ? fallback : v;
}

std::vector<std::pair<std::string, std::string>> GameObjectType::resolvedProperties() const {
    std::vector<const GameObjectType*> chain;
    for (const GameObjectType* t = this; t && chain.size() < 64; t = t->base) chain.push_back(t);
    std::map<std::string, std::pair<std::string, std::string>> props;   // upper tag -> (tag, value)
    for (auto it = chain.rbegin(); it != chain.rend(); ++it)
        for (const XmlNode* c : (*it)->node->children) props[toUpper(c->name)] = {c->name, c->text};
    std::vector<std::pair<std::string, std::string>> r;
    for (auto& [k, v] : props) r.push_back(v);
    return r;
}

bool GameObjectDb::load(const FileSystem& fs, std::string_view listFile, int threads) {
    docs_.clear(); types_.clear(); byName_.clear(); report_ = {};
    auto t0 = Clock::now();
    std::vector<uint8_t> bytes;
    XmlDocument list;
    if (!fs.read(listFile, bytes) || !list.parse(xmlTextFromBytes(bytes)) || !list.root()) {
        report_.missingFiles.push_back(std::string(listFile));
        return false;
    }
    std::string dir;
    if (size_t s = normalizePath(listFile).find_last_of('\\'); s != std::string::npos) dir = normalizePath(listFile).substr(0, s + 1);
    std::vector<std::string> files;
    for (const XmlNode* f : list.root()->childrenNamed("File")) if (!trim(f->text).empty()) files.push_back(std::string(trim(f->text)));

    // Read + parse in parallel; merge in list order so "later file wins" stays deterministic.
    if (threads <= 0) threads = int(std::max(1u, std::thread::hardware_concurrency()));
    threads = std::min<int>(threads, int(std::max<size_t>(1, files.size())));
    report_.threads = threads;
    docs_.resize(files.size());
    std::vector<char> found(files.size(), 0);
    std::atomic<size_t> next{0};
    std::atomic<int64_t> readNs{0};
    auto worker = [&] {
        std::vector<uint8_t> buf;
        for (size_t i; (i = next.fetch_add(1)) < files.size();) {
            auto r0 = Clock::now();
            std::string path = dir + files[i];
            bool ok = fs.read(path, buf);
            readNs += std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - r0).count();
            if (!ok) continue;
            found[i] = 1;
            auto doc = std::make_unique<XmlDocument>();
            doc->parse(xmlTextFromBytes(buf));
            docs_[i] = std::move(doc);
        }
    };
    std::vector<std::thread> pool;
    for (int t = 1; t < threads; ++t) pool.emplace_back(worker);
    worker();
    for (auto& t : pool) t.join();
    auto t1 = Clock::now();
    report_.readSeconds = double(readNs.load()) / 1e9 / threads;   // approximate wall share
    report_.parseSeconds = secs(t0, t1) - report_.readSeconds;

    for (size_t i = 0; i < files.size(); ++i) {
        if (!found[i]) { report_.missingFiles.push_back(dir + files[i]); continue; }
        ++report_.files;
        const XmlDocument& d = *docs_[i];
        report_.xmlNodes += d.nodeCount();
        for (const std::string& w : d.warnings()) if (report_.xmlWarnings.size() < 500) report_.xmlWarnings.push_back(files[i] + ": " + w);
        for (const XmlNode* root : d.roots()) {
            for (const XmlNode* obj : root->children) {
                const std::string* name = obj->attr("Name");
                if (!name || name->empty()) continue;
                auto t = std::make_unique<GameObjectType>();
                t->name = *name;
                t->category = obj->name;
                t->file = files[i];
                t->node = obj;
                t->baseName = std::string(trim(obj->childText("Variant_Of_Existing_Type")));
                std::string key = toUpper(*name);
                auto it = byName_.find(key);
                if (it != byName_.end()) {
                    report_.duplicates.push_back(*name + " (" + it->second->file + " replaced by " + files[i] + ")");
                    it->second = t.get();
                } else byName_.emplace(std::move(key), t.get());
                types_.push_back(std::move(t));
            }
        }
    }
    // Drop replaced duplicates so all() lists each name once.
    types_.erase(std::remove_if(types_.begin(), types_.end(), [&](const auto& t) { return byName_[toUpper(t->name)] != t.get(); }), types_.end());

    auto t2 = Clock::now();
    for (auto& t : types_) {
        if (t->baseName.empty()) continue;
        auto it = byName_.find(toUpper(t->baseName));
        if (it == byName_.end() || it->second == t.get()) { report_.unresolvedVariants.push_back(t->name + " -> " + t->baseName); continue; }
        t->base = it->second;
    }
    // Break inheritance cycles (a -> b -> a) so lookups terminate.
    for (auto& t : types_) {
        int steps = 0;
        for (const GameObjectType* p = t->base; p && steps < 256; p = p->base, ++steps)
            if (p == t.get()) { report_.unresolvedVariants.push_back(t->name + " (inheritance cycle)"); t->base = nullptr; break; }
    }
    report_.resolveSeconds = secs(t2, Clock::now());
    report_.objects = types_.size();
    return true;
}

const GameObjectType* GameObjectDb::find(std::string_view name) const {
    auto it = byName_.find(toUpper(name));
    return it == byName_.end() ? nullptr : it->second;
}

std::string GameObjectDb::modelPath(const GameObjectType& t, std::string_view mode) {
    std::string tag = std::string(mode) + "_Model_Name";
    std::string_view m = trim(t.get(tag));
    if (m.empty()) m = trim(t.get("Space_Model_Name"));
    if (m.empty()) m = trim(t.get("Land_Model_Name"));
    if (m.empty()) m = trim(t.get("Galactic_Model_Name"));
    if (m.empty()) return {};
    return "Data\\Art\\Models\\" + std::string(m);
}

}  // namespace foundry::eaw
