// Tests for the Empire at War data layer. No game files are needed: every format is synthesised here, written
// with the same layouts the game uses, and read back through the parsers.
#include "eaw/Alo.hpp"
#include "eaw/Common.hpp"
#include "eaw/Dds.hpp"
#include "eaw/FileSystem.hpp"
#include "eaw/GameObjects.hpp"
#include "eaw/Meg.hpp"
#include "eaw/SteamInstall.hpp"
#include "eaw/TextDb.hpp"
#include "eaw/Xml.hpp"
#include <cmath>
#include <cstdio>
#include <filesystem>

using namespace foundry::eaw;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)

static std::vector<uint8_t> bytesOf(std::string_view s) { return std::vector<uint8_t>(s.begin(), s.end()); }

static void testCommon() {
    CHECK(crc32("123456789") == 0xCBF43926u);   // standard check value
    CHECK(crc32("") == 0);
    CHECK(normalizePath("./Data/Art//Models/ship.alo") == "DATA\\ART\\MODELS\\SHIP.ALO");
    CHECK(normalizePath("\\Data\\XML\\a.xml ") == "DATA\\XML\\A.XML");
    CHECK(replaceExtension("Data\\Art\\Textures\\w_hull.tga", ".dds") == "Data\\Art\\Textures\\w_hull.dds");
    CHECK(replaceExtension("noext", ".dds") == "noext.dds");
    CHECK(replaceExtension("dir.v2/noext", ".dds") == "dir.v2/noext.dds");
    CHECK(wildcardMatch("DATA\\XML\\*.XML", "DATA\\XML\\UNITS.XML"));
    CHECK(!wildcardMatch("DATA\\XML\\*.XML", "DATA\\ART\\X.ALO"));
    CHECK(wildcardMatch("*SHIP?.ALO", "DATA\\ART\\MODELS\\SHIP1.ALO"));
    Reader r("\x01\x00", 2);
    CHECK(r.u16() == 1 && r.ok);
    CHECK(r.u32() == 0 && !r.ok);   // read past the end: zero + flag
}

static void testMeg() {
    std::vector<std::pair<std::string, std::vector<uint8_t>>> files = {
        {"Data/XML/Units.xml", bytesOf("<Units/>")},
        {"Data/Art/Models/ship.alo", bytesOf("ALO DATA")},
        {"data\\text\\empty.dat", {}},
    };
    std::vector<uint8_t> meg = MegArchive::build(files);
    MegArchive a;
    std::string err;
    CHECK(a.openMemory(meg, &err));
    CHECK(a.version() == 1);
    CHECK(a.entries().size() == 3);
    for (size_t i = 1; i < a.entries().size(); ++i) CHECK(a.entries()[i - 1].crc <= a.entries()[i].crc);   // CRC-sorted
    const MegEntry* e = a.find("DATA\\ART\\MODELS\\SHIP.ALO");
    CHECK(e && e->crc == crc32("DATA\\ART\\MODELS\\SHIP.ALO"));
    std::vector<uint8_t> out;
    CHECK(e && a.read(*e, out) && std::string(out.begin(), out.end()) == "ALO DATA");
    CHECK(a.find("DATA\\TEXT\\EMPTY.DAT") && a.read(*a.find("DATA\\TEXT\\EMPTY.DAT"), out) && out.empty());

    // v2 header in front of the same tables (later Petroglyph games).
    Writer w;
    w.u32(0xFFFFFFFFu); w.u32(0x3F7D70A4u); size_t dsAt = w.buf.size(); w.u32(0); w.u32(1); w.u32(1);
    std::string name = "DATA\\A.TXT";
    w.u16(uint16_t(name.size())); w.str(name);
    size_t rec = w.buf.size();
    w.buf.resize(rec + 20);
    uint32_t dataStart = uint32_t(w.buf.size());
    w.str("hello");
    w.patch32(dsAt, dataStart);
    w.patch32(rec, crc32(name)); w.patch32(rec + 4, 0); w.patch32(rec + 8, 5); w.patch32(rec + 12, dataStart); w.patch32(rec + 16, 0);
    MegArchive b;
    CHECK(b.openMemory(w.buf, &err));
    CHECK(b.version() == 2);
    CHECK(b.find("DATA\\A.TXT") && b.read(*b.find("DATA\\A.TXT"), out) && std::string(out.begin(), out.end()) == "hello");

    // garbage is rejected, not crashed on
    MegArchive c;
    CHECK(!c.openMemory(bytesOf("\xff\xff\xff\x7f\x01\x00\x00\x00junk"), &err));
    std::vector<uint8_t> enc = {0xFF, 0xFF, 0xFF, 0x8F, 0xA4, 0x70, 0x7D, 0x3F, 0, 0, 0, 0};
    CHECK(!c.openMemory(enc, &err) && err.find("encrypted") != std::string::npos);
    // truncated table
    meg.resize(20);
    CHECK(!c.openMemory(meg, &err));
}

static void testXml() {
    XmlDocument d;
    CHECK(d.parse("\xEF\xBB\xBF<?xml version=\"1.0\"?>\n<!-- c -->\n<Root a='1' b=\"x &amp; y\">\n"
                  "  <SpaceUnit Name=\"Star_Destroyer\">\n    <Tactical_Health>3000</Tactical_Health>\n"
                  "    <Text_ID> TEXT_UNIT_ISD </Text_ID>\n    <Empty/>\n  </SpaceUnit>\n"
                  "  <Note><![CDATA[a <b> & c]]></Note>\n</Root>\n"));
    const XmlNode* r = d.root();
    CHECK(r && r->name == "Root" && r->attr("B") && *r->attr("B") == "x & y");
    CHECK(d.warnings().empty());
    const XmlNode* u = r ? r->child("spaceunit") : nullptr;
    CHECK(u && *u->attr("Name") == "Star_Destroyer");
    CHECK(u && u->childText("Tactical_Health") == "3000");
    CHECK(u && u->childText("Text_ID") == "TEXT_UNIT_ISD");   // trimmed
    CHECK(u && u->child("Empty") && u->child("Empty")->text.empty());
    CHECK(r && r->childText("Note") == "a <b> & c");
    CHECK(u && u->line == 4);

    // Leniency: mismatched case, stray close tag, unclosed element at EOF, bare '&', unquoted attribute.
    XmlDocument e;
    CHECK(e.parse("<A x=1><B>Tom & Jerry</b></C><D>&#65;&#x42;</D><E>"));
    const XmlNode* a = e.root();
    CHECK(a && a->childText("B") == "Tom & Jerry");
    CHECK(a && a->attr("x") && *a->attr("x") == "1");
    CHECK(a && a->childText("D") == "AB");
    CHECK(a && a->child("E"));
    CHECK(e.warnings().size() == 2);   // stray </C>, unclosed elements at EOF

    // UTF-16LE with BOM
    std::vector<uint8_t> u16 = {0xFF, 0xFE};
    for (char ch : std::string("<R>\xC3\xA9</R>")) { (void)ch; }
    for (char16_t ch : std::u16string(u"<R>é</R>")) { u16.push_back(uint8_t(ch & 0xFF)); u16.push_back(uint8_t(ch >> 8)); }
    XmlDocument f;
    CHECK(f.parse(xmlTextFromBytes(u16)) && f.root()->text == "\xC3\xA9");
    XmlDocument g;
    CHECK(!g.parse("just text, no elements"));
}

static void testTextDb() {
    std::vector<uint8_t> dat = TextDb::build({{"TEXT_UNIT_ISD", u"Imperial Star Destroyer"}, {"TEXT_EMPTY", u""}, {"TEXT_UNI", u"Ünïcode — ok"}});
    TextDb t;
    std::string err;
    CHECK(t.parse(dat, &err));
    CHECK(t.size() == 3);
    CHECK(t.find("text_unit_isd") && *t.find("text_unit_isd") == "Imperial Star Destroyer");
    CHECK(t.get("TEXT_EMPTY").empty());
    CHECK(t.get("TEXT_UNI") == "\xC3\x9Cn\xC3\xAF" "code \xE2\x80\x94 ok");
    CHECK(t.get("TEXT_MISSING") == "TEXT_MISSING");
    // first record must be the smallest CRC (the game binary-searches)
    Reader r(dat.data(), dat.size());
    r.u32();
    uint32_t c0 = r.u32(); r.u32(); r.u32();
    uint32_t c1 = r.u32();
    CHECK(c0 <= c1);
    dat.resize(dat.size() - 3);
    CHECK(!t.parse(dat, &err));
}

static void testDds() {
    // 4x4 DXT1: colour0 = pure red, colour1 = pure blue, all indices 0 except pixel 1 (index 1) and pixel 2 (index 2).
    Writer w;
    w.u32(0x20534444u); w.u32(124); w.u32(0x1007); w.u32(4); w.u32(8); w.u32(0); w.u32(0); w.u32(1);
    for (int i = 0; i < 11; ++i) w.u32(0);
    w.u32(32); w.u32(0x4); w.u32(0x31545844u); for (int i = 0; i < 5; ++i) w.u32(0);
    w.u32(0x1000); for (int i = 0; i < 4; ++i) w.u32(0);
    for (int blk = 0; blk < 2; ++blk) { w.u16(0xF800); w.u16(0x001F); w.u32(0x00000024u); }   // 8x4 = two blocks
    DdsImage img;
    std::string err;
    CHECK(parseDds(w.buf, img, &err));
    CHECK(img.width == 8 && img.height == 4 && img.format == DdsFormat::BC1 && img.mipCount == 1);
    std::vector<uint8_t> px = ddsToRgba8(img);
    CHECK(px.size() == 8 * 4 * 4);
    CHECK(px[0] == 255 && px[1] == 0 && px[2] == 0 && px[3] == 255);   // (0,0) red
    CHECK(px[4] == 0 && px[6] == 255);                                // (1,0) blue
    CHECK(px[8] == 170 && px[10] == 85);                              // (2,0) 2/3 red + 1/3 blue

    // DXT5 alpha: a0=255, a1=0, all alpha indices 1 -> alpha 0.
    uint8_t b3[16] = {255, 0, 0x49, 0x92, 0x24, 0x49, 0x92, 0x24, 0x00, 0xF8, 0x00, 0xF8, 0, 0, 0, 0};
    uint8_t out[64];
    decodeBC3(b3, out);
    CHECK(out[3] == 0 && out[63] == 0 && out[0] == 255);

    // uncompressed A8R8G8B8, 1x1
    Writer u;
    u.u32(0x20534444u); u.u32(124); u.u32(0x100F); u.u32(1); u.u32(1); u.u32(4); u.u32(0); u.u32(1);
    for (int i = 0; i < 11; ++i) u.u32(0);
    u.u32(32); u.u32(0x41); u.u32(0); u.u32(32); u.u32(0x00FF0000); u.u32(0x0000FF00); u.u32(0x000000FF); u.u32(0xFF000000);
    u.u32(0x1000); for (int i = 0; i < 4; ++i) u.u32(0);
    u.u32(0x80102030u);
    CHECK(parseDds(u.buf, img, &err));
    px = ddsToRgba8(img);
    CHECK(px.size() == 4 && px[0] == 0x10 && px[1] == 0x20 && px[2] == 0x30 && px[3] == 0x80);
    u.buf.resize(u.buf.size() - 4);
    CHECK(!parseDds(u.buf, img, &err));
}

static AloModel sampleModel() {
    AloModel m;
    AloBone root; root.name = "Root";
    AloBone child; child.name = "HP_Turret_01"; child.parent = 0;
    child.local = {1, 0, 0, 5, 0, 1, 0, 0, 0, 0, 1, 2};   // translate (5,0,2)
    AloBone grand; grand.name = "Barrel"; grand.parent = 1;
    grand.local = {0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0};  // rotate 90 deg about Z, then translate (0,1,0)
    m.bones = {root, child, grand};
    AloMesh mesh; mesh.name = "Hull"; mesh.bone = 0;
    mesh.bboxMin[0] = -1; mesh.bboxMax[0] = 1;
    AloSubMesh sm;
    sm.material.shader = "MeshAlt.fx";
    AloParam tex; tex.type = AloParam::Texture; tex.name = "BaseTexture"; tex.texture = "W_Hull.tga";
    AloParam col; col.type = AloParam::Float4; col.name = "Color"; col.f = {0.5f, 0.25f, 1, 1};
    sm.material.params = {col, tex};
    for (int i = 0; i < 3; ++i) {
        AloVertex v;
        v.pos[0] = float(i); v.pos[1] = float(i * 2); v.pos[2] = 0.5f;
        v.normal[2] = 1; v.uv[0] = 0.25f * float(i); v.uv[1] = 1;
        v.boneIndex[0] = 2; v.boneWeight[0] = 1;
        sm.vertices.push_back(v);
    }
    sm.indices = {0, 1, 2};
    mesh.subMeshes.push_back(sm);
    AloMesh shield = mesh; shield.name = "Shield"; shield.bone = 1; shield.hidden = true;
    m.meshes = {mesh, shield};
    m.proxies.push_back({"p_engine_glow", 2, false, false});
    return m;
}

static void testAlo() {
    std::vector<uint8_t> bytes = buildAlo(sampleModel());
    AloModel m;
    std::string err;
    CHECK(parseAlo(bytes, m, &err));
    CHECK(m.warnings.empty());
    for (auto& w : m.warnings) std::printf("  warning: %s\n", w.c_str());
    CHECK(m.bones.size() == 3 && m.bones[1].name == "HP_Turret_01" && m.bones[2].parent == 1);
    CHECK(m.findBone("barrel") == 2);
    auto p = mat34Point(m.bones[2].world, std::array<float, 3>{1, 0, 0}.data());
    // barrel: (1,0,0) -> rotZ90 -> (0,1,0) -> +(0,1,0) -> (0,2,0) -> parent +(5,0,2) -> (5,2,2)
    CHECK(std::fabs(p[0] - 5) < 1e-5f && std::fabs(p[1] - 2) < 1e-5f && std::fabs(p[2] - 2) < 1e-5f);
    CHECK(m.meshes.size() == 2 && m.meshes[0].name == "Hull" && m.meshes[0].bone == 0);
    CHECK(m.meshes[1].bone == 1 && m.meshes[1].hidden);
    const AloSubMesh& sm = m.meshes[0].subMeshes.at(0);
    CHECK(sm.material.shader == "MeshAlt.fx");
    CHECK(sm.material.baseTexture() == "W_Hull.tga");
    CHECK(sm.material.find("color") && sm.material.find("color")->f[1] == 0.25f);
    CHECK(sm.vertexStride == 144 && sm.vertices.size() == 3 && sm.indices.size() == 3);
    CHECK(sm.vertices[2].pos[1] == 4.0f && sm.vertices[1].uv[0] == 0.25f && sm.vertices[0].normal[2] == 1.0f);
    CHECK(sm.vertices[0].boneIndex[0] == 2 && sm.vertices[0].boneWeight[0] == 1.0f);
    CHECK(m.proxies.size() == 1 && m.proxies[0].name == "p_engine_glow" && m.proxies[0].bone == 2);
    CHECK(m.triangleCount() == 2 && m.vertexCount() == 6);

    // Unknown chunks are skipped and counted; truncation is reported but what was read survives.
    Writer extra;
    extra.u32(0xABCD); extra.u32(4); extra.u32(7);
    std::vector<uint8_t> withUnknown = extra.buf;
    withUnknown.insert(withUnknown.end(), bytes.begin(), bytes.end());
    CHECK(parseAlo(withUnknown, m, &err) && m.unknownChunks == 1 && m.meshes.size() == 2);
    std::vector<uint8_t> cut(bytes.begin(), bytes.begin() + long(bytes.size() / 2));
    CHECK(parseAlo(cut, m, &err) && !m.warnings.empty());
    CHECK(!parseAlo({}, m, &err));

    // Out-of-range indices drop the sub-mesh instead of crashing the renderer later.
    AloModel bad = sampleModel();
    bad.meshes[0].subMeshes[0].indices = {0, 1, 9};
    CHECK(parseAlo(buildAlo(bad), m, &err) && m.meshes[0].subMeshes[0].indices.empty() && !m.warnings.empty());
}

static void writeText(const fs::path& p, std::string_view s) {
    fs::create_directories(p.parent_path());
    CHECK(writeFile(p.string(), s.data(), s.size()));
}

static void testFileSystemAndObjects(const fs::path& tmp) {
    fs::remove_all(tmp);
    {   // scope: mounted MEGs stay open, and Windows refuses to delete open files
        fs::path game = tmp / "GameData", mod = tmp / "Mods" / "MyMod";
        // Base game: units in a MEG, plus a patch MEG listed later that overrides one file.
        auto megA = MegArchive::build({
            {"Data\\XML\\GameObjectFiles.xml", bytesOf("<Game_Object_Files><File>SpaceUnits.xml</File><File>Missing.xml</File></Game_Object_Files>")},
            {"Data\\XML\\SpaceUnits.xml", bytesOf("<SpaceUnits>"
                "<SpaceUnit Name=\"Corvette\"><Tactical_Health>100</Tactical_Health><Max_Speed>4</Max_Speed><Space_Model_Name>EV_Corvette.alo</Space_Model_Name></SpaceUnit>"
                "<SpaceUnit Name=\"Corvette_Elite\"><Variant_Of_Existing_Type>Corvette</Variant_Of_Existing_Type><Tactical_Health>150</Tactical_Health></SpaceUnit>"
                "<SpaceUnit Name=\"Loop_A\"><Variant_Of_Existing_Type>Loop_B</Variant_Of_Existing_Type></SpaceUnit>"
                "<SpaceUnit Name=\"Loop_B\"><Variant_Of_Existing_Type>Loop_A</Variant_Of_Existing_Type></SpaceUnit>"
                "<SpaceUnit Name=\"Orphan\"><Variant_Of_Existing_Type>Nope</Variant_Of_Existing_Type></SpaceUnit>"
                "</SpaceUnits>")},
            {"Data\\Art\\Models\\a.alo", bytesOf("base")},
        });
        auto megPatch = MegArchive::build({{"Data\\Art\\Models\\a.alo", bytesOf("patched")}});
        fs::create_directories(game / "Data");
        CHECK(writeFile((game / "Data" / "Config.meg").string(), megA.data(), megA.size()));
        CHECK(writeFile((game / "Data" / "Patch.meg").string(), megPatch.data(), megPatch.size()));
        writeText(game / "Data" / "MegaFiles.xml", "<Mega_Files><File>Data\\Config.meg</File><File>Data\\NotThere.meg</File><File>Data\\Patch.meg</File></Mega_Files>");

        FileSystem vfs;
        std::string err;
        CHECK(vfs.mount(game.string(), &err));
        CHECK(vfs.stats().megArchives == 2);
        CHECK(vfs.log().size() == 1 && vfs.log()[0].find("NotThere") != std::string::npos);
        std::vector<uint8_t> out;
        CHECK(vfs.read("data/art/models/A.ALO", out) && std::string(out.begin(), out.end()) == "patched");   // later MEG wins
        CHECK(vfs.which("Data\\Art\\Models\\a.alo").size() == 2);

        GameObjectDb db;
        CHECK(db.load(vfs, "Data\\XML\\GameObjectFiles.xml", 4));
        CHECK(db.report().files == 1 && db.report().missingFiles.size() == 1);
        CHECK(db.all().size() == 5);
        const GameObjectType* elite = db.find("corvette_elite");
        CHECK(elite && elite->base && elite->base->name == "Corvette");
        CHECK(elite && elite->get("Tactical_Health") == "150");   // own value
        CHECK(elite && elite->getFloat("Max_Speed") == 4.0f);      // inherited
        CHECK(elite && GameObjectDb::modelPath(*elite) == "Data\\Art\\Models\\EV_Corvette.alo");
        CHECK(db.report().unresolvedVariants.size() == 2);         // Orphan + the loop, broken at one link
        CHECK(db.find("Loop_A") && db.find("Loop_A")->get("Max_Speed").empty());   // terminates
        auto props = elite ? elite->resolvedProperties() : decltype(elite->resolvedProperties()){};
        CHECK(props.size() == 4);

        // Mod: loose files override everything below; a mod MEG overrides base; the mod's MegaFiles.xml repeats base MEGs.
        auto megMod = MegArchive::build({{"Data\\XML\\SpaceUnits.xml", bytesOf(
            "<SpaceUnits><SpaceUnit Name=\"Corvette\"><Tactical_Health>999</Tactical_Health></SpaceUnit></SpaceUnits>")}});
        fs::create_directories(mod / "Data");
        CHECK(writeFile((mod / "Data" / "ModUnits.meg").string(), megMod.data(), megMod.size()));
        writeText(mod / "Data" / "MegaFiles.xml", "<Mega_Files><File>Data\\Config.meg</File><File>Data\\ModUnits.meg</File></Mega_Files>");
        writeText(mod / "Data" / "Art" / "Models" / "A.alo", "mod loose");
        CHECK(vfs.mount(mod.string(), &err));
        CHECK(vfs.stats().megArchives == 3);   // Config.meg resolved to the base copy and not loaded twice
        CHECK(vfs.read("Data\\Art\\Models\\a.alo", out) && std::string(out.begin(), out.end()) == "mod loose");
        CHECK(vfs.which("Data\\Art\\Models\\a.alo").size() == 3);
        CHECK(db.load(vfs));
        CHECK(db.find("Corvette") && db.find("Corvette")->get("Tactical_Health") == "999");
        CHECK(!db.find("Corvette_Elite"));   // the mod's file replaced the whole SpaceUnits.xml
        CHECK(vfs.list("Data\\XML\\*.xml").size() == 2);
        CHECK(!vfs.exists("Data\\nothing.txt"));
        CHECK(!vfs.mount((tmp / "nope").string(), &err));
    }
    fs::remove_all(tmp);
}

static void testSteam(const fs::path& tmp) {
    // VDF: nesting, escapes, comments, case-insensitive lookup, old and new libraryfolders formats.
    VdfNode v;
    std::string err;
    CHECK(parseVdf("// comment\n\"libraryfolders\"\n{\n  \"0\" { \"path\" \"C:\\\\Steam\" \"apps\" { \"32470\" \"123\" } }\n"
                   "  \"1\" \"D:\\\\Games\"\n}\n", v, &err));
    const VdfNode* lf = v.find("LIBRARYFOLDERS");
    CHECK(lf && lf->children.size() == 2);
    CHECK(lf && lf->children[0].get("path") == "C:\\Steam" && lf->children[0].find("apps")->get("32470") == "123");
    CHECK(lf && lf->children[1].value == "D:\\Games");
    CHECK(!parseVdf("\"a\" { \"b\" \"c\" ", v, &err));   // unterminated block
    CHECK(!parseVdf("\"a\" }", v, &err));
    CHECK(!parseVdf("\"a\"", v, &err));

    fs::remove_all(tmp);
    {
        fs::path steam = tmp / "Steam", other = tmp / "OtherLib";
        // The main Steam folder lists a second library; the game lives there.
        writeText(steam / "steamapps" / "libraryfolders.vdf",
                  "\"libraryfolders\"\n{\n \"0\" { \"path\" \"" + steam.generic_string() + "\" }\n \"1\" { \"path\" \"" + other.generic_string() + "\" }\n}\n");
        auto writeAcf = [&](const char* flags) {
            writeText(other / "steamapps" / "appmanifest_32470.acf",
                      std::string("\"AppState\"\n{\n \"appid\" \"32470\"\n \"name\" \"Test\"\n \"StateFlags\" \"") + flags +
                      "\"\n \"installdir\" \"Star Wars Empire at War\"\n \"buildid\" \"42\"\n}\n");
        };
        writeAcf("4");
        fs::path game = other / "steamapps" / "common" / "Star Wars Empire at War";
        auto megA = MegArchive::build({{"Data\\XML\\GameObjectFiles.xml", bytesOf("<Game_Object_Files/>")},
                                       {"Data\\Text\\MasterTextFile_English.dat", TextDb::build({{"K", u"v"}})}});
        fs::create_directories(game / "GameData" / "Data");
        CHECK(writeFile((game / "GameData" / "Data" / "Config.meg").string(), megA.data(), megA.size()));
        writeText(game / "GameData" / "Data" / "MegaFiles.xml", "<Mega_Files><File>Data\\Config.meg</File></Mega_Files>");

        // corruption missing -> found but not verified
        SteamGame g = locateEmpireAtWar(steam.string());
        CHECK(g.found() && g.buildId == "42" && g.problems.empty());
        FileSystem fs1;
        CHECK(!verifyAndMount(g, fs1) && !g.problems.empty() && g.problems[0].find("corruption") != std::string::npos);

        // complete install -> verified, and mods resolve like MODPATH / workshop
        auto megB = MegArchive::build({{"Data\\XML\\Foc.xml", bytesOf("<x/>")}});
        fs::create_directories(game / "corruption" / "Data");
        CHECK(writeFile((game / "corruption" / "Data" / "Patch.meg").string(), megB.data(), megB.size()));
        writeText(game / "corruption" / "Data" / "MegaFiles.xml", "<Mega_Files><File>Data\\Patch.meg</File></Mega_Files>");
        writeText(game / "corruption" / "Mods" / "MyMod" / "Data" / "XML" / "Mine.xml", "<m/>");
        LaunchRequest req{steam.string(), {{false, "Mods/MyMod"}}};
        FileSystem fs2;
        std::string msg;
        CHECK(mountGame(req, fs2, g, msg));
        CHECK(g.verified() && fs2.exists("Data\\XML\\Foc.xml") && fs2.exists("Data\\XML\\Mine.xml"));
        CHECK(g.report().find("verified: yes") != std::string::npos);
        CHECK(fs::path(g.workshopPath("99")).generic_string().find("workshop/content/32470/99") != std::string::npos);
        req.mods = {{true, "99"}};   // not downloaded
        FileSystem fs3;
        CHECK(!mountGame(req, fs3, g, msg) && msg.find("workshop item 99") != std::string::npos);

        // a MegaFiles.xml entry whose archive is gone -> not verified
        writeText(game / "corruption" / "Data" / "MegaFiles.xml", "<Mega_Files><File>Data\\Patch.meg</File><File>Data\\Gone.meg</File></Mega_Files>");
        FileSystem fs4;
        req.mods.clear();
        CHECK(!mountGame(req, fs4, g, msg) && msg.find("Gone.meg") != std::string::npos);
        writeText(game / "corruption" / "Data" / "MegaFiles.xml", "<Mega_Files><File>Data\\Patch.meg</File></Mega_Files>");

        // Steam says the install is incomplete -> refused
        writeAcf("1026");
        g = locateEmpireAtWar(steam.string());
        CHECK(g.found() && !g.problems.empty());
        FileSystem fs5;
        CHECK(!mountGame(req, fs5, g, msg) && msg.find("incomplete") != std::string::npos);

        // no manifest anywhere -> not found, and the error names where it looked
        fs::remove(other / "steamapps" / "appmanifest_32470.acf");
        g = locateEmpireAtWar(steam.string());
        CHECK(!g.found() && g.report().find(steam.string()) != std::string::npos);
        FileSystem fs6;
        CHECK(!mountGame(req, fs6, g, msg));
    }
    fs::remove_all(tmp);
}

int main(int argc, char** argv) {
    fs::path tmp = fs::temp_directory_path() / "foundry_eaw_tests";
    if (argc > 1) tmp = argv[1];
    testCommon();
    testMeg();
    testXml();
    testTextDb();
    testDds();
    testAlo();
    testFileSystemAndObjects(tmp);
    testSteam(tmp / "steam");
    if (failures) { std::printf("%d failure(s)\n", failures); return 1; }
    std::printf("eaw_tests: all passed\n");
    return 0;
}
