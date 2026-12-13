// eaw_fixture <dir> [--bulk N]: writes a stand-in Steam library laid out like a real Empire at War install, for testing
// the Steam verification, the tools and the viewer without the game. Nothing in it comes from the game; the ship is a
// few boxes. Point the tools at it with --steam <dir>.
//
//   <dir>/steamapps/appmanifest_32470.acf                      what Steam writes for an installed app
//   <dir>/steamapps/common/Star Wars Empire at War/GameData/Data/
//       MegaFiles.xml, Fixture.meg (XML, model, strings), Art/Textures/*.dds (loose; the model asks for ".tga")
//   <dir>/steamapps/common/Star Wars Empire at War/corruption/Data/
//       MegaFiles.xml, FoC.meg (a GameObjectFiles.xml that adds a FoC unit file)
//   <dir>/steamapps/workshop/content/32470/1000000001/Data/XML/  a workshop mod adding one unit (--workshop 1000000001)
#include "eaw/Alo.hpp"
#include "eaw/Common.hpp"
#include "eaw/Meg.hpp"
#include "eaw/TextDb.hpp"
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <filesystem>

using namespace foundry::eaw;
namespace fs = std::filesystem;

namespace {
// Axis-aligned box (game coordinates: X forward, Y left, Z up) as 12 triangles with face normals and 0..1 UVs.
void addBox(AloSubMesh& sm, float cx, float cy, float cz, float sx, float sy, float sz, float uvScale) {
    const float n[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const auto& f : n) {
        // Two in-plane axes u, v with u x v == normal (counter-clockwise seen from outside).
        float u[3], v[3];
        if (f[0] != 0) { u[0] = 0; u[1] = f[0]; u[2] = 0; v[0] = 0; v[1] = 0; v[2] = 1; }
        else if (f[1] != 0) { u[0] = -f[1]; u[1] = 0; u[2] = 0; v[0] = 0; v[1] = 0; v[2] = 1; }
        else { u[0] = 1; u[1] = 0; u[2] = 0; v[0] = 0; v[1] = f[2]; v[2] = 0; }
        uint16_t base = uint16_t(sm.vertices.size());
        const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        for (const auto& c : corners) {
            AloVertex vx;
            float half[3] = {sx / 2, sy / 2, sz / 2};
            float p[3] = {cx, cy, cz};
            for (int k = 0; k < 3; ++k) p[k] += (f[k] + c[0] * u[k] + c[1] * v[k]) * half[k];
            for (int k = 0; k < 3; ++k) { vx.pos[k] = p[k]; vx.normal[k] = f[k]; }
            float du = std::fabs(u[0]) * sx + std::fabs(u[1]) * sy + std::fabs(u[2]) * sz;
            float dv = std::fabs(v[0]) * sx + std::fabs(v[1]) * sy + std::fabs(v[2]) * sz;
            vx.uv[0] = (c[0] * 0.5f + 0.5f) * du * uvScale;
            vx.uv[1] = (c[1] * 0.5f + 0.5f) * dv * uvScale;
            sm.vertices.push_back(vx);
        }
        for (uint16_t i : {0, 1, 2, 0, 2, 3}) sm.indices.push_back(uint16_t(base + i));
    }
}

AloSubMesh material(const char* shader, const char* tex) {
    AloSubMesh sm;
    sm.material.shader = shader;
    AloParam p;
    p.type = AloParam::Texture; p.name = "BaseTexture"; p.texture = tex;
    sm.material.params.push_back(p);
    return sm;
}

std::vector<uint8_t> ddsHeader(int w, int h, bool dxt1) {
    Writer d;
    d.u32(0x20534444u); d.u32(124); d.u32(dxt1 ? 0x81007 : 0x100F); d.u32(uint32_t(h)); d.u32(uint32_t(w));
    d.u32(dxt1 ? uint32_t(w * h / 2) : uint32_t(w * 4)); d.u32(0); d.u32(1);
    for (int i = 0; i < 11; ++i) d.u32(0);
    d.u32(32);
    if (dxt1) { d.u32(0x4); d.u32(0x31545844u); for (int i = 0; i < 5; ++i) d.u32(0); }
    else { d.u32(0x41); d.u32(0); d.u32(32); d.u32(0x00FF0000); d.u32(0x0000FF00); d.u32(0x000000FF); d.u32(0xFF000000); }
    d.u32(0x1000); for (int i = 0; i < 4; ++i) d.u32(0);
    return d.buf;
}

// Hull panels: grey plates with darker seams; alpha marks a stripe that takes the faction colour.
std::vector<uint8_t> hullTexture() {
    const int W = 128, H = 128;
    Writer d;
    d.buf = ddsHeader(W, H, false);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x) {
            bool seam = (x % 32 == 0) || (y % 32 == 0);
            int plate = ((x / 32) * 7 + (y / 32) * 13) % 5;
            uint8_t g = uint8_t(seam ? 70 : 150 + plate * 12);
            bool stripe = (y % 64) >= 40 && (y % 64) < 52;
            uint8_t a = stripe ? 255 : 0;
            d.u8(g); d.u8(g); d.u8(uint8_t(g + 6)); d.u8(a);   // B G R A
        }
    return d.buf;
}

std::vector<uint8_t> glowTexture() {
    const int W = 16, H = 16;
    Writer d;
    d.buf = ddsHeader(W, H, true);
    for (int b = 0; b < (W / 4) * (H / 4); ++b) { d.u16(0x5DFF); d.u16(0x5DFF); d.u32(0); }   // RGB565 light blue
    return d.buf;
}

AloModel ship() {
    AloModel m;
    AloBone root; root.name = "Root";
    AloBone engine; engine.name = "HP_Engine"; engine.parent = 0; engine.local = {1, 0, 0, -9.7f, 0, 1, 0, 0, 0, 0, 1, 0.5f};
    AloBone t1; t1.name = "HP_Turret_01"; t1.parent = 0; t1.local = {1, 0, 0, 3, 0, 1, 0, 1.5f, 0, 0, 1, 2.2f};
    AloBone t2; t2.name = "HP_Turret_02"; t2.parent = 0; t2.local = {1, 0, 0, 3, 0, 1, 0, -1.5f, 0, 0, 1, 2.2f};
    m.bones = {root, engine, t1, t2};

    AloMesh hull; hull.name = "Hull"; hull.bone = 0;
    AloSubMesh hs = material("MeshBumpColorize.fx", "Fixture_Hull.tga");
    addBox(hs, 0, 0, 0, 16, 5, 2.5f, 0.12f);         // main hull
    addBox(hs, 6, 0, 0, 6, 3, 1.6f, 0.12f);          // prow
    addBox(hs, -3, 0, 2.2f, 4, 2, 2, 0.12f);         // command tower
    addBox(hs, -6, 3.4f, 0, 7, 1.8f, 1.8f, 0.12f);   // engine pods
    addBox(hs, -6, -3.4f, 0, 7, 1.8f, 1.8f, 0.12f);
    hull.subMeshes.push_back(hs);
    hull.bboxMin[0] = -9.5f; hull.bboxMin[1] = -4.3f; hull.bboxMin[2] = -1.25f;
    hull.bboxMax[0] = 9; hull.bboxMax[1] = 4.3f; hull.bboxMax[2] = 3.2f;

    AloMesh glow; glow.name = "Engine_Glow"; glow.bone = 1;
    AloSubMesh gs = material("MeshAdditive.fx", "Fixture_Glow.tga");
    addBox(gs, 0, 3.4f, -0.5f, 0.3f, 1.4f, 1.4f, 1);
    addBox(gs, 0, -3.4f, -0.5f, 0.3f, 1.4f, 1.4f, 1);
    glow.subMeshes.push_back(gs);

    AloMesh shadow; shadow.name = "Shadow"; shadow.bone = 0;   // shadow volumes are not drawn as geometry
    AloSubMesh ss = material("MeshShadowVolume.fx", "");
    addBox(ss, 0, 0, 0, 16, 5, 2.5f, 1);
    shadow.subMeshes.push_back(ss);

    AloMesh shield; shield.name = "Shield"; shield.bone = 0; shield.hidden = true;
    AloSubMesh sh = material("MeshAdditive.fx", "Fixture_Glow.tga");
    addBox(sh, 0, 0, 0, 22, 10, 6, 1);
    shield.subMeshes.push_back(sh);

    m.meshes = {hull, glow, shadow, shield};
    m.proxies = {{"p_engine_trail", 1, false, false}, {"p_hardpoint_turret", 2, false, false}};
    return m;
}

bool put(const fs::path& p, const std::vector<uint8_t>& b) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    if (!writeFile(p.string(), b.data(), b.size())) { std::fprintf(stderr, "cannot write %s\n", p.string().c_str()); return false; }
    return true;
}
std::vector<uint8_t> text(const std::string& s) { return {s.begin(), s.end()}; }
}  // namespace

// --bulk N: N extra XML files of 100 object types each (a third of them variants of a type in an earlier file), listed
// in GameObjectFiles.xml, as loose files. Used to measure object loading at the scale of a large mod.
std::vector<uint8_t> bulkFile(int f) {
    std::string x = "<?xml version=\"1.0\"?>\n<SpaceUnits>\n";
    for (int k = 0; k < 100; ++k) {
        char name[64];
        std::snprintf(name, sizeof name, "Bulk_%04d_%03d", f, k);
        x += std::string("  <SpaceUnit Name=\"") + name + "\">\n";
        if (k % 3 == 1 && f > 0) {
            char base[64];
            std::snprintf(base, sizeof base, "Bulk_%04d_%03d", f - 1, k);
            x += std::string("    <Variant_Of_Existing_Type>") + base + "</Variant_Of_Existing_Type>\n";
        }
        // ~40 properties per type, roughly what large mods carry for a ship
        for (int p = 0; p < 40; ++p) {
            char line[160];
            std::snprintf(line, sizeof line, "    <Property_%02d>%d, %d.%d, Some_Value_%d</Property_%02d>\n", p, f * 100 + k, p, k, p * 7, p);
            x += line;
        }
        x += "    <Space_Model_Name>Fixture_Frigate.alo</Space_Model_Name>\n  </SpaceUnit>\n";
    }
    x += "</SpaceUnits>\n";
    return text(x);
}

int main(int argc, char** argv) {
    if (argc < 2) { std::fprintf(stderr, "usage: eaw_fixture <output dir> [--bulk <files>]\n"); return 2; }
    fs::path dir = argv[1];
    int bulk = (argc >= 4 && std::string(argv[2]) == "--bulk") ? std::atoi(argv[3]) : 0;
    std::string units =
        "<?xml version=\"1.0\"?>\n<SpaceUnits>\n"
        "  <SpaceUnit Name=\"Fixture_Frigate\">\n"
        "    <Text_ID>TEXT_FIXTURE_FRIGATE</Text_ID>\n"
        "    <Space_Model_Name>Fixture_Frigate.alo</Space_Model_Name>\n"
        "    <Tactical_Health>1200</Tactical_Health>\n    <Max_Speed>2.5</Max_Speed>\n"
        "  </SpaceUnit>\n"
        "  <SpaceUnit Name=\"Fixture_Frigate_Veteran\">\n"
        "    <Variant_Of_Existing_Type>Fixture_Frigate</Variant_Of_Existing_Type>\n"
        "    <Tactical_Health>1800</Tactical_Health>\n"
        "  </SpaceUnit>\n"
        "  <SpaceUnit Name=\"Fixture_Missing_Model\">\n"
        "    <Space_Model_Name>Not_Here.alo</Space_Model_Name>\n"
        "  </SpaceUnit>\n"
        "</SpaceUnits>\n";
    const fs::path lib = dir / "steamapps";
    const fs::path game = lib / "common" / "Star Wars Empire at War";
    const fs::path eaw = game / "GameData" / "Data", foc = game / "corruption" / "Data";
    const fs::path mod = lib / "workshop" / "content" / "32470" / "1000000001" / "Data";
    std::vector<uint8_t> meg = MegArchive::build({
        {"Data\\XML\\GameObjectFiles.xml", text("<Game_Object_Files>\n  <File>Fixture_Units.xml</File>\n</Game_Object_Files>\n")},
        {"Data\\XML\\Fixture_Units.xml", text(units)},
        {"Data\\Art\\Models\\Fixture_Frigate.alo", buildAlo(ship())},
        {"Data\\Text\\MasterTextFile_English.dat", TextDb::build({{"TEXT_FIXTURE_FRIGATE", u"Fixture Frigate"}})},
    });
    const std::string focFiles = "  <File>Fixture_Units.xml</File>\n  <File>Fixture_FoC_Units.xml</File>\n";
    std::vector<uint8_t> focMeg = MegArchive::build({
        {"Data\\XML\\GameObjectFiles.xml", text("<Game_Object_Files>\n" + focFiles + "</Game_Object_Files>\n")},
        {"Data\\XML\\Fixture_FoC_Units.xml", text("<SpaceUnits>\n  <SpaceUnit Name=\"Fixture_FoC_Gunship\">\n"
                                                  "    <Variant_Of_Existing_Type>Fixture_Frigate</Variant_Of_Existing_Type>\n"
                                                  "    <Tactical_Health>900</Tactical_Health>\n  </SpaceUnit>\n</SpaceUnits>\n")},
    });
    std::string acf = "\"AppState\"\n{\n\t\"appid\"\t\t\"32470\"\n\t\"name\"\t\t\"Fixture stand-in for Star Wars: Empire at War - Gold Pack\"\n"
                      "\t\"StateFlags\"\t\t\"4\"\n\t\"installdir\"\t\t\"Star Wars Empire at War\"\n\t\"buildid\"\t\t\"1\"\n}\n";
    bool ok = put(lib / "appmanifest_32470.acf", text(acf)) &&
              put(eaw / "Fixture.meg", meg) &&
              put(eaw / "MegaFiles.xml", text("<?xml version=\"1.0\"?>\n<Mega_Files>\n  <File>Data\\Fixture.meg</File>\n</Mega_Files>\n")) &&
              put(eaw / "Art" / "Textures" / "Fixture_Hull.dds", hullTexture()) &&
              put(eaw / "Art" / "Textures" / "Fixture_Glow.dds", glowTexture()) &&
              put(foc / "FoC.meg", focMeg) &&
              put(foc / "MegaFiles.xml", text("<?xml version=\"1.0\"?>\n<Mega_Files>\n  <File>Data\\FoC.meg</File>\n</Mega_Files>\n")) &&
              put(mod / "XML" / "GameObjectFiles.xml", text("<Game_Object_Files>\n" + focFiles + "  <File>Mod_Units.xml</File>\n</Game_Object_Files>\n")) &&
              put(mod / "XML" / "Mod_Units.xml", text("<SpaceUnits>\n  <SpaceUnit Name=\"Mod_Heavy_Frigate\">\n"
                                                      "    <Variant_Of_Existing_Type>Fixture_Frigate</Variant_Of_Existing_Type>\n"
                                                      "    <Tactical_Health>5000</Tactical_Health>\n  </SpaceUnit>\n</SpaceUnits>\n"));
    if (!ok) return 1;
    if (bulk > 0) {   // loose files in the FoC data folder, as a large mod's would be
        std::string list = "<Game_Object_Files>\n" + focFiles;
        for (int f = 0; f < bulk; ++f) {
            char n[64];
            std::snprintf(n, sizeof n, "Bulk_%04d.xml", f);
            list += std::string("  <File>") + n + "</File>\n";
            if (!put(foc / "XML" / n, bulkFile(f))) return 1;
        }
        list += "</Game_Object_Files>\n";
        if (!put(foc / "XML" / "GameObjectFiles.xml", text(list))) return 1;   // loose: overrides the MEG copy
    }
    std::printf("wrote stand-in Steam library to %s%s (use --steam %s)\n", dir.string().c_str(), bulk ? " with bulk XML" : "", dir.string().c_str());
    return 0;
}
