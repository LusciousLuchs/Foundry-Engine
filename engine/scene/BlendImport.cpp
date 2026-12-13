#include "scene/BlendImport.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace foundry::scene {

namespace {

// Bump when the script or its settings change: every cached import is then re-exported once.
constexpr const char* kExportVersion = "foundry-blend-export 1";

constexpr const char* kExportScript = R"PY(# Written by Foundry (engine/scene/BlendImport.cpp). Exports the open .blend to glTF binary.
#   blender -b file.blend -P this.py -- out.glb [ObjectOrCollection]
import bpy, sys

args = sys.argv[sys.argv.index("--") + 1:]
out = args[0]
target = args[1] if len(args) > 1 else ""

for o in bpy.context.view_layer.objects:
    o.select_set(False)

opts = dict(filepath=out, export_format='GLB', export_apply=True, export_yup=True, export_animations=True,
            export_skins=True, export_morph=True, export_cameras=False, export_lights=False, export_extras=False)

if target:
    root = bpy.data.objects.get(target)
    if root is not None:
        objs = [root] + list(root.children_recursive)
        if root.parent is None:
            root.location = (0.0, 0.0, 0.0)
        else:
            m = root.matrix_world.copy()
            m.translation = (0.0, 0.0, 0.0)
            root.matrix_world = m
    else:
        coll = bpy.data.collections.get(target)
        if coll is None:
            print("FOUNDRY_ERROR: no object or collection named '%s'" % target)
            sys.exit(3)
        objs = list(coll.all_objects)
    selected = 0
    for o in objs:
        try:
            o.hide_set(False)
            o.select_set(True)
            selected += 1
        except RuntimeError:
            pass   # not in the view layer (excluded collection)
    if selected == 0:
        print("FOUNDRY_ERROR: '%s' has nothing that can be exported" % target)
        sys.exit(4)
    opts['use_selection'] = True
else:
    opts['use_visible'] = True

bpy.ops.export_scene.gltf(**opts)
print("FOUNDRY_OK")
)PY";

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

void splitPart(const std::string& path, std::string& file, std::string& part) {
    const size_t at = lower(path).find(".blend#");
    if (at == std::string::npos) { file = path; part.clear(); return; }
    file = path.substr(0, at + 6);
    part = path.substr(at + 7);
}

std::string safeName(std::string s) {
    for (char& c : s)
        if (c == '\\' || c == '/' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' || c < 32) c = '_';
    return s;
}

std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool writeFile(const fs::path& p, const std::string& s) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << s;
    return bool(f);
}

std::string stampFor(const fs::path& blend, const std::string& part) {
    std::error_code ec;
    const auto t = fs::last_write_time(blend, ec).time_since_epoch().count();
    const auto size = fs::file_size(blend, ec);
    std::ostringstream ss;
    ss << kExportVersion << '\n' << part << '\n' << size << '\n' << static_cast<long long>(t) << '\n';
    return ss.str();
}

// Runs exe with args, stdout+stderr to `log`. Returns the exit code, or -1 if it could not start / timed out.
int runProcess(const std::string& exe, const std::vector<std::string>& args, const fs::path& log, int timeoutSeconds, std::string& error) {
#ifdef _WIN32
    auto wide = [](const std::string& s) {
        std::wstring w(size_t(MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0)), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), int(w.size()));
        if (!w.empty()) w.pop_back();
        return w;
    };
    auto quote = [](const std::wstring& a) {   // CommandLineToArgvW rules
        std::wstring q = L"\"";
        size_t bs = 0;
        for (wchar_t c : a) {
            if (c == L'\\') { ++bs; continue; }
            if (c == L'"') q.append(bs * 2 + 1, L'\\'); else q.append(bs, L'\\');
            bs = 0;
            q += c;
        }
        q.append(bs * 2, L'\\');
        return q + L"\"";
    };
    std::wstring cmd = quote(wide(exe));
    for (const std::string& a : args) cmd += L" " + quote(wide(a));
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE out = CreateFileW(log.wstring().c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    if (out != INVALID_HANDLE_VALUE) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = si.hStdError = out;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    }
    PROCESS_INFORMATION pi{};
    BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    if (!ok) { error = "could not start Blender (" + exe + "), error " + std::to_string(GetLastError()); return -1; }
    DWORD w = WaitForSingleObject(pi.hProcess, timeoutSeconds > 0 ? DWORD(timeoutSeconds) * 1000 : INFINITE);
    DWORD code = DWORD(-1);
    if (w == WAIT_TIMEOUT) { TerminateProcess(pi.hProcess, 1); error = "Blender timed out"; }
    else GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return w == WAIT_TIMEOUT ? -1 : int(code);
#else
    pid_t pid = fork();
    if (pid < 0) { error = "fork failed"; return -1; }
    if (pid == 0) {
        int fd = open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); close(fd); }
        std::vector<char*> argv;
        argv.push_back(const_cast<char*>(exe.c_str()));
        for (const std::string& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        execvp(exe.c_str(), argv.data());
        _exit(127);
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeoutSeconds > 0 ? timeoutSeconds : 1 << 30);
    int status = 0;
    for (;;) {
        pid_t r = waitpid(pid, &status, WNOHANG);
        if (r == pid) break;
        if (r < 0) { error = "waitpid failed"; return -1; }
        if (std::chrono::steady_clock::now() > deadline) { kill(pid, SIGKILL); waitpid(pid, &status, 0); error = "Blender timed out"; return -1; }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    if (WIFEXITED(status)) {
        if (WEXITSTATUS(status) == 127) error = "could not start Blender (" + exe + ")";
        return WEXITSTATUS(status);
    }
    error = "Blender crashed";
    return -1;
#endif
}

bool isFile(const fs::path& p) { std::error_code ec; return fs::is_regular_file(p, ec); }

// Highest-versioned "<dir>/<sub>/<exe>" among subfolders (e.g. Blender 4.2, Blender 4.5).
std::string newestIn(const fs::path& dir, const char* exe) {
    std::error_code ec;
    std::vector<fs::path> found;
    for (auto& e : fs::directory_iterator(dir, ec))
        if (isFile(e.path() / exe)) found.push_back(e.path() / exe);
    if (found.empty()) return {};
    auto version = [](const fs::path& p) {   // "Blender 4.10" > "Blender 4.2"
        std::vector<int> v; int cur = -1;
        for (char c : p.parent_path().filename().string()) {
            if (c >= '0' && c <= '9') cur = (cur < 0 ? 0 : cur * 10) + (c - '0');
            else if (cur >= 0) { v.push_back(cur); cur = -1; }
        }
        if (cur >= 0) v.push_back(cur);
        return v;
    };
    return std::max_element(found.begin(), found.end(), [&](const fs::path& a, const fs::path& b) { return version(a) < version(b); })->string();
}

} // namespace

bool isBlendPath(const std::string& path) {
    std::string file, part;
    splitPart(path, file, part);
    return lower(fs::path(file).extension().string()) == ".blend";
}

std::string findBlender() {
    if (const char* env = std::getenv("FOUNDRY_BLENDER"); env && *env && isFile(env)) return env;
#ifdef _WIN32
    const char* names[] = {"blender.exe"};
    const char sep = ';';
#else
    const char* names[] = {"blender"};
    const char sep = ':';
#endif
    if (const char* path = std::getenv("PATH")) {
        std::string p = path;
        size_t start = 0;
        while (start <= p.size()) {
            size_t end = p.find(sep, start);
            if (end == std::string::npos) end = p.size();
            const std::string dir = p.substr(start, end - start);
            for (const char* n : names)
                if (!dir.empty() && isFile(fs::path(dir) / n)) return (fs::path(dir) / n).string();
            start = end + 1;
        }
    }
#ifdef _WIN32
    for (const char* var : {"ProgramW6432", "ProgramFiles", "ProgramFiles(x86)"})
        if (const char* pf = std::getenv(var)) {
            std::string s = newestIn(fs::path(pf) / "Blender Foundation", "blender.exe");
            if (!s.empty()) return s;
            fs::path steam = fs::path(pf) / "Steam" / "steamapps" / "common" / "Blender" / "blender.exe";
            if (isFile(steam)) return steam.string();
        }
    for (const char* p : {"C:\\Program Files\\Blender Foundation"}) {
        std::string s = newestIn(p, "blender.exe");
        if (!s.empty()) return s;
    }
#else
    for (const char* p : {"/usr/bin/blender", "/usr/local/bin/blender", "/snap/bin/blender"})
        if (isFile(p)) return p;
    std::string s = newestIn("/opt", "blender");
    if (!s.empty()) return s;
#endif
    return {};
}

bool importBlend(const std::string& path, std::string& glbPath, std::string& error, const BlendImportOptions& opt) {
    std::string file, part;
    splitPart(path, file, part);
    if (lower(fs::path(file).extension().string()) != ".blend") { glbPath = path; return true; }
    const fs::path blend = fs::absolute(fs::path(file));
    if (!isFile(blend)) { error = "no such file: " + file; return false; }

    std::error_code ec;
    fs::path cacheDir = blend.parent_path() / ".foundry_import";
    fs::create_directories(cacheDir, ec);
    if (ec) { cacheDir = fs::temp_directory_path(ec) / "foundry_import"; fs::create_directories(cacheDir, ec); }
    const std::string base = safeName(blend.stem().string() + (part.empty() ? "" : "." + part));
    const fs::path glb = cacheDir / (base + ".glb"), stampPath = cacheDir / (base + ".stamp"), log = cacheDir / (base + ".log");
    const std::string stamp = stampFor(blend, part);
    if (!opt.force && isFile(glb) && readFile(stampPath) == stamp) { glbPath = glb.string(); return true; }

    const std::string blender = opt.blender.empty() ? findBlender() : opt.blender;
    if (blender.empty()) {
        if (isFile(glb)) {   // stale but usable: better than nothing
            std::fprintf(stderr, "WARNING: BLEND: Blender not found, using the previous import of %s\n", path.c_str());
            glbPath = glb.string();
            return true;
        }
        error = "importing " + path + " needs Blender: install it (4.2 LTS or newer) or set FOUNDRY_BLENDER to blender.exe";
        return false;
    }
    const fs::path script = cacheDir / "foundry_export_gltf.py";
    if (readFile(script) != kExportScript && !writeFile(script, kExportScript)) { error = "cannot write " + script.string(); return false; }
    const fs::path tmp = cacheDir / (base + ".tmp.glb");
    fs::remove(tmp, ec);
    std::vector<std::string> args = {"-b", blend.string(), "--factory-startup", "--python-exit-code", "2", "-P", script.string(), "--", tmp.string()};
    if (!part.empty()) args.push_back(part);
    std::fprintf(stderr, "INFO: BLEND: exporting %s with %s\n", path.c_str(), blender.c_str());
    const auto t0 = std::chrono::steady_clock::now();
    std::string runErr;
    const int code = runProcess(blender, args, log, opt.timeoutSeconds, runErr);
    if (code != 0 || !isFile(tmp)) {
        std::string out = readFile(log);
        const size_t e = out.find("FOUNDRY_ERROR: ");
        error = "Blender could not export " + path + ": ";
        if (e != std::string::npos) error += out.substr(e + 15, out.find('\n', e) - e - 15);
        else if (!runErr.empty()) error += runErr;
        else error += "exit code " + std::to_string(code) + " (see " + log.string() + ")";
        return false;
    }
    fs::rename(tmp, glb, ec);
    if (ec) { fs::remove(glb, ec); fs::rename(tmp, glb, ec); }
    if (ec) { error = "cannot write " + glb.string(); return false; }
    writeFile(stampPath, stamp);
    std::fprintf(stderr, "INFO: BLEND: %s -> %s (%.1f s)\n", path.c_str(), glb.string().c_str(),
                 std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    glbPath = glb.string();
    return true;
}

} // namespace foundry::scene
