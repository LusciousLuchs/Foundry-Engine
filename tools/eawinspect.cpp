// eawinspect: look inside an Empire at War / Forces of Corruption install and its mods through Foundry's data layer.
//
//   eawinspect [mount options] <command> [args]
//
// Game data always comes from the player's Steam install of Empire at War (app 32470), which is located and
// verified first (see engine/eaw/SteamInstall.hpp); then EaW, FoC and any mods are mounted in that order.
//   --steam <dir>           Steam folder, library or steamapps folder (default: found via the registry / default paths)
//   --workshop <id>         mount a Steam Workshop mod (e.g. Thrawn's Revenge), repeatable, in load order
//   --mod <dir>             mount a mod folder; relative paths are relative to corruption\ (like MODPATH=Mods\X)
//   --threads <n>           worker threads for objects/verify (default: all cores)
//
// Commands:
//   steam                       where the install is and whether it passes verification
//   mounts                      roots, archives, file counts, mount log
//   ls <pattern>                list files ('*' and '?' wildcards), e.g. ls "Data\Art\Models\*ISD*"
//   which <path>                every copy of a file, highest priority first
//   cat <path>                  write a file to stdout
//   extract <pattern> <outdir>  copy matching files out of the VFS
//   objects [pattern]           load GameObjectFiles.xml; print the load report and matching type names
//   object <name>               one type: inheritance chain and resolved properties
//   text <key|pattern> [lang]   look up strings in MasterTextFile_<lang>.dat (default English)
//   model <path>                dump an .alo: bones, meshes, materials, proxies
//   verify [pattern]            parse every XML/ALO/DDS/DAT (or those matching) and report failures + timings
//
// MEG tools (no mount needed):
//   meg list <file.meg>
//   meg extract <file.meg> <outdir>
//   meg pack <out.meg> <dir>     archive every file under <dir>; names are paths relative to <dir>
#include "eaw/Alo.hpp"
#include "eaw/Common.hpp"
#include "eaw/Dds.hpp"
#include "eaw/FileSystem.hpp"
#include "eaw/GameObjects.hpp"
#include "eaw/Meg.hpp"
#include "eaw/SteamInstall.hpp"
#include "eaw/TextDb.hpp"
#include "eaw/Xml.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <thread>

using namespace foundry::eaw;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

static int usage() {
    std::fprintf(stderr,
                 "usage: eawinspect [--steam <dir>] [--workshop <id>]... [--mod <dir>]... [--threads n] <command> [args]\n"
                 "commands: steam | mounts | ls <pattern> | which <path> | cat <path> | extract <pattern> <outdir> | objects [pattern]\n"
                 "          object <name> | text <key|pattern> [lang] | model <path> | verify [pattern]\n"
                 "          meg list <file.meg> | meg extract <file.meg> <outdir> | meg pack <out.meg> <dir>\n");
    return 2;
}

static fs::path outPath(const fs::path& dir, const std::string& vfsName) {
    std::string rel = vfsName;
    std::replace(rel.begin(), rel.end(), '\\', '/');
    return dir / fs::path(rel);
}

static bool saveTo(const fs::path& p, const std::vector<uint8_t>& data) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    return writeFile(p.string(), data.data(), data.size());
}

static int megCommand(int argc, char** argv, int i) {
    if (i >= argc) return usage();
    std::string sub = argv[i++];
    if (sub == "pack") {
        if (i + 1 >= argc) return usage();
        std::string out = argv[i], dir = argv[i + 1];
        std::vector<std::pair<std::string, std::vector<uint8_t>>> files;
        std::error_code ec;
        for (auto& e : fs::recursive_directory_iterator(dir, ec)) {
            if (!e.is_regular_file()) continue;
            std::vector<uint8_t> b;
            if (!readFile(e.path().string(), b)) { std::fprintf(stderr, "cannot read %s\n", e.path().string().c_str()); return 1; }
            files.emplace_back(fs::relative(e.path(), dir).generic_string(), std::move(b));
        }
        std::vector<uint8_t> meg = MegArchive::build(files);
        if (!writeFile(out, meg.data(), meg.size())) { std::fprintf(stderr, "cannot write %s\n", out.c_str()); return 1; }
        std::printf("packed %zu files into %s (%zu bytes)\n", files.size(), out.c_str(), meg.size());
        return 0;
    }
    if (i >= argc) return usage();
    MegArchive meg;
    std::string err;
    if (!meg.open(argv[i], &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
    if (sub == "list") {
        std::printf("MEG v%d, %zu files\n", meg.version(), meg.entries().size());
        for (const MegEntry& e : meg.entries()) std::printf("%10u  %08X  %s\n", e.size, e.crc, e.name.c_str());
        return 0;
    }
    if (sub == "extract" && i + 1 < argc) {
        std::vector<uint8_t> b;
        for (const MegEntry& e : meg.entries()) {
            if (!meg.read(e, b) || !saveTo(outPath(argv[i + 1], e.name), b)) { std::fprintf(stderr, "failed: %s\n", e.name.c_str()); return 1; }
        }
        std::printf("extracted %zu files\n", meg.entries().size());
        return 0;
    }
    return usage();
}

static void printReport(const GameObjectDb& db) {
    const auto& r = db.report();
    std::printf("GameObjectFiles: %zu files, %zu object types, %zu XML nodes, %d threads\n", r.files, r.objects, r.xmlNodes, r.threads);
    std::printf("  time: read+parse %.3fs, resolve variants %.3fs\n", r.readSeconds + r.parseSeconds, r.resolveSeconds);
    auto section = [](const char* title, const std::vector<std::string>& v, size_t max) {
        if (v.empty()) return;
        std::printf("  %s: %zu\n", title, v.size());
        for (size_t k = 0; k < v.size() && k < max; ++k) std::printf("    %s\n", v[k].c_str());
        if (v.size() > max) std::printf("    ... %zu more\n", v.size() - max);
    };
    section("missing files", r.missingFiles, 20);
    section("unresolved variants", r.unresolvedVariants, 20);
    section("duplicate names (later definition used)", r.duplicates, 10);
    section("XML warnings", r.xmlWarnings, 10);
}

static int verify(const FileSystem& vfs, const std::string& pattern, int threads) {
    std::vector<std::string> all = vfs.list(pattern.empty() ? "*" : pattern);
    std::vector<std::string> files;
    for (const std::string& f : all) {
        std::string ext = toUpper(f.substr(f.find_last_of('.') == std::string::npos ? f.size() : f.find_last_of('.')));
        if (ext == ".XML" || ext == ".ALO" || ext == ".DDS" || ext == ".DAT") files.push_back(f);
    }
    struct Kind { std::atomic<size_t> ok{0}, failed{0}, warned{0}; std::atomic<uint64_t> bytes{0}, ns{0}; };
    Kind xml, alo, dds, dat;
    std::atomic<size_t> tris{0}, unknownChunks{0};
    std::mutex outMutex;
    std::vector<std::string> failures, warnings;
    std::atomic<size_t> next{0};
    auto t0 = Clock::now();
    auto work = [&] {
        std::vector<uint8_t> b;
        for (size_t i; (i = next.fetch_add(1)) < files.size();) {
            const std::string& f = files[i];
            std::string ext = toUpper(f.substr(f.find_last_of('.')));
            Kind& k = ext == ".XML" ? xml : ext == ".ALO" ? alo : ext == ".DDS" ? dds : dat;
            auto s = Clock::now();
            std::string err, warn;
            bool ok = vfs.read(f, b);
            if (!ok) err = "read failed";
            else if (&k == &xml) {
                XmlDocument d;
                ok = d.parse(xmlTextFromBytes(b));
                if (!ok) err = "no XML element";
                else if (!d.warnings().empty()) warn = d.warnings()[0] + (d.warnings().size() > 1 ? " (+" + std::to_string(d.warnings().size() - 1) + ")" : "");
            } else if (&k == &alo) {
                AloModel m;
                ok = parseAlo(b, m, &err);
                if (ok) {
                    tris += m.triangleCount();
                    unknownChunks += m.unknownChunks;
                    std::vector<std::string> real;
                    for (auto& w : m.warnings) if (w.rfind("skipped chunk", 0) != 0) real.push_back(w);
                    if (!real.empty()) warn = real[0];
                }
            } else if (&k == &dds) {
                DdsImage img;
                ok = parseDds(b, img, &err);
            } else {
                TextDb t;
                ok = t.parse(b, &err);
            }
            k.ns += uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - s).count());
            k.bytes += b.size();
            (ok ? k.ok : k.failed)++;
            if (ok && !warn.empty()) k.warned++;
            if (!ok || !warn.empty()) {
                std::lock_guard<std::mutex> lock(outMutex);
                (ok ? warnings : failures).push_back(f + ": " + (ok ? warn : err));
            }
        }
    };
    std::vector<std::thread> pool;
    for (int t = 1; t < threads; ++t) pool.emplace_back(work);
    work();
    for (auto& t : pool) t.join();
    double wall = std::chrono::duration<double>(Clock::now() - t0).count();
    std::sort(failures.begin(), failures.end());
    std::sort(warnings.begin(), warnings.end());
    auto line = [](const char* name, const Kind& k) {
        std::printf("  %-4s %7zu ok %5zu failed %5zu with warnings  %8.1f MiB  %7.3fs cpu\n", name, k.ok.load(), k.failed.load(), k.warned.load(),
                    double(k.bytes.load()) / 1048576.0, double(k.ns.load()) / 1e9);
    };
    std::printf("verified %zu files in %.3fs wall (%d threads)\n", files.size(), wall, threads);
    line("XML", xml); line("ALO", alo); line("DDS", dds); line("DAT", dat);
    std::printf("  ALO triangles: %zu, skipped (unhandled) ALO chunks: %zu\n", tris.load(), unknownChunks.load());
    for (size_t k = 0; k < failures.size() && k < 50; ++k) std::printf("FAIL %s\n", failures[k].c_str());
    if (failures.size() > 50) std::printf("... %zu more failures\n", failures.size() - 50);
    for (size_t k = 0; k < warnings.size() && k < 30; ++k) std::printf("WARN %s\n", warnings[k].c_str());
    if (warnings.size() > 30) std::printf("... %zu more warnings\n", warnings.size() - 30);
    return failures.empty() ? 0 : 1;
}

int main(int argc, char** argv) {
    LaunchRequest req;
    int threads = int(std::max(1u, std::thread::hardware_concurrency()));
    int i = 1;
    for (; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--steam" && i + 1 < argc) req.steamHint = argv[++i];
        else if (a == "--workshop" && i + 1 < argc) req.mods.push_back({true, argv[++i]});
        else if (a == "--mod" && i + 1 < argc) req.mods.push_back({false, argv[++i]});
        else if (a == "--threads" && i + 1 < argc) threads = std::max(1, std::atoi(argv[++i]));
        else if (a == "-h" || a == "--help") { usage(); return 0; }
        else break;
    }
    if (i >= argc) return usage();
    std::string cmd = argv[i++];
    if (cmd == "meg") return megCommand(argc, argv, i);

    FileSystem vfs;
    SteamGame game;
    std::string message;
    bool mounted = mountGame(req, vfs, game, message);
    if (cmd == "steam") { std::printf("%s", (mounted ? game.report() : message).c_str()); return mounted ? 0 : 1; }
    if (!mounted) { std::fprintf(stderr, "%s", message.c_str()); return 1; }

    if (cmd == "mounts") {
        for (const std::string& r : vfs.roots()) std::printf("root  %s\n", r.c_str());
        const auto& s = vfs.stats();
        std::printf("%zu MEG archives (%zu entries), %zu loose files, %zu unique paths, mounted in %.3fs\n", s.megArchives, s.megEntries,
                    s.looseFiles, s.uniquePaths, s.mountSeconds);
        for (const std::string& l : vfs.log()) std::printf("note  %s\n", l.c_str());
        return 0;
    }
    if (cmd == "ls" && i < argc) {
        for (const std::string& f : vfs.list(argv[i])) std::printf("%s\n", f.c_str());
        return 0;
    }
    if (cmd == "which" && i < argc) {
        auto w = vfs.which(argv[i]);
        if (w.empty()) { std::printf("not found\n"); return 1; }
        for (size_t k = 0; k < w.size(); ++k) std::printf("%s %s\n", k ? "  shadowed:" : "used:", w[k].c_str());
        return 0;
    }
    if (cmd == "cat" && i < argc) {
        std::vector<uint8_t> b;
        if (!vfs.read(argv[i], b)) { std::fprintf(stderr, "not found: %s\n", argv[i]); return 1; }
        std::fwrite(b.data(), 1, b.size(), stdout);
        return 0;
    }
    if (cmd == "extract" && i + 1 < argc) {
        std::vector<uint8_t> b;
        size_t n = 0;
        for (const std::string& f : vfs.list(argv[i])) {
            if (!vfs.read(f, b) || !saveTo(outPath(argv[i + 1], f), b)) { std::fprintf(stderr, "failed: %s\n", f.c_str()); return 1; }
            ++n;
        }
        std::printf("extracted %zu files\n", n);
        return 0;
    }
    if (cmd == "objects" || cmd == "object") {
        GameObjectDb db;
        if (!db.load(vfs, "Data\\XML\\GameObjectFiles.xml", threads)) { std::fprintf(stderr, "cannot read Data\\XML\\GameObjectFiles.xml\n"); return 1; }
        if (cmd == "objects") {
            printReport(db);
            if (i < argc) {
                std::string pat = toUpper(argv[i]);
                for (const auto& t : db.all())
                    if (wildcardMatch(pat, toUpper(t->name))) std::printf("%-40s %-20s %s\n", t->name.c_str(), t->category.c_str(), t->file.c_str());
            }
            return 0;
        }
        if (i >= argc) return usage();
        const GameObjectType* t = db.find(argv[i]);
        if (!t) { std::fprintf(stderr, "no object type named %s\n", argv[i]); return 1; }
        std::printf("%s <%s> from %s line %d\n", t->name.c_str(), t->category.c_str(), t->file.c_str(), t->node->line);
        for (const GameObjectType* b = t->base; b; b = b->base) std::printf("  variant of %s (%s)\n", b->name.c_str(), b->file.c_str());
        if (!t->baseName.empty() && !t->base) std::printf("  variant of %s (UNRESOLVED)\n", t->baseName.c_str());
        for (const auto& [k, v] : t->resolvedProperties()) std::printf("  %-40s %s\n", k.c_str(), v.c_str());
        return 0;
    }
    if (cmd == "text" && i < argc) {
        std::string lang = i + 1 < argc ? argv[i + 1] : "English";
        std::vector<uint8_t> b;
        std::string path = "Data\\Text\\MasterTextFile_" + lang + ".dat";
        TextDb t;
        std::string err;
        if (!vfs.read(path, b) || !t.parse(b, &err)) { std::fprintf(stderr, "cannot read %s %s\n", path.c_str(), err.c_str()); return 1; }
        std::string pat = toUpper(argv[i]);
        size_t n = 0;
        for (const auto& [k, v] : t.entries())
            if (wildcardMatch(pat, toUpper(k))) { std::printf("%s = %s\n", k.c_str(), v.c_str()); ++n; }
        if (!n) std::printf("no match among %zu strings\n", t.size());
        return 0;
    }
    if (cmd == "model" && i < argc) {
        std::vector<uint8_t> b;
        std::string path = argv[i];
        if (!vfs.exists(path)) path = "Data\\Art\\Models\\" + path;
        if (!vfs.read(path, b)) { std::fprintf(stderr, "not found: %s\n", argv[i]); return 1; }
        AloModel m;
        std::string err;
        if (!parseAlo(b, m, &err)) { std::fprintf(stderr, "%s\n", err.c_str()); return 1; }
        std::printf("%s: %zu bones, %zu meshes, %zu lights, %zu proxies, %zu triangles, %zu vertices%s\n", vfs.describe(path).c_str(),
                    m.bones.size(), m.meshes.size(), m.lights.size(), m.proxies.size(), m.triangleCount(), m.vertexCount(),
                    m.isParticleSystem ? " (particle system)" : "");
        for (size_t k = 0; k < m.bones.size(); ++k) {
            const auto& bn = m.bones[k];
            std::printf("  bone %3zu %-32s parent %3d  pos %.2f %.2f %.2f%s\n", k, bn.name.c_str(), bn.parent, bn.world[3], bn.world[7], bn.world[11],
                        bn.visible ? "" : " (hidden)");
        }
        for (const auto& mesh : m.meshes) {
            std::printf("  mesh %-32s bone %3d%s%s\n", mesh.name.c_str(), mesh.bone, mesh.hidden ? " hidden" : "", mesh.collision ? " collision" : "");
            for (const auto& sm : mesh.subMeshes) {
                std::printf("    %-24s %-20s %6zu verts %6zu tris  stride %u  tex %s\n", sm.material.shader.c_str(), sm.vertexFormat.c_str(),
                            sm.vertices.size(), sm.indices.size() / 3, sm.vertexStride, sm.material.baseTexture().c_str());
            }
        }
        for (const auto& p : m.proxies) std::printf("  proxy %-30s bone %d%s\n", p.name.c_str(), p.bone, p.hidden ? " hidden" : "");
        for (const auto& w : m.warnings) std::printf("  warning: %s\n", w.c_str());
        return 0;
    }
    if (cmd == "verify") return verify(vfs, i < argc ? argv[i] : "", threads);
    return usage();
}
