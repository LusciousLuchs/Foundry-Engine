// Dumps the simulation's geometry (airframe shapes, gear, hook, guns, stores; ship hulls, decks, wires, AA mounts,
// landing lights) to JSON for blender/build_models.py, so the models are built to the same numbers the physics flies.
// Frames are the sim's: aircraft body x forward, y up, z right (origin: the airframe reference, not the CG);
// ship x bow, y up from the waterline, z starboard.
#include "World.hpp"
#include <cstdio>
#include <string>

using namespace pac;

namespace {
std::string out;
void raw(const std::string& s) { out += s; }
std::string num(float v) { char b[32]; std::snprintf(b, sizeof b, "%.4g", double(v)); return b; }
std::string vec(V3 v) { return "[" + num(v.x) + "," + num(v.y) + "," + num(v.z) + "]"; }
std::string box(const Box& b) { return "{\"lo\":" + vec(b.lo) + ",\"hi\":" + vec(b.hi) + "}"; }
std::string str(const std::string& s) { return "\"" + s + "\""; }
const char* typeKey(Type t) { return t == Type::F4U ? "f4u" : t == Type::SBD ? "sbd" : t == Type::A6M ? "a6m" : "b5n"; }

void aircraft(Type t, bool last) {
    const AircraftDef& d = aircraftDef(t);
    const Shape& s = d.shape;
    raw("{\"key\":" + str(typeKey(t)) + ",\"name\":" + str(d.name) + ",\"nickname\":" + str(d.nickname));
    raw(",\"nation\":" + str(d.nation == Nation::USN ? "usn" : "ijn"));
    raw(",\"span\":" + num(d.span) + ",\"wingFoldZ\":" + num(d.wingFoldZ) + ",\"crew\":" + std::to_string(d.crew));
    raw(",\"bombKg\":" + num(d.bombKg) + ",\"torpedo\":" + std::string(d.torpedo ? "true" : "false"));
    raw(",\"diveBrakes\":" + std::string(d.diveBrakeCdA > 0 ? "true" : "false") + ",\"hasHook\":" + std::string(d.hasHook ? "true" : "false"));
    raw(",\"shape\":{");
    raw("\"noseX\":" + num(s.noseX) + ",\"tailX\":" + num(s.tailX) + ",\"fusHalfW\":" + num(s.fusHalfW) + ",\"fusTop\":" + num(s.fusTop));
    raw(",\"fusBot\":" + num(s.fusBot) + ",\"cockpitX\":" + num(s.cockpitX) + ",\"eyeY\":" + num(s.eyeY));
    raw(",\"semiSpan\":" + num(s.semiSpan) + ",\"innerSpan\":" + num(s.innerSpan) + ",\"wingY\":" + num(s.wingY));
    raw(",\"dihedralInner\":" + num(s.dihedralInner) + ",\"dihedralOuter\":" + num(s.dihedralOuter));
    raw(",\"stabLE\":" + num(s.stabLE) + ",\"stabSemi\":" + num(s.stabSemi) + ",\"stabRoot\":" + num(s.stabRoot) + ",\"stabTip\":" + num(s.stabTip) + ",\"stabY\":" + num(s.stabY));
    raw(",\"finH\":" + num(s.finH) + ",\"finChord\":" + num(s.finChord));
    raw(",\"engineLen\":" + num(s.engineLen) + ",\"cowlR\":" + num(s.cowlR) + ",\"propX\":" + num(s.propX) + ",\"propR\":" + num(s.propR) + ",\"blades\":" + std::to_string(s.blades));
    raw(",\"mainGearX\":" + num(s.mainGearX) + ",\"gearY\":" + num(s.gearY) + ",\"gearTrack\":" + num(s.gearTrack) + ",\"tailGearX\":" + num(s.tailGearX) + ",\"tailGearY\":" + num(s.tailGearY));
    raw(",\"colorTop\":" + vec(s.colorTop) + ",\"colorBottom\":" + vec(s.colorBottom));
    // the wing planform, sampled: leading edge x, chord and the height of the chord line at each spanwise station
    raw(",\"wing\":[");
    const int N = 40;
    for (int i = 0; i <= N; ++i) {
        const float z = s.semiSpan * float(i) / float(N);
        raw("[" + num(z) + "," + num(s.leAt(z)) + "," + num(s.chordAt(z)) + "," + num(s.wingYAt(z)) + "]" + (i < N ? "," : ""));
    }
    raw("]}");
    raw(",\"mainGear\":[" + vec(d.mainGear[0]) + "," + vec(d.mainGear[1]) + "],\"tailGear\":" + vec(d.tailGear));
    raw(",\"hookPoint\":" + vec(d.hookPoint) + ",\"gunnerPos\":" + vec(d.gunnerPos) + ",\"gunner\":" + std::string(d.parts[P_GUNNER].present ? "true" : "false"));
    raw(",\"bombBox\":" + box(d.parts[P_BOMB].box) + ",\"fusTank\":" + box(s.fusTankBox));
    raw(",\"guns\":[");
    for (size_t i = 0; i < d.guns.size(); ++i) {
        const GunDef& g = d.guns[i];
        raw("{\"pos\":" + vec(g.pos) + ",\"bay\":" + str(g.part == P_GUNS_L ? "left" : g.part == P_GUNS_R ? "right" : "cowl") + "}" + (i + 1 < d.guns.size() ? "," : ""));
    }
    raw("]}");
    raw(last ? "\n" : ",\n");
}

void ship(const Ship& s, const char* key, bool last) {
    const ShipClassDef& cd = s.def();
    raw("{\"key\":" + str(key) + ",\"name\":" + str(s.name) + ",\"nation\":" + str(s.side == Nation::USN ? "usn" : "ijn"));
    raw(",\"className\":" + str(cd.className) + ",\"hull\":" + str(hullName(s.hull)) + ",\"torpedoes\":" + std::to_string(cd.torpedoes));
    raw(",\"carrier\":" + std::string(s.carrier ? "true" : "false"));
    raw(",\"length\":" + num(s.length) + ",\"beam\":" + num(s.beam) + ",\"deckY\":" + num(s.deckY) + ",\"draft\":" + num(s.draft));
    raw(",\"deckAft\":" + num(s.deckAft) + ",\"deckFwd\":" + num(s.deckFwd) + ",\"deckHalfW\":" + num(s.deckHalfW));
    raw(",\"island\":" + box(s.island) + ",\"wireHalfW\":" + num(s.wireHalfW) + ",\"barrierX\":" + num(s.barrierX));
    raw(",\"wires\":[");
    for (size_t i = 0; i < s.wires.size(); ++i) raw(num(s.wires[i]) + (i + 1 < s.wires.size() ? "," : ""));
    raw("],\"aa\":[");
    for (size_t i = 0; i < s.aa.size(); ++i) {
        const AAMount& m = s.aa[i];
        raw("{\"pos\":" + vec(m.local) + ",\"kind\":" + std::to_string(m.kind) + ",\"barrels\":" + std::to_string(m.barrels) + ",\"side\":" + std::to_string(m.side) + "}" + (i + 1 < s.aa.size() ? "," : ""));
    }
    raw("],\"turrets\":[");
    for (size_t i = 0; i < s.turrets.size(); ++i) {
        const Turret& t = s.turrets[i];
        raw("{\"pos\":" + vec(t.local) + ",\"barrels\":" + std::to_string(t.barrels) + ",\"caliber\":" + num(t.caliber) +
            ",\"arc\":" + num(t.arcCenter) + ",\"aa\":" + std::to_string(t.aa) + "}" + (i + 1 < s.turrets.size() ? "," : ""));
    }
    raw("],\"structure\":[");
    for (size_t i = 0; i < s.structure.size(); ++i) raw(box(s.structure[i]) + (i + 1 < s.structure.size() ? "," : ""));
    raw("],\"landingLights\":[");
    for (size_t i = 0; i < s.landingLights.size(); ++i)
        raw("{\"pos\":" + vec(s.landingLights[i].local) + ",\"red\":" + std::string(s.landingLights[i].red ? "true" : "false") + "}" + (i + 1 < s.landingLights.size() ? "," : ""));
    raw("]}");
    raw(last ? "\n" : ",\n");
}
}  // namespace

int main(int argc, char** argv) {
    const char* path = argc > 1 ? argv[1] : "specs.json";
    raw("{\"aircraft\":[\n");
    for (int k = 0; k < int(Type::COUNT); ++k) aircraft(Type(k), k + 1 == int(Type::COUNT));
    raw("],\"ships\":[\n");
    World w;
    for (int c = 0; c < int(ShipClass::COUNT); ++c) {
        const ShipClassDef& d = shipClassDef(ShipClass(c));
        const int id = w.addShip(ShipClass(c), d.className, {0, 0, 50000.0f * float(c)}, 0, 0);
        ship(w.ships[size_t(id)], d.key, c + 1 == int(ShipClass::COUNT));
    }
    raw("],\"units\":[\n");
    for (int u = 0; u < int(UnitType::COUNT); ++u) {
        const UnitDef& d = unitDef(UnitType(u));
        raw("{\"key\":" + str(d.key) + ",\"name\":" + str(d.name) + ",\"nation\":" + str(d.side == Nation::USN ? "usn" : "ijn"));
        raw(",\"halfL\":" + num(d.halfL) + ",\"halfW\":" + num(d.halfW) + ",\"height\":" + num(d.height));
        raw(",\"infantry\":" + std::string(d.infantry ? "true" : "false") + ",\"vehicle\":" + std::string(d.vehicle ? "true" : "false"));
        raw(",\"structure\":" + std::string(d.structure ? "true" : "false") + ",\"aaKind\":" + std::to_string(d.aaKind) + ",\"aaBarrels\":" + std::to_string(d.aaBarrels) + "}");
        raw(u + 1 < int(UnitType::COUNT) ? ",\n" : "\n");
    }
    raw("]}\n");
    FILE* f = std::fopen(path, "wb");
    if (!f) { std::perror(path); return 1; }
    std::fwrite(out.data(), 1, out.size(), f);
    std::fclose(f);
    std::printf("wrote %s (%zu bytes)\n", path, out.size());
    return 0;
}
