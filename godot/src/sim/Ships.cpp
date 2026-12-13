// Ship classes and the ships themselves: layouts (1944 fits), task groups, station keeping, PT-boat and
// destroyer torpedo attacks, naval gunnery and shells.
#include "World.hpp"
#include "AI.hpp"
#include <cstdio>
#include <cstring>

namespace pac {

// Dimensions are overall length, beam and draught; deckY is the main (or flight) deck above the waterline.
// bombHits / torpHits: how many 250 kg bombs or aerial torpedoes put her under, from size, subdivision and armour.
const ShipClassDef& shipClassDef(ShipClass c) {
    using N = Nation; using H = HullType;
    static const ShipClassDef d[] = {
        // cls                 side    hull   key       class                   code  len    beam   deckY draft maxKt turn  lag   bombs torps belt  torp  kts   range   name
        {ShipClass::Essex,     N::USN, H::CV, "cv_usn", "Essex class",          "CV", 262.f, 28.0f, 17.f, 8.5f, 32.7f, 1.2f, 22.f, 10.4f, 5.2f, 102, 0,  0,    0,      ""},
        {ShipClass::Shokaku,   N::IJN, H::CV, "cv_ijn", "Shokaku class",        "CV", 257.f, 26.0f, 15.f, 8.9f, 34.2f, 1.2f, 22.f, 8.0f,  4.5f, 165, 0,  0,    0,      ""},
        {ShipClass::Iowa,      N::USN, H::BB, "bb_usn", "Iowa class",           "BB", 270.f, 33.0f, 9.5f, 11.f, 32.5f, 1.4f, 26.f, 14.f,  9.0f, 307, 0,  0,    0,      ""},
        {ShipClass::Yamato,    N::IJN, H::BB, "bb_ijn", "Yamato class",         "BB", 263.f, 38.9f, 9.5f, 11.f, 27.0f, 1.3f, 28.f, 18.f,  12.f, 410, 0,  0,    0,      ""},
        {ShipClass::Baltimore, N::USN, H::CA, "ca_usn", "Baltimore class",      "CA", 205.f, 21.6f, 7.5f, 7.3f, 33.0f, 2.0f, 14.f, 5.0f,  3.5f, 152, 0,  0,    0,      ""},
        {ShipClass::Takao,     N::IJN, H::CA, "ca_ijn", "Takao class",          "CA", 204.f, 20.7f, 7.5f, 6.3f, 34.2f, 2.0f, 14.f, 5.0f,  3.5f, 127, 16, 48.f, 15000.f, "Type 93"},
        {ShipClass::Cleveland, N::USN, H::CL, "cl_usn", "Cleveland class",      "CL", 186.f, 20.2f, 7.5f, 7.5f, 32.5f, 2.2f, 12.f, 4.0f,  2.5f, 127, 0,  0,    0,      ""},
        {ShipClass::Agano,     N::IJN, H::CL, "cl_ijn", "Agano class",          "CL", 174.5f, 15.2f, 7.f, 5.6f, 35.0f, 2.4f, 11.f, 3.5f,  2.2f, 60,  8,  48.f, 15000.f, "Type 93"},
        {ShipClass::Fletcher,  N::USN, H::DD, "dd_usn", "Fletcher class",       "DD", 115.f, 12.0f, 7.f,  4.2f, 36.5f, 3.0f, 8.f,  2.5f,  1.6f, 0,   10, 45.f, 4100.f,  "Mk 15"},
        {ShipClass::Kagero,    N::IJN, H::DD, "dd_ijn", "Kagero class",         "DD", 118.5f, 10.8f, 6.5f, 3.8f, 35.0f, 3.2f, 8.f, 2.5f,  1.6f, 0,   8,  48.f, 15000.f, "Type 93"},
        {ShipClass::ElcoPT,    N::USN, H::PT, "pt_usn", "Elco 80-foot PT boat", "PT", 24.4f, 6.3f, 1.8f, 1.6f, 40.0f, 9.0f, 1.5f, 0.25f, 0.25f, 0, 4, 33.5f, 5700.f, "Mk 13"},
        {ShipClass::T14,       N::IJN, H::PT, "pt_ijn", "T-14 type Gyoraitei",  "PT", 15.0f, 3.7f, 1.4f, 0.8f, 33.0f, 10.f, 1.2f, 0.2f, 0.2f, 0,  2,  42.f, 2000.f,  "Type 91"},
    };
    return d[int(c) < int(ShipClass::COUNT) ? int(c) : 0];
}

const char* hullName(HullType h) {
    switch (h) {
    case HullType::PT: return "PT boat"; case HullType::DD: return "destroyer"; case HullType::CL: return "light cruiser";
    case HullType::CA: return "heavy cruiser"; case HullType::BB: return "battleship"; default: return "carrier";
    }
}

// ---------------- layouts ----------------
namespace {
int mount(Ship& s, V3 p, int kind, int barrels, int side) {
    AAMount m; m.local = p; m.kind = kind; m.barrels = barrels; m.side = side; s.aa.push_back(m);
    return int(s.aa.size()) - 1;
}
// a gun turret: the gun data, and its gunhouse as a structure box
Turret& turret(Ship& s, V3 p, int barrels, float cal, float kg, float mv, float reload, float range, float arcCenterDeg, float arcHalfDeg = 150) {
    Turret t; t.local = p; t.barrels = barrels; t.caliber = cal; t.shellKg = kg; t.mv = mv; t.reload = reload; t.range = range;
    t.arcCenter = arcCenterDeg * kDeg; t.arcHalf = arcHalfDeg * kDeg; t.train = t.arcCenter;
    s.turrets.push_back(t);
    const float hw = 1.2f + float(barrels) * cal * 0.0048f, hh = 2.2f + cal / 160.0f;
    s.structure.push_back({{p.x - hw * 1.2f, p.y - 1.0f, p.z - hw}, {p.x + hw * 1.2f, p.y + hh, p.z + hw}});
    return s.turrets.back();
}
// dual-purpose 5in/38 (or 12.7 cm) mount: an AA mount that also fires at ships
void dp(Ship& s, V3 p, int aaKind, int barrels, int side, float arcCenterDeg, float arcHalfDeg = 150) {
    const int ai = mount(s, p, aaKind, barrels, side);
    const bool us = aaKind == 0;
    Turret& t = turret(s, p, barrels, 127, us ? 25.0f : 23.0f, us ? 792.0f : aaKind == 8 ? 910.0f : 720.0f, us ? 4.0f : 6.0f, us ? 16600.0f : 14000.0f, arcCenterDeg, arcHalfDeg);
    t.aa = ai;
}
void box(Ship& s, V3 lo, V3 hi) { s.structure.push_back({lo, hi}); }

void layoutEssex(Ship& s) {
    // Essex class: island to starboard, 5in/38 twins fore and aft of it, single 5in on the port gallery, 40mm quads
    // at bow, stern and on sponsons, 20mm along the deck edges. Hydraulic arresting gear.
    s.deckAft = -130; s.deckFwd = 128; s.deckHalfW = 15.5f;
    s.island = {{-8, 17, 12.0f}, {32, 40, 18.5f}};
    s.wires = {-106, -100, -94, -88, -82, -76};
    for (float x : {38.0f, 24.0f, -12.0f, -26.0f}) dp(s, {x, 24, 13}, 0, 2, 1, x > 0 ? 0.0f : 180.0f, 160);
    for (float x : {80.0f, 60.0f, -70.0f, -90.0f}) mount(s, {x, 14.5f, -15.5f}, 0, 1, -1);
    mount(s, {118, 15, 0}, 1, 4, 0); mount(s, {-122, 14, 0}, 1, 4, 0);
    mount(s, {50, 15, 15.5f}, 1, 4, 1); mount(s, {-50, 15, 15.5f}, 1, 4, 1);
    mount(s, {30, 15, -16}, 1, 4, -1); mount(s, {-30, 15, -16}, 1, 4, -1); mount(s, {12, 32, 15}, 1, 4, 1);
    for (float x = -110; x <= 110; x += 44) { mount(s, {x, 15.5f, 16.5f}, 2, 1, 1); mount(s, {x + 20, 15.5f, -16.5f}, 2, 1, -1); }
}
void layoutShokaku(Ship& s) {
    // Shokaku class: a small island well forward to starboard, funnels trunked down and out to starboard, eight
    // twin 12.7cm/40 HA mounts on sponsons, triple 25mm in galleries. Kure-type wires and the landing lights aft.
    s.deckAft = -124; s.deckFwd = 118; s.deckHalfW = 14.5f;
    s.island = {{38, 15, 11.0f}, {52, 30, 15.0f}};
    for (int i = 0; i < 8; ++i) s.wires.push_back(-104.0f + 4.2f * float(i));
    s.wireHalfW = 10.5f;
    for (float x : {92.0f, 74.0f, -66.0f, -84.0f}) { mount(s, {x, 12.5f, 15.0f}, 3, 2, 1); mount(s, {x, 12.5f, -15.0f}, 3, 2, -1); }
    for (float x : {104.0f, 58.0f, 20.0f, -20.0f, -48.0f, -100.0f}) { mount(s, {x, 13.5f, 15.5f}, 4, 3, 1); mount(s, {x - 8, 13.5f, -15.5f}, 4, 3, -1); }
    mount(s, {-118, 13, 0}, 4, 3, 0); mount(s, {46, 31, 13}, 4, 3, 1);
    const float glide = std::tan(4.0f * kDeg);   // the sight line through both lamps is a 4 degree glide path
    for (int k = 0; k < 2; ++k) {
        const float zz = k == 0 ? -s.deckHalfW - 0.8f : s.deckHalfW + 0.8f;
        s.landingLights.push_back({{-72.0f, s.deckY + 0.6f, zz}, false});
        s.landingLights.push_back({{-86.0f, s.deckY + 0.6f + 14.0f * glide, zz}, true});
    }
}
void layoutIowa(Ship& s) {
    // Iowa: three triple 16in/50 Mk 7 (two forward, one aft), ten twin 5in/38, twenty quad 40mm, 20mm everywhere.
    s.island = {{-40, 9.5f, -8.5f}, {38, 24, 8.5f}};
    box(s, {18, 24, -4}, {32, 38, 4});                  // conning tower and the forward fire-control tower
    box(s, {2, 24, -3.5f}, {10, 33, 3.5f});            // funnels
    box(s, {-20, 24, -3.5f}, {-12, 32, 3.5f});
    for (V3 p : {V3{80, 11.5f, 0}, V3{61, 15.0f, 0}}) turret(s, p, 3, 406, 1225, 762, 30, 38700, 0);
    turret(s, {-82, 11.5f, 0}, 3, 406, 1225, 762, 30, 38700, 180);
    for (float x : {30.0f, 19.0f, 8.0f, -3.0f, -14.0f}) for (int sd : {-1, 1}) dp(s, {x, 14.5f, 12.5f * float(sd)}, 0, 2, sd, 90.0f * float(sd), 100);
    for (V3 p : {V3{104, 12, 0}, V3{96, 12.5f, 0}, V3{-104, 11.5f, 0}, V3{-110, 11, 0}}) mount(s, p, 1, 4, 0);
    for (float x : {45.0f, 38.0f, 23.0f, -26.0f, -34.0f, -44.0f, 60.0f, -62.0f}) for (int sd : {-1, 1}) mount(s, {x, 13.0f, 14.0f * float(sd)}, 1, 4, sd);
    for (float x : {90.0f, 70.0f, 50.0f, -50.0f, -70.0f, -95.0f}) for (int sd : {-1, 1}) mount(s, {x, 11.0f, 15.0f * float(sd)}, 2, 4, sd);
}
void layoutYamato(Ship& s) {
    // Yamato (1944-45): three triple 46cm/45 Type 94 (with Type 3 sanshiki AA shells), two triple 15.5cm (fore and aft
    // superfiring), twelve twin 12.7cm Type 89 HA, and a hundred-odd 25mm in triple mounts.
    s.island = {{-30, 9.5f, -11}, {34, 22, 11}};
    box(s, {16, 22, -5}, {30, 41, 5});                  // the tower bridge
    box(s, {-12, 22, -5}, {2, 34, 5});                  // the big raked funnel
    for (V3 p : {V3{62, 12.5f, 0}, V3{44, 16.5f, 0}}) turret(s, p, 3, 460, 1460, 780, 40, 42000, 0).sanshiki = true;
    turret(s, {-60, 12.5f, 0}, 3, 460, 1460, 780, 40, 42000, 180).sanshiki = true;
    turret(s, {32, 21, 0}, 3, 155, 55.9f, 920, 12, 27400, 0, 130);
    turret(s, {-42, 17, 0}, 3, 155, 55.9f, 920, 12, 27400, 180, 140);
    for (float x : {22.0f, 14.0f, 6.0f, -2.0f, -10.0f, -18.0f}) for (int sd : {-1, 1}) mount(s, {x, 15.5f, 13.5f * float(sd)}, 3, 2, sd);
    for (float x : {70.0f, 52.0f, 36.0f, 26.0f, -24.0f, -34.0f, -48.0f, -76.0f, -95.0f}) for (int sd : {-1, 1}) mount(s, {x, 11.5f, 16.0f * float(sd)}, 4, 3, sd);
    for (V3 p : {V3{28, 26, 4}, V3{28, 26, -4}, V3{-5, 30, 4}, V3{-5, 30, -4}, V3{100, 11, 0}, V3{-110, 10, 0}}) mount(s, p, 4, 3, 0);
}
void layoutBaltimore(Ship& s) {
    // Baltimore: three triple 8in/55 Mk 12, six twin 5in/38, twelve quad 40mm, 20mm.
    s.island = {{-30, 7.5f, -7}, {28, 18, 7}};
    box(s, {14, 18, -4}, {26, 30, 4});
    box(s, {0, 18, -3}, {8, 27, 3}); box(s, {-17, 18, -3}, {-9, 26, 3});
    turret(s, {56, 9.5f, 0}, 3, 203, 152, 762, 15, 27500, 0);
    turret(s, {43, 12.5f, 0}, 3, 203, 152, 762, 15, 27500, 0);
    turret(s, {-56, 9.5f, 0}, 3, 203, 152, 762, 15, 27500, 180);
    dp(s, {33, 15.5f, 0}, 0, 2, 0, 0); dp(s, {-42, 13.5f, 0}, 0, 2, 0, 180);
    for (float x : {8.0f, -8.0f}) for (int sd : {-1, 1}) dp(s, {x, 12.5f, 9.0f * float(sd)}, 0, 2, sd, 90.0f * float(sd), 110);
    mount(s, {72, 9.5f, 0}, 1, 4, 0); mount(s, {-74, 9, 0}, 1, 4, 0);
    for (float x : {28.0f, 18.0f, -2.0f, -20.0f, -30.0f}) for (int sd : {-1, 1}) mount(s, {x, 11.0f, 10.0f * float(sd)}, 1, 4, sd);
    for (float x : {64.0f, 36.0f, -36.0f, -64.0f}) for (int sd : {-1, 1}) mount(s, {x, 9.0f, 10.0f * float(sd)}, 2, 3, sd);
}
void layoutTakao(Ship& s) {
    // Takao: five twin 20.3cm/50 3rd Year Type No. 2 (three forward in a pyramid, No. 3 trained aft, two aft), the
    // massive bridge, the big trunked forward funnel, four twin 12.7cm HA, 25mm, and sixteen 61cm Type 93 tubes.
    s.island = {{-25, 7.5f, -7}, {38, 15, 7}};
    box(s, {22, 15, -6}, {38, 29, 6});                  // the bridge
    box(s, {-2, 15, -4.5f}, {12, 25, 4.5f});            // forward funnel
    box(s, {-16, 15, -2.5f}, {-10, 22, 2.5f});          // aft funnel
    turret(s, {72, 9.5f, 0}, 2, 203, 125.9f, 835, 15, 29400, 0);
    turret(s, {62, 13.0f, 0}, 2, 203, 125.9f, 835, 15, 29400, 0);
    turret(s, {51, 10.5f, 0}, 2, 203, 125.9f, 835, 15, 29400, 180, 125);
    turret(s, {-45, 12.5f, 0}, 2, 203, 125.9f, 835, 15, 29400, 180);
    turret(s, {-56, 9.5f, 0}, 2, 203, 125.9f, 835, 15, 29400, 180);
    for (float x : {12.0f, 2.0f}) for (int sd : {-1, 1}) mount(s, {x, 13.0f, 9.0f * float(sd)}, 3, 2, sd);
    for (float x : {30.0f, 20.0f, -6.0f, -22.0f, -32.0f}) for (int sd : {-1, 1}) mount(s, {x, 11.0f, 9.5f * float(sd)}, 4, 3, sd);
    mount(s, {82, 9, 0}, 4, 3, 0); mount(s, {-70, 8.5f, 0}, 4, 3, 0);
}
void layoutCleveland(Ship& s) {
    // Cleveland: four triple 6in/47, six twin 5in/38, 40mm quads and twins, 20mm.
    s.island = {{-20, 7.5f, -7}, {25, 17, 7}};
    box(s, {12, 17, -4}, {22, 27, 4});
    box(s, {-2, 17, -3}, {6, 25, 3}); box(s, {-14, 17, -3}, {-6, 25, 3});
    turret(s, {49, 9.5f, 0}, 3, 152, 59, 762, 6, 24000, 0);
    turret(s, {38, 12.5f, 0}, 3, 152, 59, 762, 6, 24000, 0);
    turret(s, {-38, 12.5f, 0}, 3, 152, 59, 762, 6, 24000, 180);
    turret(s, {-49, 9.5f, 0}, 3, 152, 59, 762, 6, 24000, 180);
    dp(s, {28, 15.5f, 0}, 0, 2, 0, 0); dp(s, {-28, 15.5f, 0}, 0, 2, 0, 180);
    for (float x : {6.0f, -6.0f}) for (int sd : {-1, 1}) dp(s, {x, 12.5f, 8.5f * float(sd)}, 0, 2, sd, 90.0f * float(sd), 110);
    mount(s, {60, 9.5f, 0}, 1, 4, 0); mount(s, {-62, 9, 0}, 1, 4, 0);
    for (int sd : {-1, 1}) { mount(s, {16, 11.5f, 9.5f * float(sd)}, 1, 4, sd); mount(s, {30, 10.5f, 9.0f * float(sd)}, 1, 2, sd); mount(s, {-30, 10.5f, 9.0f * float(sd)}, 1, 2, sd); mount(s, {0, 11.0f, 9.5f * float(sd)}, 1, 2, sd); }
    for (float x : {44.0f, -44.0f, 20.0f}) for (int sd : {-1, 1}) mount(s, {x, 9.0f, 9.5f * float(sd)}, 2, 3, sd);
}
void layoutAgano(Ship& s) {
    // Agano: three twin 15.2cm/50, two twin 8cm/60 Type 98 HA amidships, 25mm, eight 61cm Type 93 tubes.
    s.island = {{-15, 7, -5.5f}, {36, 14, 5.5f}};
    box(s, {25, 14, -4}, {36, 24, 4});
    box(s, {0, 14, -3.5f}, {10, 23, 3.5f});
    turret(s, {56, 9.0f, 0}, 2, 152, 45.4f, 850, 7, 21000, 0);
    turret(s, {46, 12.0f, 0}, 2, 152, 45.4f, 850, 7, 21000, 0);
    turret(s, {-46, 9.0f, 0}, 2, 152, 45.4f, 850, 7, 21000, 180);
    for (int sd : {-1, 1}) mount(s, {-4, 10.5f, 6.5f * float(sd)}, 7, 2, sd);
    for (float x : {32.0f, 18.0f, -18.0f, -30.0f}) for (int sd : {-1, 1}) mount(s, {x, 10.0f, 7.0f * float(sd)}, 4, 3, sd);
    mount(s, {-60, 8.5f, 0}, 4, 3, 0); mount(s, {66, 8.5f, 0}, 4, 2, 0);
}
void layoutFletcher(Ship& s) {
    // Fletcher: five single 5in/38 Mk 30 enclosed mounts (two forward, three aft), twin 40mm, 20mm, ten 21in tubes.
    s.island = {{8, 7, -3}, {22, 17, 3}};
    box(s, {-4, 7, -1.8f}, {0, 15.5f, 1.8f}); box(s, {-18, 7, -1.8f}, {-14, 15.5f, 1.8f});
    for (float x : {42.0f, 32.0f}) dp(s, {x, 9, 0}, 0, 1, 0, 0);
    for (float x : {-22.0f, -34.0f, -46.0f}) dp(s, {x, 9, 0}, 0, 1, 0, 180);
    for (float x : {4.0f, -10.0f}) { mount(s, {x, 10, 4.5f}, 1, 2, 1); mount(s, {x, 10, -4.5f}, 1, 2, -1); }
    mount(s, {16, 11, 4}, 2, 1, 1); mount(s, {16, 11, -4}, 2, 1, -1); mount(s, {-28, 10, 4}, 2, 1, 1); mount(s, {-28, 10, -4}, 2, 1, -1);
}
void layoutKagero(Ship& s) {
    // Kagero: three twin 12.7cm/50 Type 3 (low-angle: barrage fire only at aircraft), 25mm, eight 61cm Type 93 tubes.
    s.island = {{28, 6.5f, -3}, {40, 15, 3}};
    box(s, {12, 6.5f, -1.8f}, {17, 14, 1.8f}); box(s, {-4, 6.5f, -1.8f}, {1, 13.5f, 1.8f});
    dp(s, {48, 8.5f, 0}, 8, 2, 0, 0);
    dp(s, {-30, 10.5f, 0}, 8, 2, 0, 180); dp(s, {-40, 8.0f, 0}, 8, 2, 0, 180);
    for (float x : {8.0f, -14.0f}) { mount(s, {x, 9, 3.8f}, 4, 3, 1); mount(s, {x, 9, -3.8f}, 4, 3, -1); }
    mount(s, {26, 10, 0}, 4, 2, 0);
}
void layoutElco(Ship& s) {
    // Elco 80-foot PT: twin .50 in two scarf-ring turrets (port forward, starboard aft), 20mm Oerlikon on the stern,
    // four Mk 13 torpedoes on roll-off racks.
    s.island = {{0.5f, 1.8f, -1.6f}, {5.5f, 3.4f, 1.6f}};
    mount(s, {3.0f, 2.4f, -1.9f}, 5, 2, 0); mount(s, {-1.5f, 2.4f, 1.9f}, 5, 2, 0); mount(s, {-9.5f, 2.3f, 0}, 2, 1, 0);
}
void layoutT14(Ship& s) {
    // T-14 type gyoraitei: a 15 m plywood boat with two 45cm torpedoes dropped off the stern and a 25mm gun.
    s.island = {{0, 1.4f, -1.0f}, {3.0f, 2.6f, 1.0f}};
    mount(s, {4.5f, 2.0f, 0}, 4, 1, 0);
}
}  // namespace

int World::addShip(ShipClass c, const std::string& name, V3 pos, float heading, float speedKts) {
    const ShipClassDef& d = shipClassDef(c);
    Ship s;
    s.id = int(ships.size()); s.name = name; s.cls = c; s.hull = d.hull; s.side = d.side; s.carrier = d.hull == HullType::CV;
    s.pos = pos; s.heading = s.baseHeading = s.targetHeading = heading; s.speed = s.targetSpeed = speedKts * kKnot;
    s.length = d.length; s.beam = d.beam; s.deckY = d.deckY; s.draft = d.draft;
    s.deckAft = -d.length * 0.47f; s.deckFwd = d.length * 0.47f; s.deckHalfW = d.beam * 0.45f;
    s.turnRate = d.turnDeg * kDeg; s.maxSpeed = d.maxKts * kKnot;
    s.torpedoesLeft = d.torpedoes;
    s.phase = s.carrier ? 0.0f : rng.range(0, 20);   // (the carriers' deck motion is kept repeatable)
    switch (c) {
    case ShipClass::Essex: layoutEssex(s); break;
    case ShipClass::Shokaku: layoutShokaku(s); break;
    case ShipClass::Iowa: layoutIowa(s); break;
    case ShipClass::Yamato: layoutYamato(s); break;
    case ShipClass::Baltimore: layoutBaltimore(s); break;
    case ShipClass::Takao: layoutTakao(s); break;
    case ShipClass::Cleveland: layoutCleveland(s); break;
    case ShipClass::Agano: layoutAgano(s); break;
    case ShipClass::Fletcher: layoutFletcher(s); break;
    case ShipClass::Kagero: layoutKagero(s); break;
    case ShipClass::ElcoPT: layoutElco(s); break;
    default: layoutT14(s); break;
    }
    ships.push_back(std::move(s));
    return int(ships.size()) - 1;
}

namespace {
V3 stationAt(float bearingDeg, float r) { return {std::cos(bearingDeg * kDeg) * r, 0, std::sin(bearingDeg * kDeg) * r}; }
const char* usDD[] = {"Halvorsen", "Tarrant", "Becket", "Corwin", "Pendleton", "Rourke", "Ashby", "Delaney"};
const char* ijnDD[] = {"Kumokaze", "Yukigumo", "Asanami", "Hamagiri", "Hayagumo", "Kawagiri", "Shimokaze", "Akigiri"};
}

// A carrier task group in cruising disposition: the carrier as guide, cruisers (and now and then a battleship) on
// the 2,000 m circle, destroyers on the 3,500 m screen.
int World::addCarrierGroup(Nation side, V3 pos, float heading, float speedKts, bool battleship, bool cruisers) {
    const bool us = side == Nation::USN;
    const int cv = addShip(us ? ShipClass::Essex : ShipClass::Shokaku, us ? "USS Coral Strait (CV)" : "IJN Amagumo (CV)", pos, heading, speedKts);
    auto escort = [&](ShipClass c, const std::string& name, V3 st) {
        const V3 f{std::cos(heading), 0, std::sin(heading)}, r{-std::sin(heading), 0, std::cos(heading)};
        const int id = addShip(c, name, pos + f * st.x + r * st.z, heading, speedKts);
        ships[size_t(id)].order = ShipOrder::Screen; ships[size_t(id)].guide = cv; ships[size_t(id)].station = st;
    };
    if (cruisers) {
        escort(us ? ShipClass::Baltimore : ShipClass::Takao, us ? "USS Marquette (CA)" : "IJN Daisen (CA)", stationAt(60, 2000));
        escort(us ? ShipClass::Cleveland : ShipClass::Agano, us ? "USS Stamford (CL)" : "IJN Tokachi (CL)", stationAt(300, 2000));
    }
    if (battleship) escort(us ? ShipClass::Iowa : ShipClass::Yamato, us ? "USS Dakota (BB)" : "IJN Echigo (BB)", stationAt(180, 2100));
    // a full screen: four destroyers on the 3,500 m circle; a light one (a group stripped for another task): three,
    // two on the bows and one astern, the way the early-war groups steamed
    if (cruisers)
        for (int i = 0; i < 4; ++i)
            escort(us ? ShipClass::Fletcher : ShipClass::Kagero, std::string(us ? "USS " : "IJN ") + (us ? usDD[i] : ijnDD[i]) + " (DD)", stationAt(30.0f + 90.0f * float(i), 3500));
    else {
        const V3 st[3] = {{1800, 0, -1300}, {1800, 0, 1300}, {-2000, 0, 0}};
        for (int i = 0; i < 3; ++i)
            escort(us ? ShipClass::Fletcher : ShipClass::Kagero, std::string(us ? "USS " : "IJN ") + (us ? usDD[i] : ijnDD[i]) + " (DD)", st[i]);
    }
    return cv;
}

// A surface force without a carrier: a light cruiser leading destroyers in column, a heavy cruiser and, rarely, a
// battleship. Patrols round its centre and goes for enemy ships it finds.
int World::addSurfaceGroup(Nation side, V3 pos, float heading, float speedKts, bool cruisers, bool battleship) {
    const bool us = side == Nation::USN;
    const int guide = addShip(us ? ShipClass::Cleveland : ShipClass::Agano, us ? "USS Tolland (CL)" : "IJN Nagase (CL)", pos, heading, speedKts);
    ships[size_t(guide)].order = ShipOrder::Patrol; ships[size_t(guide)].patrolCenter = pos; ships[size_t(guide)].patrolRadius = 6000;
    int n = 0;
    auto follow = [&](ShipClass c, const std::string& name, V3 st) {
        const V3 f{std::cos(heading), 0, std::sin(heading)}, r{-std::sin(heading), 0, std::cos(heading)};
        const int id = addShip(c, name, pos + f * st.x + r * st.z, heading, speedKts);
        ships[size_t(id)].order = ShipOrder::Screen; ships[size_t(id)].guide = guide; ships[size_t(id)].station = st;
        ++n;
    };
    if (cruisers) follow(us ? ShipClass::Baltimore : ShipClass::Takao, us ? "USS Halleck (CA)" : "IJN Kasagi (CA)", {-700, 0, 0});
    if (battleship) follow(us ? ShipClass::Iowa : ShipClass::Yamato, us ? "USS Dakota (BB)" : "IJN Echigo (BB)", {-1500, 0, 0});
    for (int i = 0; i < 4; ++i)
        follow(us ? ShipClass::Fletcher : ShipClass::Kagero, std::string(us ? "USS " : "IJN ") + (us ? usDD[4 + i] : ijnDD[4 + i]) + " (DD)",
               i < 2 ? V3{900.0f + 600.0f * float(i), 0, (i % 2 ? 1.0f : -1.0f) * 700.0f} : V3{-2200.0f - 600.0f * float(i - 2), 0, 0});
    return guide;
}

int World::addPtBoats(Nation side, int count, V3 center, float radius) {
    int first = -1;
    for (int i = 0; i < count; ++i) {
        char nm[48];
        if (side == Nation::USN) std::snprintf(nm, sizeof nm, "PT-%d", 150 + int(rng.uniform() * 220));
        else std::snprintf(nm, sizeof nm, "IJN Gyoraitei %d", 400 + int(rng.uniform() * 300));
        const float a = rng.range(0, 2 * kPi);
        const int id = addShip(side == Nation::USN ? ShipClass::ElcoPT : ShipClass::T14, nm,
                               center + V3{std::cos(a), 0, std::sin(a)} * (radius * rng.range(0.3f, 0.9f)), rng.range(-kPi, kPi), 12);
        Ship& s = ships[size_t(id)];
        s.order = ShipOrder::Patrol; s.patrolCenter = center; s.patrolRadius = radius;
        if (first < 0) first = id;
    }
    return first;
}

// ---------------- steering ----------------
static float interceptHeading(V3 from, float speed, V3 tpos, V3 tvel, float* timeOut) {
    // collision course: solve |tpos + tvel t - from| = speed t
    const V3 d = tpos - from;
    const float a = dot(tvel, tvel) - speed * speed, b = 2 * dot(d, tvel), c = dot(d, d);
    float t = -1;
    if (std::fabs(a) < 1e-4f) t = b != 0 ? -c / b : -1;
    else { const float disc = b * b - 4 * a * c; if (disc >= 0) { const float r = std::sqrt(disc); const float t1 = (-b - r) / (2 * a), t2 = (-b + r) / (2 * a); t = t1 > 0 && (t2 < 0 || t1 < t2) ? t1 : t2; } }
    if (t <= 0) t = len(d) / std::max(speed, 1.0f);
    if (timeOut) *timeOut = t;
    const V3 p = tpos + tvel * t - from;
    return std::atan2(p.z, p.x);
}

void World::steerShip(Ship& s, float dt) {
    const ShipClassDef& d = s.def();
    const bool pt = s.hull == HullType::PT;
    s.orderTimer -= dt;
    float desHdg = s.baseHeading, desSpd = s.targetSpeed;
    auto enemyNear = [&](float range) {
        int best = -1; float bd = range;
        for (const Ship& o : ships) {
            if (o.side == s.side || o.sinking) continue;
            const float r = len(o.pos - s.pos);
            if (r < bd) { bd = r; best = o.id; }
        }
        return best;
    };
    switch (s.order) {
    case ShipOrder::Steady: desHdg = s.baseHeading; break;
    case ShipOrder::Screen: {
        if (s.guide < 0 || s.guide >= int(ships.size()) || ships[size_t(s.guide)].sinking) { s.order = ShipOrder::Patrol; s.patrolCenter = s.pos; break; }
        const Ship& g = ships[size_t(s.guide)];
        const V3 f = g.forward(), r{-f.z, 0, f.x};
        const V3 st = g.pos + f * s.station.x + r * s.station.z;
        const V3 aim = st + f * 900.0f - s.pos;
        desHdg = std::atan2(aim.z, aim.x);
        desSpd = clampf(g.speed + dot(st - s.pos, f) * 0.006f, 4 * kKnot, s.maxSpeed);
        // the surface force's destroyers go after enemy ships the force runs into
        if (g.order == ShipOrder::Patrol && s.torpedoesLeft > 0 && s.hull == HullType::DD) {
            const int e = enemyNear(d.torpRange * 0.9f + 2000);
            if (e >= 0) { s.order = ShipOrder::Attack; s.targetShip = e; }
        }
        break;
    }
    case ShipOrder::Patrol: {
        if (len(s.station - s.patrolCenter) > s.patrolRadius || s.orderTimer <= 0 || len(s.station - s.pos) < 250) {
            const float a = rng.range(0, 2 * kPi), r = s.patrolRadius * std::sqrt(rng.uniform());
            s.station = s.patrolCenter + V3{std::cos(a) * r, 0, std::sin(a) * r};
            s.orderTimer = pt ? 90.0f : 400.0f;
        }
        const V3 to = s.station - s.pos;
        desHdg = std::atan2(to.z, to.x); desSpd = (pt ? 14.0f : 18.0f) * kKnot;
        if (s.torpedoesLeft > 0 && (pt || s.hull == HullType::DD || s.hull == HullType::CL)) {
            const int e = enemyNear(pt ? 9000.0f : d.torpRange * 0.9f + 2000);
            if (e >= 0) { s.order = ShipOrder::Attack; s.targetShip = e; }
        }
        break;
    }
    case ShipOrder::Attack: {
        if (s.targetShip < 0 || ships[size_t(s.targetShip)].sinking || s.torpedoesLeft <= 0) { s.order = ShipOrder::Retire; s.orderTimer = 50; break; }
        const Ship& t = ships[size_t(s.targetShip)];
        float tt = 0;
        desHdg = interceptHeading(s.pos, s.maxSpeed, t.pos, t.velocity(), &tt);
        desSpd = s.maxSpeed;
        const float range = len(t.pos - s.pos);
        const float launch = pt ? 1600.0f : std::min(d.torpRange * 0.55f, 8000.0f);
        if (range < launch) {
            // the spread: half the load (a PT boat fires all four), aimed at the collision point for torpedo speed
            const float ts = d.torpKts * kKnot;
            float ttt = 0;
            const float aimHdg = interceptHeading(s.pos, ts, t.pos, t.velocity(), &ttt);
            const int n = pt ? s.torpedoesLeft : std::max(1, std::min(s.torpedoesLeft, d.torpedoes / 2));
            for (int k = 0; k < n; ++k) {
                Torpedo tp; tp.state = Torpedo::Running; tp.side = s.side; tp.owner = -100 - s.id; tp.ship = s.id;
                tp.heading = aimHdg + (float(k) - float(n - 1) * 0.5f) * (pt ? 3.0f : 2.0f) * kDeg + rng.normal() * 0.5f * kDeg;
                tp.speed = ts; tp.maxRun = d.torpRange; tp.armRun = 150;
                // warheads against the aerial torpedo's: Type 93 490 kg, Mk 15 375 kg, Mk 13 and Type 91 about 250 kg
                tp.warhead = !std::strcmp(d.torpName, "Type 93") ? 1.8f : !std::strcmp(d.torpName, "Mk 15") ? 1.4f : 1.0f;
                const V3 side = V3{-std::sin(s.heading), 0, std::cos(s.heading)} * ((k % 2 ? 1.0f : -1.0f) * s.beam * 0.4f);
                tp.pos = s.pos + side + V3{0, -2, 0}; tp.vel = V3{std::cos(tp.heading), 0, std::sin(tp.heading)} * ts;
                torpedoes.push_back(tp);
                spawnFx(FxKind::Splash, tp.pos, {}, 1.5f, 3.0f);
            }
            s.torpedoesLeft -= n;
            if (s.side == playerSide() || t.side == playerSide())
                say(s.name + ": torpedoes away at " + t.name, s.side == playerSide() ? Msg::Info : Msg::Warn);
            s.order = ShipOrder::Retire; s.orderTimer = pt ? 60.0f : 120.0f;
        }
        break;
    }
    case ShipOrder::Retire: {
        if (s.targetShip >= 0) { const V3 away = s.pos - ships[size_t(s.targetShip)].pos; desHdg = std::atan2(away.z, away.x); }
        desSpd = s.maxSpeed;
        if (s.orderTimer <= 0) {
            if (s.guide >= 0 && !pt && s.guide < int(ships.size()) && !ships[size_t(s.guide)].sinking) s.order = ShipOrder::Screen;
            else { s.order = ShipOrder::Patrol; s.orderTimer = 0; }
        }
        break;
    }
    }
    // comb the torpedo planes and the torpedo tracks: turn bows on (big ships); PT boats weave under air attack
    float threat = 1e9f;
    if (!pt) {
        for (auto& ap : aircraft) {
            const Aircraft& t = *ap;
            if (t.side == s.side || !t.alive() || t.status != Status::Flying || !(t.torpedoLoad && t.bombAboard) || t.pos.y > 400) continue;
            const float dd = len(t.pos - s.pos);
            if (dd < 6000 && dd < threat) { threat = dd; desHdg = std::atan2(t.pos.z - s.pos.z, t.pos.x - s.pos.x); }
        }
        for (const Torpedo& t : torpedoes)
            if (t.alive && t.state == Torpedo::Running && t.side != s.side && len(t.pos - s.pos) < 2200) { desHdg = t.heading + kPi; threat = 0; }
        if (threat < 1e8f && s.carrier) desSpd = std::max(desSpd, 30 * kKnot);
    } else {
        bool attacked = false;
        for (auto& ap : aircraft) {
            const Aircraft& t = *ap;
            if (t.side == s.side || !t.alive() || t.status != Status::Flying || t.pos.y > 900) continue;
            if (len(t.pos - s.pos) < 1800) { attacked = true; break; }
        }
        if (attacked) { s.weave += dt; desHdg += 0.6f * std::sin(s.weave * 0.8f); desSpd = s.maxSpeed; }
    }
    // shoal water: whatever the order, turn away from a reef or an island ahead (the navigator's job)
    if (!islands.empty()) {
        const V3 f{std::cos(s.heading), 0, std::sin(s.heading)};
        const float look = std::max(600.0f, s.length * 4.0f);
        for (float k : {0.5f, 1.0f}) {
            const V3 q = s.pos + f * (look * k);
            if (groundHeight(q.x, q.z) > -s.draft - 2.0f) {
                const int il = [&] { for (const Island& isl : islands) if (isl.inside(q.x, q.z)) return isl.id; return -1; }();
                if (il >= 0) {
                    const V3 away = s.pos - islands[size_t(il)].center;
                    desHdg = std::atan2(away.z, away.x);
                    desSpd = std::min(desSpd, s.maxSpeed * 0.5f);
                }
                break;
            }
        }
    }
    s.targetHeading = desHdg;
    if (s.order != ShipOrder::Steady) s.targetSpeed = std::min(desSpd, s.maxSpeed);
    if (!s.sinking && s.speed > 1) {
        const float err = wrapPi(s.targetHeading - s.heading);
        // the rudder goes over at once, but the swing builds up over seconds to tens of seconds
        const float rateCmd = clampf(err * (pt ? 1.2f : 0.4f), -s.turnRate, s.turnRate);
        s.yawRate += (rateCmd - s.yawRate) * std::min(1.0f, dt / d.yawLag);
        s.heading = wrapPi(s.heading + s.yawRate * dt);
    }
}

void World::stepShips(float dt) {
    for (Ship& s : ships) {
        const ShipClassDef& d = s.def();
        // seaway: small craft pitch and roll more, and quicker
        const float k = std::sqrt(262.0f / s.length), tk = std::sqrt(s.length / 262.0f);
        s.phase += dt;
        const float plane = s.hull == HullType::PT ? 3.5f * kDeg * clampf(s.speed / (25 * kKnot), 0, 1) : 0.0f;   // bow up on the plane
        s.pitch = 0.35f * kDeg * k * std::sin(2 * kPi * s.phase / (8.5f * tk + 1.2f)) + plane;
        s.roll = 0.6f * kDeg * k * std::sin(2 * kPi * s.phase / (11.0f * tk + 1.5f) + 1.0f) - s.yawRate * (s.hull == HullType::PT ? 1.4f : 0.6f)
                 + (s.integrity < 0.6f ? (0.6f - s.integrity) * 0.12f : 0) + std::min(s.flooding, 1.0f) * 9.0f * kDeg;
        s.heave = 0.25f * std::min(k, 2.0f) * std::sin(2 * kPi * s.phase / (7.0f * tk + 1.0f));
        steerShip(s, dt);
        s.integrity -= s.flooding * 0.00025f * dt;   // progressive flooding the pumps cannot hold
        s.flooding = std::max(0.0f, s.flooding - dt * 0.0006f);
        if (s.integrity < 0.5f) s.targetSpeed = std::min(s.targetSpeed, (s.hull == HullType::PT ? 8.0f : 12.0f) * kKnot);
        if (s.integrity <= 0.12f && !s.sinking) {
            s.sinking = true; s.targetSpeed = 0;
            say(s.name + (s.hull == HullType::PT ? " is burning and sinking" : " is dead in the water and settling"), goodFor(s.side == Nation::USN ? Nation::IJN : Nation::USN));
            if (s.hull == HullType::PT) s.fires.push_back({{0, s.deckY, 0}, 1.0f});
        }
        s.speed = approach(s.speed, s.targetSpeed, (s.hull == HullType::PT ? 0.6f : s.hull == HullType::DD ? 0.15f : 0.08f) * dt);
        s.pos += s.forward() * (s.speed * dt);
        const float sinkDepth = s.hull == HullType::PT ? 4.0f : 20.0f;
        s.pos.y = s.heave - (s.sinking ? std::min(sinkDepth, (0.12f - s.integrity) * 40.0f + 2.0f) : 0);
        if (s.sinking) s.integrity -= dt * (s.hull == HullType::PT ? 0.004f : 0.0004f);
        if (s.hull == HullType::PT) s.integrity -= dt * 0.004f * float(s.fires.size());   // a petrol fire in a plywood boat
        for (ShipFire& f : s.fires) f.intensity -= dt * (f.intensity > 0.9f ? -0.002f : 0.006f);   // damage control parties
        s.fires.erase(std::remove_if(s.fires.begin(), s.fires.end(), [](const ShipFire& f) { return f.intensity <= 0; }), s.fires.end());
        for (DeckHole& h : s.holes) h.repair = std::min(1.0f, h.repair + dt / 200.0f);   // plating over the hole
        if (!s.sinking) {
            stepAA(s.aa.data(), s.aa.size(), s.pos, s.rot(), s.velocity(), s.side, -100 - s.id, dt);
            shipGunnery(s, dt);
        }
        (void)d;
    }
    stepShells(dt);
}

// ---------------- gunnery ----------------
// Vacuum ballistics for the fire-control solution (the shells fly the same way), low-angle fire.
static bool elevationFor(float range, float mv, float& elev, float& tof) {
    const float s = kG * range / (mv * mv);
    if (s >= 1) return false;
    elev = 0.5f * std::asin(s);
    tof = range / (mv * std::cos(elev));
    return true;
}

void World::shipGunnery(Ship& s, float dt) {
    const Quat r = s.rot();
    const bool us = s.side == Nation::USN;
    for (Turret& t : s.turrets) {
        if (t.aa >= 0) t.health = s.aa[size_t(t.aa)].health;
        if (t.health <= 0) continue;
        t.cooldown -= dt;
        const V3 tp = s.toWorld(t.local);
        auto inArc = [&](V3 w) { const V3 l = r.unrotate(w - tp); return std::fabs(wrapPi(std::atan2(l.z, l.x) - t.arcCenter)) < t.arcHalf; };
        auto valid = [&](int id) {
            if (id < 0 || id >= int(ships.size())) return false;
            const Ship& o = ships[size_t(id)];
            if (o.side == s.side || o.sinking) return false;
            const float dd = len(o.pos - tp);
            return dd < t.range && dd > 250 && inArc(o.pos);
        };
        if (!valid(t.target)) {
            t.target = -1; t.spot = 1; float bd = 1e9f;
            for (const Ship& o : ships) if (valid(o.id)) {
                // the big guns go for the big ships; anything shoots at a PT boat that gets close
                const float dd = len(o.pos - tp) * (o.hull == HullType::PT && t.caliber > 160 ? 3.0f : 1.0f);
                if (dd < bd) { bd = dd; t.target = o.id; }
            }
        }
        // train toward the target (or the arc centre)
        float want = t.arcCenter;
        if (t.target >= 0) { const V3 l = r.unrotate(ships[size_t(t.target)].pos - tp); want = std::atan2(l.z, l.x); }
        const float trainRate = (t.caliber > 300 ? 2.0f : t.caliber > 150 ? 6.0f : 12.0f) * kDeg;
        t.train = wrapPi(t.train + clampf(wrapPi(want - t.train), -trainRate * dt, trainRate * dt));
        if (t.cooldown > 0) continue;
        if (t.target < 0) {
            // Yamato's Type 3 sanshiki: a barrage of incendiary shrapnel at aircraft formations out of range of the HA guns
            if (!t.sanshiki) continue;
            int best = -1; float bd = 26000;
            for (auto& ap : aircraft) {
                const Aircraft& a = *ap;
                if (a.side == s.side || !a.alive() || a.status != Status::Flying || a.pos.y < 300 || doomed(a)) continue;
                const float dd = len(a.pos - tp);
                if (dd > 7000 && dd < bd && inArc(a.pos)) { bd = dd; best = a.id; }
            }
            if (best < 0) continue;
            const Aircraft& a = ac(best);
            V3 aim = a.pos; float tf = bd / (t.mv * 0.85f);
            for (int it = 0; it < 3; ++it) { aim = a.pos + a.vel * tf; tf = len(aim - tp) / (t.mv * 0.85f); }
            t.cooldown = t.reload * 1.5f;
            for (int b = 0; b < t.barrels; ++b) {
                Shell sh; sh.pos = tp; sh.caliber = t.caliber; sh.kg = t.shellKg; sh.ship = s.id; sh.side = s.side; sh.sanshiki = true;
                const V3 dir = norm(aim - tp + V3{0, 0.5f * kG * tf * tf, 0} + V3{rng.normal(), rng.normal(), rng.normal()} * (bd * 0.012f));
                sh.vel = dir * t.mv; sh.fuze = tf * (1.0f + rng.normal() * 0.03f);
                shells.push_back(sh);
            }
            spawnFx(FxKind::GunFlash, tp + V3{std::cos(s.heading + t.train), 0.3f, std::sin(s.heading + t.train)} * 14.0f, s.velocity(), 0.5f, 40.0f);
            continue;
        }
        const Ship& o = ships[size_t(t.target)];
        // fire-control solution: lead the target's motion through the time of flight
        V3 aimPt = o.pos; float elev = 0, tof = 0;
        for (int it = 0; it < 3; ++it) {
            const V3 dlt = aimPt - tp; const float hr = std::sqrt(dlt.x * dlt.x + dlt.z * dlt.z);
            if (!elevationFor(hr, t.mv, elev, tof)) break;
            aimPt = o.pos + (o.velocity() - V3{}) * tof;
        }
        t.cooldown = t.reload * rng.range(0.95f, 1.2f);
        const V3 dlt = aimPt - tp; const float hr = std::sqrt(dlt.x * dlt.x + dlt.z * dlt.z);
        const V3 along = norm(V3{dlt.x, 0, dlt.z}), across{-along.z, 0, along.x};
        // the salvo's mean point of impact wanders by the range error until the spotters walk it on
        const float fc = us ? 0.6f : 1.0f;   // US radar fire control (Mk 8 / Mk 13 radar)
        const float mpiR = rng.normal() * hr * 0.010f * t.spot * fc, mpiD = rng.normal() * hr * 0.003f * t.spot * fc;
        t.spot = std::max(0.3f, t.spot * 0.72f);
        for (int b = 0; b < t.barrels; ++b) {
            const V3 hit = aimPt + along * (mpiR + rng.normal() * hr * 0.0035f) + across * (mpiD + rng.normal() * hr * 0.0012f);
            const V3 hd = hit - tp; const float hh = std::sqrt(hd.x * hd.x + hd.z * hd.z);
            float e2 = elev, tof2 = tof;
            if (!elevationFor(hh, t.mv, e2, tof2)) continue;
            Shell sh; sh.pos = tp; sh.caliber = t.caliber; sh.kg = t.shellKg; sh.ship = s.id; sh.side = s.side;
            const V3 hdir = norm(V3{hd.x, 0, hd.z});
            sh.vel = hdir * (t.mv * std::cos(e2)) + V3{0, t.mv * std::sin(e2), 0};
            shells.push_back(sh);
        }
        const V3 muzzle = tp + V3{std::cos(s.heading + t.train), 0.4f, std::sin(s.heading + t.train)} * (4.0f + t.caliber * 0.03f);
        spawnFx(FxKind::GunFlash, muzzle, s.velocity(), 0.25f + t.caliber * 0.0012f, 4.0f + t.caliber * 0.08f);
    }
}

void World::stepShells(float dt) {
    for (Shell& sh : shells) {
        if (!sh.alive) continue;
        sh.age += dt;
        sh.vel.y -= kG * dt;
        const V3 prev = sh.pos;
        sh.pos += sh.vel * dt;
        if (sh.sanshiki) {
            if (sh.age >= sh.fuze) {
                sh.alive = false;
                spawnFx(FxKind::Sanshiki, sh.pos, sh.vel * 0.15f, 4.0f, 60.0f);
                flakBurst(sh.pos, 9.0f, -100 - sh.ship);
            }
            continue;
        }
        if (sh.age < 0.2f) continue;
        // ships: inside the hull, or the superstructure
        for (Ship& s : ships) {
            if (s.id == sh.ship || (s.sinking && s.pos.y < -8)) continue;
            const V3 dd = sh.pos - s.pos;
            if (dd.x * dd.x + dd.z * dd.z > s.length * s.length * 0.36f) continue;
            const V3 l = s.toLocal(sh.pos);
            const float half = s.length * 0.48f;
            bool hit = l.x > -half && l.x < half && std::fabs(l.z) < s.beam * 0.5f && l.y < s.deckY && l.y > -2;
            if (!hit) for (const Box& b : s.structure) if (l.x > b.lo.x && l.x < b.hi.x && l.y > b.lo.y && l.y < b.hi.y && l.z > b.lo.z && l.z < b.hi.z) { hit = true; break; }
            if (!hit && l.x > s.island.lo.x && l.x < s.island.hi.x && l.y > s.island.lo.y && l.y < s.island.hi.y && l.z > s.island.lo.z && l.z < s.island.hi.z) hit = true;
            if (hit) { sh.alive = false; shellHit(s, sh, prev); break; }
        }
        if (!sh.alive) continue;
        const float gh = groundHeight(sh.pos.x, sh.pos.z);
        if (sh.pos.y <= std::max(gh, 0.0f)) {
            sh.alive = false;
            const float he = sh.kg * (sh.caliber > 300 ? 0.03f : 0.08f);
            if (gh > -0.5f) { groundBlast({sh.pos.x, gh, sh.pos.z}, he, -100 - sh.ship, false); continue; }
            spawnFx(FxKind::ShellSplash, {sh.pos.x, 0, sh.pos.z}, {}, 3.0f + sh.caliber * 0.008f, 4.0f + sh.caliber * 0.09f);
            // near misses: splinters through a PT boat's plywood, a big one opens a destroyer's seams
            for (Ship& s : ships) {
                if (s.side == sh.side || s.sinking) continue;
                const float r = len(V3{s.pos.x - sh.pos.x, 0, s.pos.z - sh.pos.z}) - s.beam * 0.5f;
                const float reach = 3.0f + sh.caliber * 0.05f;
                if (r < reach && (s.hull == HullType::PT || (s.hull == HullType::DD && sh.caliber > 150))) {
                    s.integrity -= (s.hull == HullType::PT ? 0.35f : 0.05f) * (1.0f - r / reach);
                    s.nearMisses++;
                }
            }
        }
        if (sh.age > 120) sh.alive = false;
    }
    shells.erase(std::remove_if(shells.begin(), shells.end(), [](const Shell& s) { return !s.alive; }), shells.end());
}

void World::shellHit(Ship& s, const Shell& sh, V3 at) {
    const ShipClassDef& d = s.def();
    const float pen = sh.caliber >= d.beltMm * 0.8f ? 1.0f : 0.35f;
    float dmg = std::pow(sh.kg / 250.0f, 0.7f) * 0.88f / d.bombHits * pen * (s.hull == HullType::BB ? 0.6f : 1.0f);
    if (s.hull == HullType::PT && sh.caliber >= 37) dmg = std::max(dmg, 0.7f);
    s.integrity -= dmg; s.shellHits++;
    const float sz = 3.0f + std::cbrt(sh.kg) * 1.6f;
    spawnFx(FxKind::Explosion, at, s.velocity(), 0.8f, sz);
    spawnFx(FxKind::Fireball, at + V3{0, 2, 0}, s.velocity() + V3{0, 4, 0}, 1.8f, sz * 0.7f);
    const V3 l = s.toLocal(at);
    const float knock = 2.0f + std::cbrt(sh.kg) * 0.9f;
    for (AAMount& m : s.aa) if (len(m.local - l) < knock) m.health = 0;
    for (Turret& t : s.turrets) if (len(t.local - l) < knock * 0.8f && rng.chance(pen)) t.health = 0;
    if (rng.chance(std::min(0.6f, sh.kg / 300.0f))) s.fires.push_back({{l.x, std::min(l.y, s.deckY), clampf(l.z, -s.beam * 0.4f, s.beam * 0.4f)}, 0.6f});
    if (s.shellHits == 1 || s.shellHits % 6 == 0 || sh.caliber > 300) {
        char buf[160];
        std::snprintf(buf, sizeof buf, "%s: hit by %.0f %s shellfire", s.name.c_str(), sh.caliber >= 100 ? sh.caliber / 10.0f : sh.caliber, sh.caliber >= 100 ? "cm" : "mm");
        say(buf, s.side == playerSide() ? Msg::Bad : Msg::Good);
    }
}

}  // namespace pac
