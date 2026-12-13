// Aircraft type data. Figures are period values rounded for a game (masses, areas, powers, armament, armour and
// tank protection); the airframe layout is built from a handful of shape numbers so parts, aerodynamic surfaces,
// contacts and the 3D model all agree.
#include "Aircraft.hpp"

namespace pac {

const char* partName(int p) {
    static const char* n[P_COUNT] = {
        "engine", "propeller", "oil tank", "oil cooler", "fuselage fuel tank", "left wing tank", "right wing tank",
        "pilot", "seat armour", "oil-tank armour", "windscreen",
        "left wing root", "left outer wing", "right wing root", "right outer wing",
        "forward fuselage", "rear fuselage", "left stabiliser", "right stabiliser", "fin",
        "left aileron", "right aileron", "left elevator", "right elevator", "rudder",
        "elevator cables", "rudder cables", "left aileron cables", "right aileron cables",
        "hydraulics", "left gear", "right gear", "tail hook",
        "left guns", "right guns", "cowl guns", "bomb", "rear gunner"};
    return (p >= 0 && p < P_COUNT) ? n[p] : "?";
}

const AmmoDef& ammoDef(int k) {
    //                         name       mass     mv    cal   pen0  heKg   incend tracer dragK
    static const AmmoDef d[A_COUNT] = {
        {".50 AP M2",           0.0458f, 870.f, 12.7f, 22.f, 0.f,     0.0f, false, 5.0e-4f},
        {".50 API M8",          0.0420f, 885.f, 12.7f, 20.f, 0.f,     1.0f, false, 5.3e-4f},
        {".50 APIT M20",        0.0420f, 885.f, 12.7f, 18.f, 0.f,     0.7f, true,  5.3e-4f},
        {"7.7mm ball",          0.0113f, 745.f, 7.7f,  8.f,  0.f,     0.0f, false, 7.6e-4f},
        {"7.7mm tracer",        0.0105f, 745.f, 7.7f,  6.f,  0.f,     0.3f, true,  7.8e-4f},
        {"7.7mm incendiary",    0.0105f, 750.f, 7.7f,  5.f,  0.f,     1.0f, false, 7.8e-4f},
        {"20mm HE Type 99-2",   0.1280f, 750.f, 20.f,  3.f,  0.010f,  0.6f, false, 5.2e-4f},
        {"20mm AP-T Type 99-2", 0.1280f, 750.f, 20.f,  18.f, 0.f,     0.2f, true,  5.2e-4f},
        {"20mm Oerlikon HE-T",  0.1230f, 830.f, 20.f,  4.f,  0.011f,  0.3f, true,  5.0e-4f},
        {"40mm Bofors HE-T",    0.8900f, 880.f, 40.f,  6.f,  0.068f,  0.3f, true,  3.0e-4f},
        {"5in/38 VT",           25.00f,  760.f, 127.f, 10.f, 3.30f,   0.0f, false, 1.0e-4f},
        {"fragment",            0.0080f, 900.f, 6.f,   6.f,  0.f,     0.0f, false, 2.0e-3f},
        {".30 M2 ball",         0.0099f, 850.f, 7.62f, 8.f,  0.f,     0.0f, false, 7.4e-4f},
        {".30 M2 AP",           0.0107f, 830.f, 7.62f, 11.f, 0.f,     0.0f, false, 7.2e-4f},
        {".30 M25 tracer",      0.0098f, 840.f, 7.62f, 6.f,  0.f,     0.3f, true,  7.6e-4f},
        {"25mm Type 96 HE-T",   0.2500f, 900.f, 25.f,  4.f,  0.016f,  0.3f, true,  4.6e-4f},
        {"12.7cm Type 89 HE",   23.00f,  720.f, 127.f, 10.f, 1.80f,   0.0f, false, 1.1e-4f},
        {"13.2mm Type 93 T",    0.0520f, 805.f, 13.2f, 18.f, 0.f,     0.3f, true,  5.2e-4f},
        {"8cm Type 98 HE",      6.000f,  900.f, 76.f,  8.f,  0.60f,   0.0f, false, 1.6e-4f},
        {"12.7cm Type 3 HE",    23.00f,  910.f, 127.f, 10.f, 1.80f,   0.0f, false, 1.1e-4f},
        {"90mm M1 VT",          10.60f,  823.f, 90.f,  10.f, 0.95f,   0.0f, false, 1.3e-4f},
        {"75mm M48 HE",         6.670f,  463.f, 75.f,  10.f, 0.67f,   0.0f, false, 2.0e-4f},
        {"37mm Type 94 HE",     0.645f,  600.f, 37.f,  6.f,  0.06f,   0.0f, false, 3.5e-4f},
    };
    return d[k < 0 || k >= A_COUNT ? 0 : k];
}

static Box box(float x0, float x1, float y0, float y1, float z0, float z1) {
    return {{std::min(x0, x1), std::min(y0, y1), std::min(z0, z1)}, {std::max(x0, x1), std::max(y0, y1), std::max(z0, z1)}};
}
static void part(AircraftDef& d, int p, PartKind k, Box b, float resist, float mass = 0, float hit = 1, int parent = -1) {
    PartDef& q = d.parts[p];
    q.present = true; q.kind = k; q.box = b; q.resist = resist; q.mass = mass; q.hitChance = hit; q.parent = parent;
}

// Chord and leading-edge x at spanwise station z (linear taper from the wing break outwards).
float Shape::chordAt(float z) const {
    float a = std::fabs(z);
    if (a <= innerSpan) return rootChord;
    return lerpf(rootChord, tipChord, (a - innerSpan) / (semiSpan - innerSpan));
}
float Shape::leAt(float z) const {   // a little sweep of the leading edge on the outer panel (the trailing edge is straighter)
    float c = chordAt(z);
    return wingLE - (rootChord - c) * leSweep;
}
float Shape::wingYAt(float z) const {
    float a = std::fabs(z);
    float y = wingY + std::min(a, innerSpan) * std::tan(dihedralInner);
    if (a > innerSpan) y += (a - innerSpan) * std::tan(dihedralOuter);
    return y;
}

static void build(AircraftDef& d) {
    const Shape& s = d.shape;
    const float engBack = s.noseX - 0.25f - s.engineLen;
    const float eyeY = s.eyeY;
    // ---- power plant ----
    part(d, P_ENGINE, PartKind::Engine, box(engBack, s.noseX - 0.25f, -s.cowlR * 0.9f, s.cowlR * 0.9f, -s.cowlR * 0.9f, s.cowlR * 0.9f), 35, 0);
    part(d, P_PROP, PartKind::Prop, box(s.propX - 0.15f, s.propX + 0.15f, -s.propR, s.propR, -s.propR, s.propR), 8, 0, 0.12f);
    part(d, P_OILTANK, PartKind::OilTank, box(engBack - 0.55f, engBack - 0.03f, -0.1f, 0.5f, -0.35f, 0.35f), 6);
    part(d, P_OILCOOLER, PartKind::OilCooler, box(engBack + 0.2f, engBack + 1.0f, -s.cowlR - 0.25f, -s.cowlR + 0.05f, -0.45f, 0.45f), 3, 0, 0.8f);
    // ---- fuel ----
    const float tx0 = s.wingLE - s.rootChord * 0.68f, tx1 = s.wingLE - s.rootChord * 0.12f;
    // wing tanks sit in the centre section between the fuselage and the wing break, following the wing's dihedral
    const float tz0 = s.fusHalfW + 0.15f, tz1 = std::max(tz0 + 0.4f, s.innerSpan - 0.15f);
    const float ty0 = std::min(s.wingYAt(tz0), s.wingYAt(tz1)) - 0.18f, ty1 = std::max(s.wingYAt(tz0), s.wingYAt(tz1)) + 0.16f;
    if (d.tankCap[1] > 0) part(d, P_FUEL_L, PartKind::FuelTank, box(tx0, tx1, ty0, ty1, -tz1, -tz0), 6);
    if (d.tankCap[2] > 0) part(d, P_FUEL_R, PartKind::FuelTank, box(tx0, tx1, ty0, ty1, tz0, tz1), 6);
    if (d.tankCap[0] > 0) part(d, P_FUEL_FUS, PartKind::FuelTank, s.fusTankBox, 6);
    // ---- crew and protection ----
    part(d, P_PILOT, PartKind::Pilot, box(s.cockpitX - 0.45f, s.cockpitX + 0.35f, -0.1f, eyeY + 0.15f, -0.3f, 0.3f), 6, 0, 0.65f);
    if (s.backArmorMM > 0) {
        part(d, P_ARMOR_BACK, PartKind::Armor, box(s.cockpitX - 0.58f, s.cockpitX - 0.52f, -0.25f, eyeY + 0.25f, -0.33f, 0.33f), 0);
        d.parts[P_ARMOR_BACK].armorMM = s.backArmorMM; d.parts[P_ARMOR_BACK].armorAxis = 0;
    }
    if (s.oilArmorMM > 0) {
        part(d, P_ARMOR_OIL, PartKind::Armor, box(engBack - 0.02f, engBack + 0.03f, -0.6f, 0.7f, -0.6f, 0.6f), 0);
        d.parts[P_ARMOR_OIL].armorMM = s.oilArmorMM; d.parts[P_ARMOR_OIL].armorAxis = 0;
    }
    part(d, P_WINDSCREEN, PartKind::Glass, box(s.cockpitX + 0.55f, s.cockpitX + 0.65f, eyeY - 0.28f, eyeY + 0.22f, -0.28f, 0.28f), 1);
    d.parts[P_WINDSCREEN].armorMM = s.glassMM; d.parts[P_WINDSCREEN].armorAxis = 0;
    // ---- airframe ----
    const float wingMassOuter = d.emptyMass * 0.035f, wingMassInner = d.emptyMass * 0.06f;
    for (int side = 0; side < 2; ++side) {
        const float sg = side == 0 ? -1.0f : 1.0f;
        const int inner = side == 0 ? P_WING_IN_L : P_WING_IN_R, outer = side == 0 ? P_WING_OUT_L : P_WING_OUT_R;
        const float zb = s.innerSpan, zt = s.semiSpan;
        part(d, inner, PartKind::Panel, box(s.wingLE - s.rootChord, s.wingLE, std::min(s.wingY, s.wingYAt(zb)) - 0.22f, std::max(s.wingY, s.wingYAt(zb)) + 0.2f, sg * s.fusHalfW, sg * zb), 1.5f, wingMassInner);
        d.parts[inner].sparX = s.wingLE - s.rootChord * 0.3f;
        part(d, outer, PartKind::Panel, box(s.leAt(zb) - s.chordAt(zb), s.leAt(zb), s.wingYAt(zb) - 0.2f, s.wingYAt(zt) + 0.12f, sg * zb, sg * zt), 1.2f, wingMassOuter, 1, inner);
        d.parts[outer].sparX = s.leAt((zb + zt) * 0.5f) - s.chordAt((zb + zt) * 0.5f) * 0.3f;
        const float za = zb + (zt - zb) * 0.35f, ze = zt - 0.25f, ca = s.chordAt((za + ze) * 0.5f);
        const float te = s.leAt((za + ze) * 0.5f) - ca;
        part(d, side == 0 ? P_AIL_L : P_AIL_R, PartKind::ControlSurface, box(te, te + ca * 0.25f, s.wingYAt(za) - 0.12f, s.wingYAt(ze) + 0.1f, sg * za, sg * ze), 0.5f, 12, 1, outer);
        part(d, side == 0 ? P_CABLE_AIL_L : P_CABLE_AIL_R, PartKind::Cable, box(s.wingLE - s.rootChord * 0.8f, s.wingLE - s.rootChord * 0.7f, s.wingY - 0.1f, s.wingY + 0.1f, sg * s.fusHalfW, sg * za), 0, 0, 0.15f);
        part(d, side == 0 ? P_GEAR_L : P_GEAR_R, PartKind::Gear, box(s.mainGearX - 0.45f, s.mainGearX + 0.45f, s.gearY, s.wingYAt(s.gearTrack * 0.5f) + 0.15f, sg * (s.gearTrack * 0.5f - 0.3f), sg * (s.gearTrack * 0.5f + 0.3f)), 4, 0, 0.5f, inner);
        const int stab = side == 0 ? P_STAB_L : P_STAB_R, elev = side == 0 ? P_ELEV_L : P_ELEV_R;
        part(d, stab, PartKind::Panel, box(s.stabLE - s.stabRoot, s.stabLE, s.stabY - 0.12f, s.stabY + 0.12f, sg * 0.2f, sg * s.stabSemi), 0.8f, d.emptyMass * 0.008f, 1, P_FUS_AFT);
        d.parts[stab].sparX = s.stabLE - s.stabRoot * 0.3f;
        part(d, elev, PartKind::ControlSurface, box(s.stabLE - s.stabRoot, s.stabLE - s.stabRoot * 0.6f, s.stabY - 0.1f, s.stabY + 0.1f, sg * 0.25f, sg * (s.stabSemi - 0.1f)), 0.5f, 6, 1, stab);
    }
    // fuselage boxes enclose the cockpit, tanks and engine: crossing them costs only skin, frames and longerons
    part(d, P_FUS_FWD, PartKind::Fuselage, box(s.cockpitX - 0.6f, engBack, s.fusBot, s.fusTop, -s.fusHalfW, s.fusHalfW), 1.0f);
    part(d, P_FUS_AFT, PartKind::Fuselage, box(s.tailX, s.cockpitX - 0.6f, s.fusBot * 0.65f, s.fusTop * 0.75f, -s.fusHalfW * 0.8f, s.fusHalfW * 0.8f), 0.8f, d.emptyMass * 0.07f);
    d.parts[P_FUS_AFT].sparX = 1e9f;   // longerons everywhere: every hit counts as structural
    part(d, P_FIN, PartKind::Panel, box(s.tailX + 0.1f, s.tailX + 0.1f + s.finChord, 0.3f, 0.3f + s.finH, -0.1f, 0.1f), 0.8f, d.emptyMass * 0.008f, 1, P_FUS_AFT);
    d.parts[P_FIN].sparX = s.tailX + 0.1f + s.finChord * 0.7f;
    part(d, P_RUDDER, PartKind::ControlSurface, box(s.tailX - 0.05f, s.tailX + 0.1f + s.finChord * 0.4f, 0.2f, 0.3f + s.finH, -0.08f, 0.08f), 0.5f, 8, 1, P_FIN);
    part(d, P_CABLE_ELEV, PartKind::Cable, box(s.stabLE, s.cockpitX - 0.5f, -0.25f, -0.05f, -0.3f, 0.3f), 0, 0, 0.12f);
    part(d, P_CABLE_RUD, PartKind::Cable, box(s.stabLE, s.cockpitX - 0.5f, -0.25f, -0.05f, -0.3f, 0.3f), 0, 0, 0.12f);
    part(d, P_HYDRAULICS, PartKind::Hydraulics, box(s.cockpitX + 0.1f, s.cockpitX + 0.9f, s.fusBot + 0.05f, s.fusBot + 0.4f, -0.4f, 0.4f), 2, 0, 0.35f);
    if (d.hasHook) part(d, P_HOOK, PartKind::Hook, box(s.tailX + 0.2f, s.tailX + 0.9f, -0.6f, -0.2f, -0.15f, 0.15f), 2, 0, 0.6f, P_FUS_AFT);

    // ---- aerodynamic surfaces ----
    auto addPanel = [&](int p, float z0, float z1, float incidence, Ctrl c, int ctrlPart, int cable, float sign, bool flap) {
        SurfaceDef sf;
        sf.part = p;
        const float zm = (z0 + z1) * 0.5f, chord = s.chordAt(zm);
        sf.pos = {s.leAt(zm) - chord * 0.25f, s.wingYAt(zm), zm};
        const float dih = std::fabs(zm) > s.innerSpan ? s.dihedralOuter : s.dihedralInner;
        const float sg = zm < 0 ? -1.0f : 1.0f;
        sf.up = norm(V3{0, std::cos(dih), -sg * std::sin(dih)});
        sf.area = std::fabs(z1 - z0) * chord;
        sf.aspect = d.span * d.span / d.wingArea;
        sf.clAlpha = 2 * kPi * sf.aspect / (sf.aspect + 2.2f);
        sf.incidence = incidence; sf.cl0 = s.camberCl; sf.clMax = s.clMax; sf.clMin = -s.clMax * 0.75f; sf.cd0 = 0.0075f;
        sf.ctrl = c; sf.ctrlPart = ctrlPart; sf.cablePart = cable; sf.ctrlSign = sign; sf.maxDefl = 20 * kDeg; sf.ctrlTau = 0.26f;
        sf.flap = flap;
        d.surfaces.push_back(sf);
    };
    const float inc = s.wingIncidence, wash = s.washout;
    // root panels include the area the fuselage covers (the fuselage carries lift there)
    addPanel(P_WING_IN_L, -s.innerSpan, 0.0f, inc, C_NONE, -1, -1, 1, true);
    addPanel(P_WING_IN_R, 0.0f, s.innerSpan, inc, C_NONE, -1, -1, 1, true);
    const float zm = s.innerSpan + (s.semiSpan - s.innerSpan) * 0.35f;
    addPanel(P_WING_OUT_L, -zm, -s.innerSpan, inc - wash * 0.4f, C_NONE, -1, -1, 1, true);
    addPanel(P_WING_OUT_R, s.innerSpan, zm, inc - wash * 0.4f, C_NONE, -1, -1, 1, true);
    addPanel(P_WING_OUT_L, -s.semiSpan, -zm, inc - wash, C_AILERON, P_AIL_L, P_CABLE_AIL_L, 1, false);
    addPanel(P_WING_OUT_R, zm, s.semiSpan, inc - wash, C_AILERON, P_AIL_R, P_CABLE_AIL_R, -1, false);
    // scale the wing panels to the published wing area
    float sum = 0; for (auto& sf : d.surfaces) sum += sf.area;
    for (auto& sf : d.surfaces) sf.area *= d.wingArea / sum;
    for (int side = 0; side < 2; ++side) {
        SurfaceDef st; const float sg = side == 0 ? -1.0f : 1.0f;
        st.part = side == 0 ? P_STAB_L : P_STAB_R;
        st.pos = {s.stabLE - s.stabRoot * 0.3f, s.stabY, sg * s.stabSemi * 0.45f};
        st.area = s.stabArea * 0.5f; st.aspect = 4.2f; st.clAlpha = 2 * kPi * 4.2f / 6.4f;
        st.incidence = s.stabIncidence; st.clMax = 1.1f; st.clMin = -1.1f; st.cd0 = 0.008f;
        st.ctrl = C_ELEVATOR; st.ctrlPart = side == 0 ? P_ELEV_L : P_ELEV_R; st.cablePart = P_CABLE_ELEV; st.ctrlSign = -1;
        st.maxDefl = 25 * kDeg; st.ctrlTau = 0.5f;
        d.surfaces.push_back(st);
    }
    SurfaceDef fin;
    fin.part = P_FIN; fin.pos = {s.tailX + s.finChord * 0.45f, 0.3f + s.finH * 0.4f, 0}; fin.up = {0, 0, 1};
    fin.area = s.finArea; fin.aspect = 1.6f; fin.clAlpha = 2 * kPi * 1.6f / 3.8f; fin.clMax = 1.0f; fin.clMin = -1.0f; fin.cd0 = 0.008f;
    fin.incidence = 0; fin.ctrl = C_RUDDER; fin.ctrlPart = P_RUDDER; fin.cablePart = P_CABLE_RUD; fin.ctrlSign = -1; fin.maxDefl = 25 * kDeg; fin.ctrlTau = 0.5f;
    d.surfaces.push_back(fin);
    // fuselage: weak lift / side force
    SurfaceDef fh; fh.part = P_FUS_FWD; fh.pos = {s.cockpitX + 0.9f, 0, 0}; fh.area = (s.noseX - s.tailX) * s.fusHalfW * 0.9f;
    fh.aspect = 0.5f; fh.clAlpha = 0.9f; fh.clMax = 0.5f; fh.clMin = -0.5f; fh.cd0 = 0.0f; fh.oswald = 1.0f; d.surfaces.push_back(fh);
    SurfaceDef fv = fh; fv.up = {0, 0, 1}; fv.area = (s.noseX - s.tailX) * (s.fusTop - s.fusBot) * 0.5f; fv.pos = {s.cockpitX + 0.6f, 0, 0};
    d.surfaces.push_back(fv);

    // ---- contacts ----
    d.mainGear[0] = {s.mainGearX, s.gearY, -s.gearTrack * 0.5f};
    d.mainGear[1] = {s.mainGearX, s.gearY, s.gearTrack * 0.5f};
    d.tailGear = {s.tailGearX, s.tailGearY, 0};
    d.hookPoint = {s.tailX + 0.1f, s.tailGearY - 0.25f, 0};   // hook tip, extended
    const float tipX = s.leAt(s.semiSpan) - s.tipChord * 0.5f;
    d.hardPoints = {{tipX, s.wingYAt(s.semiSpan), -s.semiSpan}, {tipX, s.wingYAt(s.semiSpan), s.semiSpan},
                    {s.noseX, 0, 0}, {s.propX, -s.propR, 0}, {s.tailX, 0.2f, 0}, {s.tailX + 0.5f, 0.3f + s.finH, 0},
                    {0, s.fusBot, 0}, {s.cockpitX, s.fusTop + 0.4f, 0}, {s.wingLE - s.rootChord, s.wingY - 0.2f, 0},
                    {s.stabLE - s.stabRoot * 0.5f, s.stabY, -s.stabSemi}, {s.stabLE - s.stabRoot * 0.5f, s.stabY, s.stabSemi}};
    d.eye = {s.cockpitX, eyeY, 0};
}

static GunDef gun(V3 p, float rof, int ammo, int part, float conv, std::vector<uint8_t> belt, bool sync = false) {
    GunDef g; g.pos = p; g.rof = rof; g.ammo = ammo; g.part = part; g.convergence = conv; g.belt = std::move(belt); g.synchronized = sync;
    return g;
}

// Vought F4U-1D Corsair (1944): R-2800-8W with water injection, inverted gull wing so the short main gear could
// clear the huge propeller, cockpit far aft behind the 237-gallon fuselage tank (the wing tanks of the -1 were
// deleted), six .50s, armour behind the pilot and under the oil tank, bullet-resistant windscreen.
static AircraftDef makeF4U() {
    AircraftDef d;
    d.type = Type::F4U; d.nation = Nation::USN; d.name = "Vought F4U-1D Corsair"; d.nickname = "Corsair";
    d.emptyMass = 4400; d.pilotMass = 90; d.designMass = 5450; d.inertia = {12000, 28500, 19500};
    d.ultimateG = 11.25f; d.vne = 435 * kKnot; d.gearLimit = 230 * kKnot; d.flapLimit = 125 * kKnot;
    d.span = 12.49f; d.wingArea = 29.17f; d.parasiteCdA = 0.255f; d.gearCdA = 0.38f; d.flapCdA = 0.85f;
    d.selfSealing = true; d.co2Purge = false; d.extinguisher = false; d.gSuit = true; d.stiffQ = 11000;
    d.approachKt = 87; d.wingFoldZ = 2.75f; d.crew = 1;
    EngineDef& e = d.engine;
    e.name = "P&W R-2800-8W Double Wasp"; e.powerW = 1491e3f; e.wepW = 1678e3f; e.wepSeconds = 300; e.critAlt = 6700;
    e.rpmMax = 2700; e.cylinders = 18; e.propRadius = 2.03f; e.propGear = 0.5f; e.propEff = 0.84f; e.staticThrust = 30000;
    e.oilL = 76; e.bsfc = 0.30f; e.coolingK = 1.05f;
    Shape& s = d.shape;
    s.noseX = 3.75f; s.tailX = -6.3f; s.fusHalfW = 0.66f; s.fusTop = 0.85f; s.fusBot = -0.95f; s.cockpitX = -1.25f; s.eyeY = 1.15f;
    s.wingLE = 0.82f; s.rootChord = 2.9f; s.tipChord = 1.45f; s.semiSpan = 6.245f; s.innerSpan = 1.85f; s.wingY = -0.35f; s.leSweep = 0.35f;
    s.dihedralInner = -15 * kDeg; s.dihedralOuter = 8.5f * kDeg; s.wingIncidence = 1.5f * kDeg; s.washout = 2.0f * kDeg; s.camberCl = 0.13f; s.clMax = 1.55f;
    s.stabLE = -4.75f; s.stabSemi = 2.6f; s.stabRoot = 1.5f; s.stabTip = 0.85f; s.stabY = 0.25f; s.stabArea = 5.8f; s.stabIncidence = -1.0f * kDeg;
    s.finH = 1.85f; s.finChord = 1.5f; s.finArea = 2.4f;
    s.engineLen = 1.85f; s.cowlR = 0.7f; s.propX = 3.9f; s.propR = 2.03f; s.blades = 3;
    s.mainGearX = 0.55f; s.gearY = -2.5f; s.gearTrack = 3.7f; s.tailGearX = -5.6f; s.tailGearY = -0.85f;
    s.fusTankBox = box(-0.85f, 0.55f, -0.3f, 0.6f, -0.5f, 0.5f);   // between the firewall and the cockpit
    s.backArmorMM = 9.5f; s.oilArmorMM = 6.4f; s.glassMM = 19.0f;
    s.colorTop = {0.20f, 0.27f, 0.37f}; s.colorBottom = {0.85f, 0.86f, 0.86f};   // sea blue over insignia white
    d.tankCap[0] = 897; d.tankCap[1] = 0; d.tankCap[2] = 0;
    build(d);
    std::vector<uint8_t> belt{A_50_API, A_50_AP, A_50_API, A_50_TR};
    for (int side = 0; side < 2; ++side)
        for (int i = 0; i < 3; ++i) {
            const float z = (side ? 1.0f : -1.0f) * (3.05f + 0.3f * float(i));
            d.guns.push_back(gun({1.0f - 0.06f * float(i), s.wingYAt(z) + 0.05f, z}, 13.0f, i == 2 ? 375 : 400, side ? P_GUNS_R : P_GUNS_L, 300, belt));
        }
    part(d, P_GUNS_L, PartKind::Guns, box(-1.1f, 0.95f, s.wingYAt(3.0f) - 0.25f, s.wingYAt(3.8f) + 0.2f, -3.85f, -2.9f), 5, 0, 0.6f, P_WING_OUT_L);
    part(d, P_GUNS_R, PartKind::Guns, box(-1.1f, 0.95f, s.wingYAt(3.0f) - 0.25f, s.wingYAt(3.8f) + 0.2f, 2.9f, 3.85f), 5, 0, 0.6f, P_WING_OUT_R);
    return d;
}

// Douglas SBD-5 Dauntless (1943-44): the dive bomber that won Midway. R-1820-60 Cyclone, perforated split dive
// flaps above and below the trailing edge (the lower halves double as landing flaps), 1,000 lb bomb on a
// displacement yoke that swings it clear of the propeller, two synchronised .50s in the nose, twin .30s for the
// radioman-gunner, self-sealing wing tanks, pilot armour and bullet-resistant glass.
static AircraftDef makeSBD() {
    AircraftDef d;
    d.type = Type::SBD; d.nation = Nation::USN; d.name = "Douglas SBD-5 Dauntless"; d.nickname = "Dauntless";
    d.emptyMass = 3050; d.pilotMass = 90; d.designMass = 4800; d.inertia = {9500, 21000, 15000};
    d.ultimateG = 11.0f; d.vne = 330 * kKnot; d.gearLimit = 150 * kKnot; d.flapLimit = 120 * kKnot;
    d.span = 12.66f; d.wingArea = 30.19f; d.parasiteCdA = 0.62f; d.gearCdA = 0.34f; d.flapCdA = 0.8f; d.diveBrakeCdA = 2.4f;
    d.selfSealing = true; d.co2Purge = false; d.extinguisher = false; d.gSuit = false; d.stiffQ = 11000;
    d.bombKg = 454; d.approachKt = 75; d.crew = 2;
    EngineDef& e = d.engine;
    e.name = "Wright R-1820-60 Cyclone"; e.powerW = 820e3f; e.wepW = 895e3f; e.wepSeconds = 300; e.critAlt = 4200;
    e.rpmMax = 2500; e.cylinders = 9; e.propRadius = 1.65f; e.propGear = 0.5625f; e.propEff = 0.8f; e.staticThrust = 18500;
    e.oilL = 60; e.bsfc = 0.31f; e.coolingK = 1.0f;
    Shape& s = d.shape;
    s.noseX = 3.4f; s.tailX = -6.6f; s.fusHalfW = 0.62f; s.fusTop = 0.95f; s.fusBot = -0.9f; s.cockpitX = -0.35f; s.eyeY = 1.1f;
    s.wingLE = 0.95f; s.rootChord = 3.25f; s.tipChord = 1.35f; s.semiSpan = 6.33f; s.innerSpan = 1.6f; s.wingY = -0.6f; s.leSweep = 0.8f;
    s.dihedralInner = 0; s.dihedralOuter = 6.5f * kDeg; s.wingIncidence = 2.0f * kDeg; s.washout = 2.5f * kDeg; s.camberCl = 0.15f; s.clMax = 1.5f;
    s.stabLE = -4.95f; s.stabSemi = 2.4f; s.stabRoot = 1.5f; s.stabTip = 0.9f; s.stabY = 0.15f; s.stabArea = 5.6f; s.stabIncidence = -1.0f * kDeg;
    s.finH = 1.9f; s.finChord = 1.6f; s.finArea = 2.5f;
    s.engineLen = 1.4f; s.cowlR = 0.72f; s.propX = 3.5f; s.propR = 1.65f; s.blades = 3;
    s.mainGearX = 0.6f; s.gearY = -1.95f; s.gearTrack = 3.75f; s.tailGearX = -5.9f; s.tailGearY = -0.55f;
    s.backArmorMM = 9.5f; s.oilArmorMM = 0; s.glassMM = 19.0f;
    s.colorTop = {0.20f, 0.27f, 0.37f}; s.colorBottom = {0.85f, 0.86f, 0.86f};
    d.tankCap[0] = 0; d.tankCap[1] = 480; d.tankCap[2] = 480;
    build(d);
    std::vector<uint8_t> b50{A_50_API, A_50_AP, A_50_TR};
    d.guns.push_back(gun({2.2f, 0.66f, -0.25f}, 12.5f, 360, P_GUNS_COWL, 0, b50, true));
    d.guns.push_back(gun({2.2f, 0.66f, 0.25f}, 12.5f, 360, P_GUNS_COWL, 0, b50, true));
    part(d, P_GUNS_COWL, PartKind::Guns, box(1.0f, 2.3f, 0.45f, 0.85f, -0.35f, 0.35f), 5, 0, 0.6f);
    part(d, P_BOMB, PartKind::Bomb, box(-0.7f, 1.2f, -1.4f, -0.95f, -0.22f, 0.22f), 20, 454, 0.9f);
    part(d, P_GUNNER, PartKind::Gunner, box(-2.3f, -1.5f, -0.1f, 1.05f, -0.32f, 0.32f), 6, 0, 0.6f);
    d.gunnerPos = {-2.05f, 1.2f, 0}; d.gunnerBelt = {A_30_BALL, A_30_AP, A_30_TR}; d.gunnerRounds = 2000;
    return d;
}

// Nakajima B5N2 Type 97 carrier attack bomber "Kate" (1941-44): three crew under a long greenhouse, Sakae 11,
// wide-track inward-retracting gear, wings that fold upward outboard of the gear, a Type 91 Mod 2 aerial torpedo
// (838 kg) on a rack under the fuselage, one flexible 7.7 mm for the radioman. No armour, no self-sealing tanks.
static AircraftDef makeB5N() {
    AircraftDef d;
    d.type = Type::B5N; d.nation = Nation::IJN; d.name = "Nakajima B5N2 Type 97"; d.nickname = "Kate";
    d.emptyMass = 2550; d.pilotMass = 75; d.designMass = 3800; d.inertia = {11000, 21000, 14000};
    d.ultimateG = 9.0f; d.vne = 300 * kKnot; d.gearLimit = 130 * kKnot; d.flapLimit = 110 * kKnot;
    d.span = 15.52f; d.wingArea = 37.7f; d.parasiteCdA = 0.50f; d.gearCdA = 0.32f; d.flapCdA = 0.8f;
    d.selfSealing = false; d.co2Purge = false; d.extinguisher = false; d.gSuit = false; d.stiffQ = 10000;
    d.bombKg = 838; d.torpedo = true; d.approachKt = 63; d.wingFoldZ = 4.9f; d.crew = 3;
    EngineDef& e = d.engine;
    e.name = "Nakajima Sakae 11"; e.powerW = 715e3f; e.wepW = 746e3f; e.wepSeconds = 300; e.critAlt = 3000;
    e.rpmMax = 2550; e.cylinders = 14; e.propRadius = 1.6f; e.propGear = 0.583f; e.propEff = 0.8f; e.staticThrust = 15500;
    e.oilL = 50; e.bsfc = 0.30f; e.coolingK = 1.0f;
    Shape& s = d.shape;
    s.noseX = 3.0f; s.tailX = -7.2f; s.fusHalfW = 0.62f; s.fusTop = 0.95f; s.fusBot = -0.85f; s.cockpitX = 0.05f; s.eyeY = 1.05f;
    s.wingLE = 0.9f; s.rootChord = 3.0f; s.tipChord = 1.5f; s.semiSpan = 7.76f; s.innerSpan = 2.0f; s.wingY = -0.6f; s.leSweep = 0.45f;
    s.dihedralInner = 0; s.dihedralOuter = 6.5f * kDeg; s.wingIncidence = 2.0f * kDeg; s.washout = 2.5f * kDeg; s.camberCl = 0.16f; s.clMax = 1.55f;
    s.stabLE = -5.4f; s.stabSemi = 2.6f; s.stabRoot = 1.6f; s.stabTip = 0.9f; s.stabY = 0.15f; s.stabArea = 6.4f; s.stabIncidence = -1.0f * kDeg;
    s.finH = 1.95f; s.finChord = 1.9f; s.finArea = 2.9f;
    s.engineLen = 1.4f; s.cowlR = 0.62f; s.propX = 3.1f; s.propR = 1.6f; s.blades = 3;
    s.mainGearX = 0.5f; s.gearY = -1.85f; s.gearTrack = 4.0f; s.tailGearX = -6.7f; s.tailGearY = -0.5f;
    s.backArmorMM = 0; s.oilArmorMM = 0; s.glassMM = 0;
    s.colorTop = {0.20f, 0.27f, 0.20f}; s.colorBottom = {0.62f, 0.62f, 0.56f};   // dark green over grey
    d.tankCap[0] = 0; d.tankCap[1] = 580; d.tankCap[2] = 580;
    build(d);
    part(d, P_BOMB, PartKind::Bomb, box(-1.9f, 2.0f, -1.3f, -0.85f, -0.25f, 0.25f), 20, 838, 0.9f);   // the torpedo
    part(d, P_GUNNER, PartKind::Gunner, box(-2.5f, -1.7f, -0.1f, 1.0f, -0.32f, 0.32f), 6, 0, 0.6f);
    d.gunnerPos = {-2.3f, 1.15f, 0}; d.gunnerBelt = {A_77_BALL, A_77_INC, A_77_TR}; d.gunnerRounds = 582;
    return d;
}

// Mitsubishi A6M5 Zero (1943-44): light, long-ranged, superb at low speed; heavy ailerons at high speed, no
// armour, no self-sealing tanks, two 7.7 mm in the cowl and two 20 mm cannon in the wings.
static AircraftDef makeA6M() {
    AircraftDef d;
    d.type = Type::A6M; d.nation = Nation::IJN; d.name = "Mitsubishi A6M5 Zero"; d.nickname = "Zeke";
    d.emptyMass = 2040; d.pilotMass = 75; d.designMass = 2700; d.inertia = {4800, 11500, 8000};
    d.ultimateG = 10.5f; d.vne = 360 * kKnot; d.gearLimit = 140 * kKnot; d.flapLimit = 120 * kKnot;
    d.span = 11.0f; d.wingArea = 21.3f; d.parasiteCdA = 0.205f; d.gearCdA = 0.25f; d.flapCdA = 0.6f;
    d.selfSealing = false; d.co2Purge = false; d.extinguisher = false; d.gSuit = false; d.stiffQ = 7000;
    EngineDef& e = d.engine;
    e.name = "Nakajima Sakae 21"; e.powerW = 830e3f; e.wepW = 0; e.critAlt = 5500;
    e.rpmMax = 2750; e.cylinders = 14; e.propRadius = 1.55f; e.propGear = 0.583f; e.propEff = 0.81f; e.staticThrust = 15500;
    e.oilL = 50; e.bsfc = 0.30f; e.coolingK = 1.0f;
    Shape& s = d.shape;
    s.noseX = 3.05f; s.tailX = -6.05f; s.fusHalfW = 0.55f; s.fusTop = 0.85f; s.fusBot = -0.85f; s.cockpitX = -0.2f; s.eyeY = 0.95f;
    s.wingLE = 0.74f; s.rootChord = 2.6f; s.tipChord = 1.15f; s.semiSpan = 5.5f; s.innerSpan = 2.2f; s.wingY = -0.55f;
    s.dihedralInner = 6 * kDeg; s.dihedralOuter = 6 * kDeg; s.wingIncidence = 1.5f * kDeg; s.washout = 2.5f * kDeg; s.camberCl = 0.15f; s.clMax = 1.55f;
    s.stabLE = -4.6f; s.stabSemi = 2.0f; s.stabRoot = 1.3f; s.stabTip = 0.8f; s.stabY = 0.1f; s.stabArea = 4.4f; s.stabIncidence = -1.0f * kDeg;
    s.finH = 1.55f; s.finChord = 1.4f; s.finArea = 1.9f;
    s.engineLen = 1.4f; s.cowlR = 0.62f; s.propX = 2.95f; s.propR = 1.55f; s.blades = 3;
    s.mainGearX = 0.45f; s.gearY = -1.75f; s.gearTrack = 3.6f; s.tailGearX = -5.6f; s.tailGearY = -0.48f;
    s.fusTankBox = box(0.15f, 0.95f, -0.3f, 0.55f, -0.4f, 0.4f);   // ahead of the cockpit, above the wing
    s.backArmorMM = 0; s.oilArmorMM = 0; s.glassMM = 0;
    s.colorTop = {0.20f, 0.27f, 0.20f}; s.colorBottom = {0.62f, 0.62f, 0.56f};   // dark green over grey
    d.tankCap[0] = 140; d.tankCap[1] = 190; d.tankCap[2] = 190;
    d.approachKt = 68; d.wingFoldZ = 5.0f; d.crew = 1;
    build(d);
    std::vector<uint8_t> b77{A_77_BALL, A_77_INC, A_77_TR}, b20{A_20_HE, A_20_HE, A_20_AP};
    d.guns.push_back(gun({2.1f, 0.62f, -0.18f}, 13.0f, 700, P_GUNS_COWL, 0, b77, true));
    d.guns.push_back(gun({2.1f, 0.62f, 0.18f}, 13.0f, 700, P_GUNS_COWL, 0, b77, true));
    d.guns.push_back(gun({0.95f, s.wingYAt(2.6f) + 0.02f, -2.6f}, 8.0f, 125, P_GUNS_L, 230, b20));
    d.guns.push_back(gun({0.95f, s.wingYAt(2.6f) + 0.02f, 2.6f}, 8.0f, 125, P_GUNS_R, 230, b20));
    part(d, P_GUNS_COWL, PartKind::Guns, box(0.9f, 2.2f, 0.45f, 0.78f, -0.3f, 0.3f), 5, 0, 0.6f);
    part(d, P_GUNS_L, PartKind::Guns, box(-1.0f, 0.75f, -0.55f, -0.1f, -3.0f, -2.25f), 5, 0, 0.6f, P_WING_OUT_L);
    part(d, P_GUNS_R, PartKind::Guns, box(-1.0f, 0.75f, -0.55f, -0.1f, 2.25f, 3.0f), 5, 0, 0.6f, P_WING_OUT_R);
    return d;
}

const AircraftDef& aircraftDef(Type t) {
    static const AircraftDef defs[int(Type::COUNT)] = {makeF4U(), makeSBD(), makeA6M(), makeB5N()};
    return defs[int(t) < int(Type::COUNT) ? int(t) : 0];
}

} // namespace pac
