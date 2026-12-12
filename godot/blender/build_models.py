# Flight Deck model builder for Blender 4.x.
#
#   blender -b -P blender/build_models.py -- [--specs blender/specs.json] [--out project/assets/models] [--blend blender/models] [only ...]
#
# Builds every aircraft and ship from the simulation's own geometry (specs.json, written by tools/fd_dump), saves an
# editable .blend per model and exports a .glb for Godot. Each moving part is its own object with its origin on the
# hinge and its local X axis along the hinge line (so the game turns it about local X):
#   Prop/PropDisc (spin), AileronL/R, ElevatorL/R, Rudder, Flap*, DiveBrake* (positive = trailing edge down / right),
#   GearL/R (positive = retract), Hook (modelled down; negative raises it), Store (bomb or torpedo).
# Damage nodes (hidden by the game when the part is shot off): WingInL/R > WingOutL/R, FuselageAft > StabL/R, Fin.
#
# Frames: the sim's body frame is x forward, y up, z right; Blender gets (z, x, y) so the nose points +Y and the glTF
# export (+Y up) lands the nose on Godot's -Z.

import bpy, bmesh, json, math, os, sys
from mathutils import Matrix, Vector

# ------------------------------------------------------------------ arguments
argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
here = os.path.dirname(os.path.abspath(__file__))
specs_path = os.path.join(here, "specs.json")
out_dir = os.path.join(here, "..", "project", "assets", "models")
blend_dir = os.path.join(here, "models")
only = []
i = 0
while i < len(argv):
    a = argv[i]
    if a == "--specs": specs_path = argv[i + 1]; i += 2; continue
    if a == "--out": out_dir = argv[i + 1]; i += 2; continue
    if a == "--blend": blend_dir = argv[i + 1]; i += 2; continue
    only.append(a); i += 1
SPECS = json.load(open(specs_path))

# ------------------------------------------------------------------ small vector helpers (sim frame, plain tuples)
def v(x, y, z): return Vector((x, y, z))
def lerp(a, b, t): return a + (b - a) * t
def clamp(x, a, b): return max(a, min(b, x))
def smooth01(t): t = clamp(t, 0, 1); return t * t * (3 - 2 * t)
def S2B(p): return Vector((p[2], p[0], p[1]))   # sim (x fwd, y up, z right) -> Blender (x right, y fwd, z up)

def basis_for(n):
    n = n.normalized()
    t = v(0, 1, 0) if abs(n.y) < 0.9 else v(1, 0, 0)
    u = n.cross(t).normalized()
    return u, n.cross(u).normalized()

# ------------------------------------------------------------------ materials
MATS = {}
def material(name, rgb, rough=0.6, metal=0.0, alpha=1.0, emit=None):
    if name in MATS: return MATS[name]
    m = bpy.data.materials.new(name)
    m.use_nodes = True
    b = m.node_tree.nodes.get("Principled BSDF")
    b.inputs["Base Color"].default_value = (rgb[0], rgb[1], rgb[2], 1.0)
    b.inputs["Roughness"].default_value = rough
    b.inputs["Metallic"].default_value = metal
    if alpha < 1:
        b.inputs["Alpha"].default_value = alpha
        for attr, val in (("blend_method", "BLEND"), ("surface_render_method", "BLENDED")):
            if hasattr(m, attr):
                try: setattr(m, attr, val)
                except Exception: pass
    if emit is not None:
        key = "Emission Color" if "Emission Color" in b.inputs else "Emission"
        b.inputs[key].default_value = (emit[0], emit[1], emit[2], 1.0)
        b.inputs["Emission Strength"].default_value = 6.0
    m.use_backface_culling = False
    m.diffuse_color = (rgb[0], rgb[1], rgb[2], alpha)
    MATS[name] = m
    return m

def srgb(c):   # sim colours are display (sRGB) values; Blender wants linear
    return tuple((x / 12.92) if x <= 0.04045 else ((x + 0.055) / 1.055) ** 2.4 for x in c)

# ------------------------------------------------------------------ mesh accumulator (sim-frame coordinates)
class Mesh:
    def __init__(self):
        self.verts, self.faces, self.mats = [], [], []
    def _v(self, p):
        self.verts.append(Vector(p)); return len(self.verts) - 1
    def poly(self, pts, mat):
        idx = [self._v(p) for p in pts]
        self.faces.append(idx); self.mats.append(mat)
    def quad(self, a, b, c, d, mat): self.poly([a, b, c, d], mat)
    def tri(self, a, b, c, mat): self.poly([a, b, c], mat)
    def box(self, lo, hi, mat):
        x0, y0, z0 = lo; x1, y1, z1 = hi
        P = [v(x0, y0, z0), v(x1, y0, z0), v(x1, y1, z0), v(x0, y1, z0), v(x0, y0, z1), v(x1, y0, z1), v(x1, y1, z1), v(x0, y1, z1)]
        for f in ((0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (2, 3, 7, 6), (1, 2, 6, 5), (0, 4, 7, 3)):
            self.quad(*[P[k] for k in f], mat)
    def obox(self, c, h, ax, ay, az, mat):   # oriented box: centre, half extents, axes
        c = Vector(c)
        P = [c + ax * (sx * h[0]) + ay * (sy * h[1]) + az * (sz * h[2]) for sx in (-1, 1) for sy in (-1, 1) for sz in (-1, 1)]
        # index = sx*4 + sy*2 + sz with s in {0,1}
        for f in ((0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)):
            self.quad(*[P[k] for k in f], mat)
    def cyl(self, a, b, ra, rb, seg, mat, caps=True):
        a, b = Vector(a), Vector(b)
        ax = (b - a)
        if ax.length < 1e-6: return
        u, w = basis_for(ax)
        ring = lambda c, r, k: c + (u * math.cos(2 * math.pi * k / seg) + w * math.sin(2 * math.pi * k / seg)) * r
        for k in range(seg):
            self.quad(ring(a, ra, k), ring(a, ra, k + 1), ring(b, rb, k + 1), ring(b, rb, k), mat)
        if caps:
            if ra > 1e-4: self.poly([ring(a, ra, k) for k in range(seg)][::-1], mat)
            if rb > 1e-4: self.poly([ring(b, rb, k) for k in range(seg)], mat)
    def disc(self, c, n, r, seg, mat, r0=0.0):
        c, n = Vector(c), Vector(n).normalized()
        u, w = basis_for(n)
        pts = [c + (u * math.cos(2 * math.pi * k / seg) + w * math.sin(2 * math.pi * k / seg)) * r for k in range(seg)]
        if r0 <= 0: self.poly(pts, mat)
        else:
            inner = [c + (u * math.cos(2 * math.pi * k / seg) + w * math.sin(2 * math.pi * k / seg)) * r0 for k in range(seg)]
            for k in range(seg): self.quad(inner[k], pts[k], pts[(k + 1) % seg], inner[(k + 1) % seg], mat)
    def sphere(self, c, r, mat, seg=10, rings=6):
        c = Vector(c)
        P = lambda i, k: c + v(math.sin(math.pi * i / rings) * math.cos(2 * math.pi * k / seg), math.cos(math.pi * i / rings), math.sin(math.pi * i / rings) * math.sin(2 * math.pi * k / seg)) * r
        for i in range(rings):
            for k in range(seg): self.quad(P(i, k), P(i, k + 1), P(i + 1, k + 1), P(i + 1, k), mat)
    def loft(self, rings, mat_of, closed=True):
        """rings: list of lists of points (same count). mat_of(i, k) -> material for the quad between ring i and i+1."""
        n = len(rings[0])
        for i in range(len(rings) - 1):
            for k in range(n if closed else n - 1):
                k1 = (k + 1) % n
                self.quad(rings[i][k], rings[i][k1], rings[i + 1][k1], rings[i + 1][k], mat_of(i, k))

def make_object(name, mesh, parent=None, pivot=(0, 0, 0), axis=None, smooth=True, sharp_deg=38.0):
    """mesh in sim coords; the object's origin sits at pivot (sim coords) with local X along axis (sim coords)."""
    M = Matrix.Translation(S2B(pivot))
    if axis is not None:
        X = S2B(axis).normalized()
        t = Vector((0, 0, 1)) if abs(X.z) < 0.9 else Vector((0, 1, 0))
        Z = X.cross(t).normalized(); Y = Z.cross(X).normalized()
        R = Matrix((X, Y, Z)).transposed().to_4x4()
        M = M @ R
    Minv = M.inverted()
    me = bpy.data.meshes.new(name)
    if mesh is not None and mesh.faces:
        # weld coincident vertices so smooth shading runs across the quads
        key = {}
        verts, remap = [], []
        for p in mesh.verts:
            q = Minv @ S2B(p)
            k = (round(q.x, 4), round(q.y, 4), round(q.z, 4))
            if k not in key: key[k] = len(verts); verts.append(q)
            remap.append(key[k])
        faces = []
        mats = []
        for f, m in zip(mesh.faces, mesh.mats):
            g = []
            for x in f:
                if not g or remap[x] != g[-1]: g.append(remap[x])
            if len(g) > 2 and g[0] == g[-1]: g.pop()
            if len(set(g)) >= 3: faces.append(g); mats.append(m)
        me.from_pydata([tuple(p) for p in verts], [], faces)
        names = []
        for m in mats:
            if m.name not in names: names.append(m.name); me.materials.append(m)
        for poly, m in zip(me.polygons, mats): poly.material_index = names.index(m.name)
        me.validate(clean_customdata=False)
        bm = bmesh.new(); bm.from_mesh(me)
        bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
        bm.to_mesh(me); bm.free()
        for p in me.polygons: p.use_smooth = smooth
        if smooth and hasattr(me, "set_sharp_from_angle"):
            me.set_sharp_from_angle(angle=math.radians(sharp_deg))
    ob = bpy.data.objects.new(name, me if (mesh is not None and mesh.faces) else None)
    bpy.context.scene.collection.objects.link(ob)
    if parent is not None: ob.parent = parent
    ob.matrix_world = M
    return ob

def empty(name, parent=None, pivot=(0, 0, 0)):
    ob = bpy.data.objects.new(name, None)
    bpy.context.scene.collection.objects.link(ob)
    if parent is not None: ob.parent = parent
    ob.matrix_world = Matrix.Translation(S2B(pivot))
    return ob

# ================================================================== aircraft
def half_thick(f):
    f = clamp(f, 0, 1)
    return 5.0 * (0.2969 * math.sqrt(f) - 0.126 * f - 0.3516 * f * f + 0.2843 * f ** 3 - 0.1015 * f ** 4)

FRACS = [0.0, 0.015, 0.05, 0.1, 0.18, 0.28, 0.4, 0.52, 0.64, 0.76, 0.88, 1.0]

class Section:
    def __init__(self, le, chord, n, t, up=1.1, lo=0.8):
        self.le, self.chord, self.n, self.t, self.up, self.lo = Vector(le), Vector(chord), Vector(n).normalized(), t, up, lo
    def pt(self, f, upper):
        return self.le + self.chord * f + self.n * ((self.up if upper else -self.lo) * half_thick(f) * self.t)

def strip(m, A, B, f0, f1, top, bot, capA=True, capB=True):
    fs = [f0] + [f for f in FRACS if f0 + 0.01 < f < f1 - 0.01] + [f1]
    for i in range(len(fs) - 1):
        m.quad(A.pt(fs[i], True), B.pt(fs[i], True), B.pt(fs[i + 1], True), A.pt(fs[i + 1], True), top)
        m.quad(A.pt(fs[i], False), A.pt(fs[i + 1], False), B.pt(fs[i + 1], False), B.pt(fs[i], False), bot)
    if f0 > 0.001: m.quad(A.pt(f0, True), A.pt(f0, False), B.pt(f0, False), B.pt(f0, True), bot)
    m.quad(A.pt(f1, True), B.pt(f1, True), B.pt(f1, False), A.pt(f1, False), bot)
    def cap(S):
        pts = [S.pt(f, True) for f in fs] + [S.pt(f, False) for f in reversed(fs)][1:-1]
        m.poly(pts, top)
    if capA: cap(A)
    if capB: cap(B)

class AircraftBuilder:
    def __init__(self, spec):
        self.d = spec; s = spec["shape"]; self.s = s
        self.usn = spec["nation"] == "usn"
        top, bot = srgb(s["colorTop"]), srgb(s["colorBottom"])
        self.m_top = material(spec["key"] + "_PaintTop", top, 0.55)
        self.m_bot = material(spec["key"] + "_PaintBottom", bot, 0.55)
        # US 1944 tri-colour: sea blue top, intermediate blue sides, white under; the Corsair is gloss sea blue overall
        self.m_side = material(spec["key"] + "_PaintSide", srgb((0.30, 0.36, 0.45)) if self.usn else bot, 0.55)
        self.m_cowl = material("IJN_Cowl", srgb((0.10, 0.10, 0.11)), 0.45) if not self.usn else self.m_top
        self.m_metal = material("Metal", srgb((0.48, 0.49, 0.52)), 0.35, 0.8)
        self.m_dark = material("DarkMetal", srgb((0.11, 0.11, 0.12)), 0.5, 0.6)
        self.m_rubber = material("Rubber", srgb((0.06, 0.06, 0.06)), 0.9)
        self.m_glass = material("Glass", srgb((0.60, 0.70, 0.78)), 0.05, 0.0, 0.28)
        self.m_frame = material(spec["key"] + "_Frame", top if not self.usn else srgb((0.14, 0.18, 0.26)), 0.5)
        self.m_tip = material("PropTip", srgb((0.85, 0.72, 0.15)), 0.5)
        self.m_blade = material("PropBlade", srgb((0.10, 0.10, 0.10)) if self.usn else srgb((0.45, 0.33, 0.20)), 0.5, 0.3)
        self.m_white = material("InsigniaWhite", srgb((0.92, 0.92, 0.90)), 0.5)
        self.m_blue = material("InsigniaBlue", srgb((0.09, 0.14, 0.33)), 0.5)
        self.m_red = material("InsigniaRed", srgb((0.74, 0.12, 0.12)), 0.5)
        self.m_yellow = material("IFFYellow", srgb((0.85, 0.66, 0.15)), 0.5)
        self.m_interior = material("Interior", srgb((0.32, 0.35, 0.26)) if self.usn else srgb((0.42, 0.40, 0.25)), 0.8)
        self.m_leather = material("Leather", srgb((0.36, 0.25, 0.16)), 0.8)
        self.m_khaki = material("Khaki", srgb((0.40, 0.36, 0.24)), 0.9)
        self.m_store = material("Ordnance", srgb((0.25, 0.27, 0.24)) if self.usn else srgb((0.18, 0.18, 0.20)), 0.5, 0.4)
        self.split = s["cockpitX"] - 0.6
        wing = s["wing"]
        self.wz = [w[0] for w in wing]; self.wle = [w[1] for w in wing]; self.wc = [w[2] for w in wing]; self.wyv = [w[3] for w in wing]

    # planform lookup (sampled from the sim)
    def _interp(self, arr, z):
        z = abs(z); zs = self.wz
        if z <= zs[0]: return arr[0]
        if z >= zs[-1]: return arr[-1]
        for i in range(len(zs) - 1):
            if zs[i] <= z <= zs[i + 1]:
                t = (z - zs[i]) / max(1e-6, zs[i + 1] - zs[i]); return lerp(arr[i], arr[i + 1], t)
    def le(self, z): return self._interp(self.wle, z)
    def chord(self, z): return self._interp(self.wc, z)
    def wy(self, z): return self._interp(self.wyv, z)

    def paint(self, upper, y=0.0):
        if self.d["key"] == "f4u": return self.m_top
        if self.usn: return self.m_top if upper and y > 0.2 else (self.m_side if y > -0.3 else self.m_bot)
        return self.m_top if upper and y > -0.05 else self.m_bot

    # ---------------- fuselage
    def stations(self):
        s, k = self.s, self.d["key"]
        nose, cr, tail = s["noseX"], s["cowlR"], s["tailX"]
        engBack = nose - 0.25 - s["engineLen"]
        hw, top, bot, cx, eye = s["fusHalfW"], s["fusTop"], s["fusBot"], s["cockpitX"], s["eyeY"]
        sp = self.split
        st = [
            (nose, cr * 0.84, cr * 0.84, -cr * 0.84),
            (nose - 0.12, cr * 0.97, cr * 0.97, -cr * 0.97),
            (nose - 0.3, cr, cr, -cr * (1.08 if k == "f4u" else 1.0)),
            (engBack + 0.25, max(cr * 0.98, hw), cr * 0.98, -cr * (1.05 if k == "f4u" else 1.0)),
            (engBack - 0.2, max(cr * 0.95, hw), max(cr * 0.95, top * 0.9), bot * 0.96),
            (cx + 0.7, hw, min(top * 0.86, eye - 0.3), bot),
            (sp, hw * 0.96, top * 0.78, bot * 0.95),
            (sp - 0.8, hw * 0.88, top * 0.78, bot * 0.84),
            ((sp + tail) * 0.5, hw * 0.62, top * 0.6, bot * 0.52),
            (tail + 0.9, 0.24, 0.45, -0.14),
            (tail + 0.3, 0.12, 0.38, 0.02),
            (tail, 0.04, 0.32, 0.14),
        ]
        st.sort(key=lambda r: -r[0])
        return st, engBack

    def fus_at(self, x):
        st = self.st
        if x >= st[0][0]: return st[0]
        if x <= st[-1][0]: return st[-1]
        for i in range(len(st) - 1):
            if st[i][0] >= x >= st[i + 1][0]:
                t = (st[i][0] - x) / max(1e-6, st[i][0] - st[i + 1][0])
                return (x, lerp(st[i][1], st[i + 1][1], t), lerp(st[i][2], st[i + 1][2], t), lerp(st[i][3], st[i + 1][3], t))

    @staticmethod
    def ring_pt(f, th):
        x, hw, top, bot = f
        c, s = math.cos(th), math.sin(th)
        bc = math.copysign(abs(c) ** 0.75, c); bs = math.copysign(abs(s) ** 0.75, s)
        cc, ss = lerp(c, bc, 0.3), lerp(s, bs, 0.3)
        return v(x, top * ss if ss >= 0 else -bot * ss, hw * cc)

    def fuselage(self, root):
        s = self.s
        self.st, engBack = self.stations()
        N = 28
        # resample stations finely along x for a smooth loft
        xs = []
        st = self.st
        for i in range(len(st) - 1):
            n = 4 if st[i][0] - st[i + 1][0] > 1.0 else 2
            for j in range(n): xs.append(lerp(st[i][0], st[i + 1][0], j / n))
        xs.append(st[-1][0])
        rings = [[self.ring_pt(self.fus_at(x), 2 * math.pi * k / N) for k in range(N)] for x in xs]
        fwd, aft, cowl = Mesh(), Mesh(), Mesh()
        for i in range(len(xs) - 1):
            xm = 0.5 * (xs[i] + xs[i + 1])
            target = cowl if xm > engBack + 0.25 else fwd if xm > self.split else aft
            for k in range(N):
                k1 = (k + 1) % N
                pa = rings[i][k]; ym = 0.5 * (pa.y + rings[i + 1][k1].y)
                mat = self.m_cowl if target is cowl else self.paint(ym > 0, ym)
                target.quad(rings[i][k], rings[i][k1], rings[i + 1][k1], rings[i + 1][k], mat)
        # cowl face: intake ring, cylinder bank, reduction-gear housing
        nose = s["noseX"]; cr = s["cowlR"]
        cowl.disc(v(nose, 0, 0), v(1, 0, 0), cr * 0.84, N, self.m_dark, cr * 0.66)
        cowl.disc(v(nose - 0.22, 0, 0), v(1, 0, 0), cr * 0.70, 20, self.m_dark)
        ncyl = 18 if self.d["key"] in ("f4u",) else 14 if self.d["key"] in ("a6m", "b5n") else 9
        for k in range(ncyl):
            a = 2 * math.pi * k / ncyl
            p = v(nose - 0.2, math.cos(a) * cr * 0.52, math.sin(a) * cr * 0.52)
            cowl.cyl(p, p + v(0, math.cos(a) * cr * 0.18, math.sin(a) * cr * 0.18), 0.075, 0.07, 6, self.m_metal)
        cowl.cyl(v(nose - 0.21, 0, 0), v(nose + 0.05, 0, 0), cr * 0.32, cr * 0.26, 16, self.m_dark)
        # cowl flaps ring and exhaust stubs
        for sd in (-1, 1):
            for k in range(3):
                x0 = engBack + 0.3 + 0.22 * k
                cowl.box((x0, -0.18 - 0.1 * k, sd * (cr + 0.01) - 0.06), (x0 + 0.16, -0.1 - 0.1 * k, sd * (cr + 0.01) + 0.06), self.m_dark)
        # tail cone cap
        aft.disc(v(s["tailX"], 0.23, 0), v(-1, 0, 0), 0.05, 6, self.paint(True, 0.2))
        # cockpit tub: dark interior visible through the glass
        cx = s["cockpitX"]
        fwd.box((cx - 0.75, s["fusTop"] * 0.5, -0.36), (cx + 0.6, s["fusTop"] * 0.8, 0.36), self.m_interior)
        if self.d["crew"] > 1:
            fwd.box((cx - 0.75 - 1.2 * (self.d["crew"] - 1), s["fusTop"] * 0.5, -0.34), (cx - 0.75, s["fusTop"] * 0.76, 0.34), self.m_interior)
        # radio mast and pitot
        fwd.cyl(v(cx - 1.6, s["fusTop"] * 0.75, 0), v(cx - 1.9, s["fusTop"] + 0.75, 0), 0.025, 0.01, 5, self.m_dark)
        engine = make_object("Engine", cowl, root)
        fuselage = make_object("Fuselage", fwd, root)
        fus_aft = make_object("FuselageAft", aft, root)
        self.fuselage_insignia(fuselage, fus_aft)
        return engine, fuselage, fus_aft

    def insignia(self, m, c, n, u, w, r, proj=None):
        """u: insignia right, w: insignia up, n: outward normal (all sim). proj(point, lift) drapes a point onto the skin."""
        c, n, u, w = Vector(c), Vector(n).normalized(), Vector(u).normalized(), Vector(w).normalized()
        if proj is None: P = lambda x, y, lift: c + n * (0.012 + lift) + u * x + w * y
        else: P = lambda x, y, lift: proj(c + u * x + w * y, 0.012 + lift)
        def fan(rr, seg, mat, lift):   # rings of quads around a centre fan, so the disc follows a curved skin
            for k in range(seg):
                a0, a1 = 2 * math.pi * k / seg, 2 * math.pi * (k + 1) / seg
                for j in range(3):
                    r0, r1 = rr * j / 3, rr * (j + 1) / 3
                    q0, q1 = P(math.cos(a0) * r1, math.sin(a0) * r1, lift), P(math.cos(a1) * r1, math.sin(a1) * r1, lift)
                    if j == 0: m.tri(P(0, 0, lift), q0, q1, mat)
                    else: m.quad(P(math.cos(a0) * r0, math.sin(a0) * r0, lift), q0, q1, P(math.cos(a1) * r0, math.sin(a1) * r0, lift), mat)
        if not self.usn:
            fan(r * 1.12, 24, self.m_white, 0.0)
            fan(r, 24, self.m_red, 0.004)
            return
        def rect(x0, y0, x1, y1, mat, lift, n=8):
            for k in range(n):
                xa, xb = lerp(x0, x1, k / n), lerp(x0, x1, (k + 1) / n)
                m.quad(P(xa, y0, lift), P(xb, y0, lift), P(xb, y1, lift), P(xa, y1, lift), mat)
        rect(-2.05 * r, -0.42 * r, 2.05 * r, 0.42 * r, self.m_blue, 0)
        rect(-1.95 * r, -0.32 * r, 1.95 * r, 0.32 * r, self.m_white, 0.002)
        fan(r, 24, self.m_blue, 0.004)
        for i in range(5):
            a0 = math.pi * 0.5 + 2 * math.pi * i / 5; a1 = a0 + math.pi / 5; am = a0 - math.pi / 5
            ro, ri = r * 0.97, r * 0.38
            m.poly([P(0, 0, 0.006), P(math.cos(am) * ri, math.sin(am) * ri, 0.006), P(math.cos(a0) * ro, math.sin(a0) * ro, 0.006),
                    P(math.cos(a1) * ri, math.sin(a1) * ri, 0.006)], self.m_white)

    def fuselage_insignia(self, fwd_ob, aft_ob):
        s = self.s
        x = (self.split + s["tailX"]) * 0.5 + (0.3 if not self.usn else 0.7)
        f = self.fus_at(x)
        r = min(0.45, (f[2] - f[3]) * 0.36)
        m = Mesh()
        def drape(sd):
            def proj(p, lift):
                g = self.fus_at(p.x)
                best = None
                for k in range(-40, 41):   # the point on the ring at this height, on this side
                    q = self.ring_pt(g, math.pi * 0.5 * k / 40)
                    if best is None or abs(q.y - p.y) < abs(best.y - p.y): best = q
                return v(p.x, p.y, sd * (best.z + lift))
            return proj
        for sd in (-1, 1):
            self.insignia(m, v(x, (f[2] + f[3]) * 0.22, sd * f[1] * 0.99), v(0, 0, sd), v(sd, 0, 0), v(0, 1, 0), r, drape(sd))
        make_object("FuselageInsignia", m, aft_ob if x < self.split else fwd_ob, smooth=False)

    # ---------------- canopy, crew
    def canopy(self, fuselage):
        s, k = self.s, self.d["key"]
        cx, eye = s["cockpitX"], s["eyeY"]
        crew = self.d["crew"]
        x0 = cx + 0.7
        x1 = cx - 1.0 - (1.35 * (crew - 1) if crew > 1 else 0) - (0.3 if k == "b5n" else 0)
        sill, peak = s["fusTop"] * 0.76, eye + 0.3
        tail_drop = 0.35 if crew > 1 else 0.8
        def prof(u):
            h = smooth01(u / 0.14) if u < 0.14 else (1.0 - smooth01((u - 0.86) / 0.14) * tail_drop if u > 0.86 else 1.0)
            return max(0.03, h)
        def pt(u, th, grow):
            x = lerp(x0, x1, u); h = prof(u) * (peak - sill); w = 0.3 + 0.07 * prof(u)
            return v(x, sill + math.sin(th) * h * grow, math.cos(th) * w * grow)
        g, fr = Mesh(), Mesh()
        Nu, Nt = 14 + 6 * (crew - 1), 12
        for i in range(Nu):
            for j in range(Nt):
                u0, u1 = i / Nu, (i + 1) / Nu; t0, t1 = math.pi * j / Nt, math.pi * (j + 1) / Nt
                g.quad(pt(u0, t0, 1), pt(u1, t0, 1), pt(u1, t1, 1), pt(u0, t1, 1), self.m_glass)
        hoops = [0.02, 0.14, 0.86] + ([0.3, 0.5, 0.7] if crew > 1 else [0.5])
        if k == "a6m": hoops += [0.32, 0.68]
        for u in hoops:
            for j in range(Nt):
                t0, t1 = math.pi * j / Nt, math.pi * (j + 1) / Nt
                fr.quad(pt(u, t0, 1.015), pt(u + 0.018, t0, 1.015), pt(u + 0.018, t1, 1.015), pt(u, t1, 1.015), self.m_frame)
        # longitudinal frame along the top
        for i in range(Nu):
            u0, u1 = i / Nu, (i + 1) / Nu
            fr.quad(pt(u0, math.pi * 0.48, 1.016), pt(u1, math.pi * 0.48, 1.016), pt(u1, math.pi * 0.52, 1.016), pt(u0, math.pi * 0.52, 1.016), self.m_frame)
        make_object("Canopy", g, fuselage)
        make_object("CanopyFrame", fr, fuselage)
        # pilot and crew: helmet + shoulders
        crewm = Mesh()
        for c in range(crew):
            px = cx - 0.05 - 1.35 * c
            crewm.sphere(v(px, eye - 0.02, 0), 0.13, self.m_leather, 10, 6)
            crewm.box((px - 0.22, eye - 0.52, -0.23), (px + 0.06, eye - 0.2, 0.23), self.m_khaki)
        make_object("Crew", crewm, fuselage)
        # flexible rear gun
        if self.d["gunner"]:
            gp = Vector(self.d["gunnerPos"])
            gm = Mesh()
            twin = self.usn
            for dz in ((-0.07, 0.07) if twin else (0.0,)):
                gm.cyl(gp + v(0.55, -0.05, dz), gp + v(-0.75, 0.05, dz), 0.03, 0.022, 6, self.m_dark)
            gm.box(tuple(gp + v(0.25, -0.18, -0.12)), tuple(gp + v(0.6, -0.02, 0.12)), self.m_dark)
            make_object("GunnerGun", gm, fuselage, pivot=tuple(gp + v(0.5, -0.1, 0)), axis=(0, 1, 0))

    # ---------------- wings
    def wing_sec(self, z):
        s = self.s
        c = self.chord(z); a = abs(z); sg = 1.0 if z >= 0 else -1.0
        dz = 0.05
        slope = (self.wy(a + dz) - self.wy(max(0.0, a - dz))) / (dz + min(dz, a))   # dy/d|z|
        n = v(0, 1, -sg * slope).normalized()
        t = c * lerp(0.165, 0.09, a / s["semiSpan"])
        return Section(v(self.le(z), self.wy(z), z), v(-c, 0, 0), n, t)

    def wings(self, root):
        s, d = self.s, self.d
        zb, zt = s["innerSpan"], s["semiSpan"]
        za = zb + (zt - zb) * 0.38; ze = zt - 0.3
        sbd = d["key"] == "sbd"
        for side in (0, 1):
            sg = -1.0 if side == 0 else 1.0
            L = "L" if side == 0 else "R"
            upper, lower = self.paint(True, 1), (self.m_top if d["key"] == "f4u" else self.m_bot)
            # inner panel: from the centreline (through the fuselage) to the break; flap cut-out underneath
            mi = Mesh()
            zs = [0.0, s["fusHalfW"] * 0.9] + [lerp(s["fusHalfW"], zb, t / 4) for t in range(1, 5)]
            for i in range(len(zs) - 1):
                strip(mi, self.wing_sec(sg * zs[i]), self.wing_sec(sg * zs[i + 1]), 0, 1, upper, lower, i == 0, i == len(zs) - 2)
            if not self.usn:   # yellow IFF strip on the inboard leading edges
                A, B = self.wing_sec(sg * (s["fusHalfW"] + 0.05)), self.wing_sec(sg * (zb - 0.1))
                for S in (A, B): S.t *= 1.04; S.up = 1.13; S.lo = 0.83
                strip(mi, A, B, 0, 0.09, self.m_yellow, self.m_yellow, False, False)
            win = make_object("WingIn" + L, mi, root)
            # outer panel, aileron cut-out, rounded tip
            mo = Mesh()
            zs = [lerp(zb, za, t / 3) for t in range(4)]
            for i in range(len(zs) - 1):
                strip(mo, self.wing_sec(sg * zs[i]), self.wing_sec(sg * zs[i + 1]), 0, 1, upper, lower, i == 0, False)
            zs = [lerp(za, ze, t / 4) for t in range(5)]
            for i in range(len(zs) - 1):
                strip(mo, self.wing_sec(sg * zs[i]), self.wing_sec(sg * zs[i + 1]), 0, 0.74, upper, lower, False, False)
            strip(mo, self.wing_sec(sg * ze), self.wing_sec(sg * zt), 0, 1, upper, lower, False, False)
            T = self.wing_sec(sg * zt)
            prev = T
            for k in range(1, 4):   # elliptical tip
                f = k / 4.0
                c = self.chord(zt) * math.sqrt(max(0.05, 1 - f * f))
                T2 = Section(T.le + v(-(self.chord(zt) - c) * 0.45, 0, sg * 0.22 * f), v(-c, 0, 0), T.n, T.t * (1 - 0.7 * f))
                strip(mo, prev, T2, 0, 1, upper, lower, False, k == 3)
                prev = T2
            # wing guns: barrels proud of the leading edge
            for g in d["guns"]:
                if g["bay"] == ("left" if side == 0 else "right"):
                    p = Vector(g["pos"]); le = self.le(p.z)
                    mo.cyl(v(le - 0.4, p.y, p.z), v(max(le + 0.2, p.x), p.y, p.z), 0.032, 0.026, 7, self.m_dark)
            # insignia: US on the upper left and lower right wing only; IJN everywhere
            zi = sg * (zb + (zt - zb) * 0.55)
            S = self.wing_sec(zi)
            r = min(0.62, self.chord(zi) * 0.28)
            span = S.n.cross(v(1, 0, 0)).normalized()
            def drape(upperSkin):
                def proj(p, lift):
                    Sz = self.wing_sec(p.z)
                    f = clamp((Sz.le.x - p.x) / max(0.1, -Sz.chord.x), 0, 1)
                    return Sz.pt(f, upperSkin) + Sz.n * (lift if upperSkin else -lift)
                return proj
            if not self.usn or side == 0: self.insignia(mo, S.pt(0.38, True), S.n, -span if side == 0 else span, v(1, 0, 0), r, drape(True))
            if not self.usn or side == 1: self.insignia(mo, S.pt(0.38, False), -S.n, span if side == 0 else -span, v(1, 0, 0), r, drape(False))
            wout = make_object("WingOut" + L, mo, win)
            # aileron (hinge at 74% chord; axis toward +z: positive = trailing edge down)
            A, B = self.wing_sec(sg * za), self.wing_sec(sg * ze)
            ha, hb = A.le + A.chord * 0.74, B.le + B.chord * 0.74
            ma = Mesh(); strip(ma, A, B, 0.745, 1.0, upper, lower)
            axis = (hb - ha) if side == 1 else (ha - hb)
            make_object("Aileron" + L, ma, wout, pivot=tuple(ha), axis=tuple(axis))
            # split flaps under the trailing edge, inner and outer (the SBD's are perforated dive flaps, upper and lower)
            for seg, (z0, z1, par) in enumerate(((s["fusHalfW"], zb, win), (zb, za - 0.05, wout))):
                A, B = self.wing_sec(sg * z0), self.wing_sec(sg * z1)
                for upperFlap in ((False, True) if sbd else (False,)):
                    f0, f1 = 0.72, 0.98
                    ha, hb = A.pt(f0, upperFlap) + A.n * (0.01 if upperFlap else -0.01), B.pt(f0, upperFlap) + B.n * (0.01 if upperFlap else -0.01)
                    ta, tb = A.pt(f1, upperFlap) + A.n * (0.01 if upperFlap else -0.01), B.pt(f1, upperFlap) + B.n * (0.01 if upperFlap else -0.01)
                    fm = Mesh()
                    off = A.n * (0.025 if upperFlap else -0.025)
                    fm.quad(ha, hb, tb, ta, self.m_metal if sbd else lower)
                    fm.quad(ha + off, ta + off, tb + off, hb + off, upper if upperFlap else lower)
                    fm.quad(ha, ha + off, hb + off, hb, lower); fm.quad(ta, tb, tb + off, ta + off, lower)
                    if sbd:   # the perforations: dark dots on the flap face
                        for q in range(5):
                            for r_ in range(2):
                                cpos = lerp(ha, hb, (q + 0.5) / 5) * (1 - (r_ + 0.5) / 2) + lerp(ta, tb, (q + 0.5) / 5) * ((r_ + 0.5) / 2)
                                fm.disc(cpos + off * 1.3, A.n * (1 if upperFlap else -1), 0.045, 6, self.m_dark)
                    axis = (hb - ha) if side == 1 else (ha - hb)
                    name = ("DiveBrake" if upperFlap else "Flap") + ("In" if seg == 0 else "Out") + L
                    make_object(name, fm, par, pivot=tuple(ha), axis=tuple(axis), smooth=False)
            self.gear_leg(side, win)
        # cowl guns
        cg = Mesh()
        for g in d["guns"]:
            if g["bay"] == "cowl":
                p = Vector(g["pos"]); cg.cyl(p + v(-0.7, 0, 0), p, 0.028, 0.022, 6, self.m_dark)
        if cg.faces: make_object("CowlGuns", cg, bpy.data.objects["Fuselage"])

    # ---------------- gear, tail wheel, hook
    def gear_leg(self, side, wing_ob):
        s, d = self.s, self.d
        sg = -1.0 if side == 0 else 1.0
        L = "L" if side == 0 else "R"
        wr = 0.4 if d["key"] == "f4u" else 0.34 if d["key"] in ("sbd", "b5n") else 0.3
        zg = sg * s["gearTrack"] * 0.5
        topP = v(s["mainGearX"], self.wy(zg), zg)
        hub = v(s["mainGearX"], s["gearY"] + wr, zg)
        m = Mesh()
        m.cyl(topP, hub + v(0, 0.06, 0), 0.075, 0.065, 8, self.m_metal)
        m.cyl(hub + v(0, 0, -0.1), hub + v(0, 0, 0.1), wr, wr, 18, self.m_rubber)
        m.cyl(hub + v(0, 0, -0.105), hub + v(0, 0, 0.105), wr * 0.5, wr * 0.5, 12, self.m_metal)
        # gear door on the outboard side of the leg
        door_z = zg + sg * 0.16
        m.obox(v(s["mainGearX"], (topP.y + hub.y) * 0.5 + 0.05, door_z), (0.3, (topP.y - hub.y) * 0.5 - 0.05, 0.012), v(1, 0, 0), v(0, 1, 0), v(0, 0, 1), self.paint(False, -1))
        if d["key"] == "f4u":   # rotates aft through 90 degrees into the wing
            axis = (0, 0, -1)
        else:                   # folds inboard into the wing
            axis = (-1, 0, 0) if side == 0 else (1, 0, 0)
        make_object("Gear" + L, m, wing_ob, pivot=tuple(topP), axis=axis)

    def tail(self, fus_aft):
        s, d = self.s, self.d
        def stab_sec(z):
            a = abs(z); c = lerp(s["stabRoot"], s["stabTip"], a / s["stabSemi"])
            return Section(v(s["stabLE"] - (s["stabRoot"] - c) * 0.45, s["stabY"], z), v(-c, 0, 0), v(0, 1, 0), c * 0.1, 1.0, 1.0)
        upper, lower = self.paint(True, 1), (self.m_top if d["key"] == "f4u" else self.m_bot)
        for side in (0, 1):
            sg = -1.0 if side == 0 else 1.0
            L = "L" if side == 0 else "R"
            ms = Mesh()
            zs = [0, s["stabSemi"] * 0.5, s["stabSemi"]]
            for i in range(2): strip(ms, stab_sec(sg * zs[i]), stab_sec(sg * zs[i + 1]), 0, 0.6, upper, lower, i == 0, i == 1)
            stab = make_object("Stab" + L, ms, fus_aft)
            A, B = stab_sec(sg * 0.25), stab_sec(sg * (s["stabSemi"] - 0.05))
            ha, hb = A.le + A.chord * 0.6, B.le + B.chord * 0.6
            me = Mesh(); strip(me, A, B, 0.605, 1.0, upper, lower)
            axis = (hb - ha) if side == 1 else (ha - hb)
            make_object("Elevator" + L, me, stab, pivot=tuple(ha), axis=tuple(axis))
        # fin and rudder
        xh = s["tailX"] + 0.1 + s["finChord"] * 0.4
        y0, y1 = 0.25, 0.3 + s["finH"]
        fc = self.paint(True, 1)
        F0 = Section(v(s["tailX"] + 0.1 + s["finChord"] * 1.05, y0, 0), v(xh - (s["tailX"] + 0.1 + s["finChord"] * 1.05), 0, 0), v(0, 0, 1), s["finChord"] * 0.11, 1, 1)
        F1 = Section(v(xh + s["finChord"] * 0.22, y1 - 0.15, 0), v(-s["finChord"] * 0.22, 0, 0), v(0, 0, 1), s["finChord"] * 0.05, 1, 1)
        mf = Mesh(); strip(mf, F0, F1, 0, 1, fc, fc)
        if not self.usn:   # white tail band (unit code panel)
            for sd in (-1, 1):
                mf.quad(v(xh + 0.05, y0 + 0.55, sd * 0.075), v(xh + s["finChord"] * 0.55, y0 + 0.55, sd * 0.075),
                        v(xh + s["finChord"] * 0.5, y0 + 0.8, sd * 0.075), v(xh + 0.05, y0 + 0.8, sd * 0.075), self.m_white)
        fin = make_object("Fin", mf, fus_aft)
        R0 = Section(v(xh, 0.15, 0), v((s["tailX"] - 0.08) - xh, 0, 0), v(0, 0, 1), 0.13, 0.6, 0.6)
        R1 = Section(v(xh, y1, 0), v(((s["tailX"] - 0.08) - xh) * 0.72, 0, 0), v(0, 0, 1), 0.06, 0.6, 0.6)
        mr = Mesh(); strip(mr, R0, R1, 0, 1, fc, fc)
        make_object("Rudder", mr, fin, pivot=(xh, 0, 0), axis=(0, 1, 0))
        # tail wheel
        mt = Mesh()
        tw = v(s["tailGearX"], s["tailGearY"] + 0.14, 0)
        mt.cyl(v(s["tailGearX"] + 0.3, 0.05, 0), tw, 0.045, 0.04, 6, self.m_metal)
        mt.cyl(tw + v(0, 0, -0.05), tw + v(0, 0, 0.05), 0.14, 0.14, 12, self.m_rubber)
        make_object("TailWheel", mt, fus_aft)
        # arrester hook, modelled down (the game raises it about local X)
        if d["hasHook"]:
            hp = Vector(d["hookPoint"]); pivot = hp + v(1.8, 0.45, 0)
            mh = Mesh()
            mh.cyl(pivot, hp + v(0.06, 0.04, 0), 0.035, 0.03, 6, self.m_dark)
            mh.box(tuple(hp + v(-0.09, -0.03, -0.05)), tuple(hp + v(0.09, 0.07, 0.05)), self.m_tip)
            make_object("Hook", mh, fus_aft, pivot=tuple(pivot), axis=(0, 0, 1))

    # ---------------- prop, stores
    def prop(self, root):
        s = self.s
        hub = v(s["propX"], 0, 0)
        m = Mesh()
        m.cyl(hub + v(-0.18, 0, 0), hub + v(0.12, 0, 0), 0.3, 0.27, 16, self.m_dark if self.usn else self.m_blade)
        m.cyl(hub + v(0.12, 0, 0), hub + v(0.48, 0, 0), 0.27, 0.02, 16, self.m_dark if self.usn else self.m_blade)
        R = s["propR"]
        for b in range(s["blades"]):
            ang = 2 * math.pi * b / s["blades"]
            r = v(0, math.cos(ang), math.sin(ang)); t = v(0, -math.sin(ang), math.cos(ang))
            for k in range(6):   # tapered, twisted blade
                f0, f1 = 0.18 + 0.75 * k / 6, 0.18 + 0.75 * (k + 1) / 6
                twist = lerp(0.9, 0.35, (f0 + f1) * 0.5)
                pitchT = (t * math.cos(twist) + v(1, 0, 0) * math.sin(twist)).normalized()
                w = 0.13 * (1.0 - 0.35 * (f0 + f1) * 0.5) * (1.0 if k else 0.8)
                mat = self.m_tip if f1 > 0.88 else self.m_blade
                c = hub + r * (R * (f0 + f1) * 0.5)
                m.obox(c, (0.03, R * (f1 - f0) * 0.5, w), r.cross(pitchT).normalized(), r, pitchT, mat)
            m.obox(hub + r * (R * 0.955), (0.025, R * 0.045, 0.07), r.cross(t).normalized(), r, t, self.m_tip)
        make_object("Prop", m, root, pivot=tuple(hub), axis=(1, 0, 0))
        disc = Mesh()
        disc.disc(hub + v(0.03, 0, 0), v(1, 0, 0), R, 36, material("PropDisc", srgb((0.35, 0.35, 0.36)), 0.6, 0.0, 0.18), 0.3)
        make_object("PropDisc", disc, root, pivot=tuple(hub), axis=(1, 0, 0), smooth=False)

    def stores(self, root):
        d = self.d
        if d["bombKg"] <= 0: return
        b = d["bombBox"]; lo, hi = Vector(b["lo"]), Vector(b["hi"])
        c = (lo + hi) * 0.5
        m = Mesh()
        if d["torpedo"]:   # Type 91: 5.27 m, 45 cm, wooden break-away tail fins
            L, R = 5.27, 0.225
            front, back = v(c.x + L * 0.5, c.y, 0), v(c.x - L * 0.5, c.y, 0)
            m.cyl(front + v(0.02, 0, 0), front + v(-0.25, 0, 0), 0.02, R, 14, self.m_store, False)
            m.cyl(front + v(-0.25, 0, 0), back + v(0.7, 0, 0), R, R, 14, self.m_store, False)
            m.cyl(back + v(0.7, 0, 0), back + v(0.05, 0, 0), R, 0.08, 14, self.m_store, False)
            m.cyl(back + v(0.05, 0, 0), back, 0.08, 0.06, 8, self.m_dark, True)
            wood = material("WoodFins", srgb((0.55, 0.42, 0.25)), 0.8)
            for k in range(4):
                a = math.pi * 0.25 + math.pi * 0.5 * k
                m.obox(back + v(0.35, math.cos(a) * 0.3, math.sin(a) * 0.3), (0.3, 0.18, 0.008), v(1, 0, 0), v(0, math.cos(a), math.sin(a)), v(0, -math.sin(a), math.cos(a)), wood)
            m.box((c.x - 0.5, c.y + R - 0.02, -0.05), (c.x + 0.6, hi.y + 0.2, 0.05), self.m_dark)   # crutch
        else:
            m.cyl(c + v(0.95, 0, 0), c + v(0.55, 0, 0), 0.03, 0.2, 12, self.m_store, False)
            m.cyl(c + v(0.55, 0, 0), c + v(-0.5, 0, 0), 0.2, 0.17, 12, self.m_store, False)
            m.cyl(c + v(-0.5, 0, 0), c + v(-0.95, 0, 0), 0.17, 0.05, 12, self.m_store, True)
            m.cyl(c + v(0.3, 0, 0), c + v(0.1, 0, 0), 0.201, 0.201, 12, self.m_yellow, False)
            for k in range(4):
                a = math.pi * 0.25 + math.pi * 0.5 * k
                m.obox(c + v(-0.85, math.cos(a) * 0.17, math.sin(a) * 0.17), (0.15, 0.12, 0.008), v(1, 0, 0), v(0, math.cos(a), math.sin(a)), v(0, -math.sin(a), math.cos(a)), self.m_store)
            if d["key"] == "sbd":   # the displacement crutch that swings the bomb clear of the prop
                m.box((c.x - 0.1, c.y + 0.17, -0.3), (c.x + 0.05, c.y + 0.5, -0.26), self.m_dark)
                m.box((c.x - 0.1, c.y + 0.17, 0.26), (c.x + 0.05, c.y + 0.5, 0.3), self.m_dark)
        make_object("Store", m, root, pivot=tuple(c))

    def build(self):
        root = empty(self.d["key"].upper())
        engine, fus, aft = self.fuselage(root)
        self.canopy(fus)
        self.wings(root)
        self.tail(aft)
        self.prop(root)
        self.stores(root)
        return root

# ================================================================== ships
class ShipBuilder:
    def __init__(self, spec):
        self.d = spec
        self.usn = spec["nation"] == "usn"
        if self.usn:
            self.m_hull = material("USN_Hull", srgb((0.20, 0.24, 0.31)), 0.7)        # Measure 21 navy blue
            self.m_super = material("USN_Super", srgb((0.30, 0.34, 0.40)), 0.7)
            self.m_deck = material("USN_Deck", srgb((0.22, 0.22, 0.24)), 0.85)       # deck blue stain over the planks
        else:
            self.m_hull = material("IJN_Hull", srgb((0.33, 0.35, 0.36)), 0.7)        # Kure grey
            self.m_super = material("IJN_Super", srgb((0.36, 0.38, 0.39)), 0.7)
            self.m_deck = material("IJN_Deck", srgb((0.52, 0.40, 0.27)), 0.85)       # bare wood planking
        self.m_boot = material("BootTopping", srgb((0.06, 0.06, 0.06)), 0.7)
        self.m_red = material("Antifouling", srgb((0.45, 0.12, 0.10)), 0.8)
        self.m_white = material("DeckWhite", srgb((0.85, 0.85, 0.82)), 0.8)
        self.m_yellow = material("DeckYellow", srgb((0.85, 0.70, 0.18)), 0.8)
        self.m_dark = material("ShipDark", srgb((0.08, 0.08, 0.09)), 0.6, 0.4)
        self.m_steel = material("ShipSteel", srgb((0.35, 0.36, 0.38)), 0.5, 0.6)
        self.m_glass = material("Bridge", srgb((0.05, 0.07, 0.09)), 0.1, 0.3)
        self.m_wire = material("Wire", srgb((0.15, 0.15, 0.15)), 0.4, 0.8)

    def half_width(self, x, y):
        """hull half-breadth at station x (bow +) and height y."""
        d = self.d; L, B = d["length"], d["beam"]
        u = x / (L * 0.5)   # -1 stern .. +1 bow
        if u > 0.25: w = math.sqrt(max(0.0, 1 - ((u - 0.25) / 0.75) ** 2)) ** 1.15
        elif u < -0.7: w = 0.55 + 0.45 * math.sqrt(max(0.0, 1 - ((u + 0.7) / 0.3) ** 2))
        else: w = 1.0
        depth = clamp((y + d["draft"]) / d["draft"], 0, 1)   # bilge: narrower toward the keel
        bilge = 0.55 + 0.45 * math.sqrt(depth)
        flare = 1.0 + 0.12 * clamp(y / max(1.0, d["deckY"]), 0, 1) * clamp((u - 0.3) / 0.7, 0, 1)
        return max(0.05, B * 0.5 * w * bilge * flare)

    def hull(self, root):
        d = self.d; L = d["length"]
        top = d["deckY"] - (5.5 if d["carrier"] else 0.0) if d["carrier"] else d["deckY"]
        if not d["carrier"]: top = d["deckY"] * 0.75
        m = Mesh()
        NX = 48
        ys = [-d["draft"], -d["draft"] * 0.7, -d["draft"] * 0.35, -0.6, 0.0, 1.0, top * 0.5, top]
        xs = [lerp(-L * 0.48, L * 0.5, i / NX) for i in range(NX + 1)]
        def mat_y(y0, y1):
            ym = 0.5 * (y0 + y1)
            return self.m_red if ym < -0.4 else (self.m_boot if ym < 1.0 else self.m_hull)
        for i in range(NX):
            for j in range(len(ys) - 1):
                for sd in (-1, 1):
                    a = v(xs[i], ys[j], sd * self.half_width(xs[i], ys[j])); b = v(xs[i + 1], ys[j], sd * self.half_width(xs[i + 1], ys[j]))
                    c = v(xs[i + 1], ys[j + 1], sd * self.half_width(xs[i + 1], ys[j + 1])); e = v(xs[i], ys[j + 1], sd * self.half_width(xs[i], ys[j + 1]))
                    m.quad(a, b, c, e, mat_y(ys[j], ys[j + 1]))
        # keel and the main (forecastle) deck
        for i in range(NX):
            m.quad(v(xs[i], -d["draft"], -self.half_width(xs[i], -d["draft"])), v(xs[i + 1], -d["draft"], -self.half_width(xs[i + 1], -d["draft"])),
                   v(xs[i + 1], -d["draft"], self.half_width(xs[i + 1], -d["draft"])), v(xs[i], -d["draft"], self.half_width(xs[i], -d["draft"])), self.m_red)
            m.quad(v(xs[i], top, -self.half_width(xs[i], top)), v(xs[i], top, self.half_width(xs[i], top)),
                   v(xs[i + 1], top, self.half_width(xs[i + 1], top)), v(xs[i + 1], top, -self.half_width(xs[i + 1], top)),
                   self.m_deck if not d["carrier"] else self.m_super)
        # transom
        x0 = xs[0]
        m.poly([v(x0, y, -self.half_width(x0, y)) for y in ys] + [v(x0, y, self.half_width(x0, y)) for y in reversed(ys)], self.m_hull)
        return make_object("Hull", m, root, sharp_deg=50)

    def carrier(self, root):
        d = self.d
        y = d["deckY"]; aft, fwd, hw = d["deckAft"], d["deckFwd"], d["deckHalfW"]
        hangar_top = y - 0.6; hull_top = y - 5.5
        # hangar walls between the hull and the flight deck
        m = Mesh()
        x0, x1 = -d["length"] * 0.4, d["length"] * 0.36
        for sd in (-1, 1):
            NX = 24
            for i in range(NX):
                xa, xb = lerp(x0, x1, i / NX), lerp(x0, x1, (i + 1) / NX)
                za, zb = sd * (self.half_width(xa, hull_top) * 0.98), sd * (self.half_width(xb, hull_top) * 0.98)
                mat = self.m_dark if (self.usn and i % 4 in (1, 2)) else self.m_hull   # open roller-curtain bays on the Essex
                m.quad(v(xa, hull_top, za), v(xb, hull_top, zb), v(xb, hangar_top, zb), v(xa, hangar_top, za), mat)
        m.box((x0, hull_top, -2), (x0 + 0.5, hangar_top, 2), self.m_hull)
        # support girders under the deck overhangs fore and aft
        for xx in (aft + 4, aft + 12, fwd - 6, fwd - 16):
            for zz in (-hw * 0.6, 0, hw * 0.6):
                m.cyl(v(xx, hull_top - 1, zz * 0.5), v(xx, y - 0.4, zz), 0.25, 0.25, 6, self.m_hull)
        make_object("Hangar", m, root, smooth=False)
        # flight deck slab with rounded fore and aft ends
        dm = Mesh()
        NX = 40
        def deck_hw(x):
            u = (x - aft) / (fwd - aft)
            k = 1.0
            if u > 0.9: k = 0.55 + 0.45 * math.sqrt(max(0.0, 1 - ((u - 0.9) / 0.1) ** 2))
            if u < 0.03: k = 0.8 + 0.2 * (u / 0.03)
            return hw * k
        xs = [lerp(aft, fwd, i / NX) for i in range(NX + 1)]
        for i in range(NX):
            a, b = xs[i], xs[i + 1]
            dm.quad(v(a, y, -deck_hw(a)), v(a, y, deck_hw(a)), v(b, y, deck_hw(b)), v(b, y, -deck_hw(b)), self.m_deck)
            dm.quad(v(a, y - 0.6, -deck_hw(a)), v(b, y - 0.6, -deck_hw(b)), v(b, y - 0.6, deck_hw(b)), v(a, y - 0.6, deck_hw(a)), self.m_hull)
            for sd in (-1, 1):
                dm.quad(v(a, y - 0.6, sd * deck_hw(a)), v(b, y - 0.6, sd * deck_hw(b)), v(b, y, sd * deck_hw(b)), v(a, y, sd * deck_hw(a)), self.m_hull)
        dm.quad(v(aft, y - 0.6, -deck_hw(aft)), v(aft, y - 0.6, deck_hw(aft)), v(aft, y, deck_hw(aft)), v(aft, y, -deck_hw(aft)), self.m_hull)
        dm.quad(v(fwd, y - 0.6, -deck_hw(fwd)), v(fwd, y, -deck_hw(fwd)), v(fwd, y, deck_hw(fwd)), v(fwd, y - 0.6, deck_hw(fwd)), self.m_hull)
        # markings: centreline, deck-edge lines, ramp stripes
        lift = 0.02
        if self.usn:
            n = 30
            for i in range(n):
                xa = lerp(aft + 6, fwd - 8, i / n); xb = xa + (fwd - aft) / n * 0.55
                dm.quad(v(xa, y + lift, -0.3), v(xa, y + lift, 0.3), v(xb, y + lift, 0.3), v(xb, y + lift, -0.3), self.m_white)
            for i in range(10):   # ramp: alternating stripes
                za, zb = lerp(-hw * 0.9, hw * 0.9, i / 10), lerp(-hw * 0.9, hw * 0.9, (i + 1) / 10)
                dm.quad(v(aft + 0.5, y + lift, za), v(aft + 0.5, y + lift, zb), v(aft + 3, y + lift, zb), v(aft + 3, y + lift, za), self.m_white if i % 2 else self.m_yellow)
        else:
            for sd in (-1, 1):
                dm.quad(v(aft + 2, y + lift, sd * (hw - 1.6)), v(fwd - 4, y + lift, sd * (hw - 1.6)), v(fwd - 4, y + lift, sd * (hw - 1.2)), v(aft + 2, y + lift, sd * (hw - 1.2)), self.m_white)
            dm.quad(v(aft + 2, y + lift, -0.35), v(aft + 2, y + lift, 0.35), v(fwd - 4, y + lift, 0.35), v(fwd - 4, y + lift, -0.35), self.m_white)
            # a hinomaru on the forward deck, aircraft-recognition style
            dm.disc(v(fwd - 30, y + lift * 2, 0), v(0, 1, 0), 5.2, 32, self.m_white)
            dm.disc(v(fwd - 30, y + lift * 3, 0), v(0, 1, 0), 4.4, 32, material("Hinomaru", srgb((0.70, 0.12, 0.12)), 0.8))
        # elevator outlines
        for ex in ((-60, 30, 90) if self.usn else (-70, 10, 80)):
            for k in range(4):
                c0 = [(ex - 7, -7), (ex + 7, -7), (ex + 7, 7), (ex - 7, 7)][k]; c1 = [(ex - 7, -7), (ex + 7, -7), (ex + 7, 7), (ex - 7, 7)][(k + 1) % 4]
                p0, p1 = v(c0[0], y + lift, c0[1]), v(c1[0], y + lift, c1[1])
                n = (p1 - p0).normalized().cross(v(0, 1, 0)) * 0.15
                dm.quad(p0 - n, p0 + n, p1 + n, p1 - n, self.m_dark)
        make_object("FlightDeck", dm, root, smooth=False)
        # arresting wires on their sheaves, and the barrier
        for i, wx in enumerate(d["wires"]):
            wm = Mesh()
            wm.cyl(v(wx, y + 0.12, -d["wireHalfW"]), v(wx, y + 0.12, d["wireHalfW"]), 0.03, 0.03, 5, self.m_wire, False)
            for sd in (-1, 1):
                wm.cyl(v(wx, y, sd * d["wireHalfW"]), v(wx, y + 0.2, sd * d["wireHalfW"]), 0.12, 0.1, 8, self.m_steel)
            make_object("Wire%d" % i, wm, root, smooth=False)
        bm = Mesh()
        bx = d["barrierX"]
        for sd in (-1, 1): bm.cyl(v(bx, y, sd * 12.5), v(bx, y + 1.5, sd * 12.5), 0.08, 0.08, 6, self.m_steel)
        for hgt in (0.5, 0.9, 1.3): bm.cyl(v(bx, y + hgt, -12.5), v(bx, y + hgt, 12.5), 0.03, 0.03, 4, self.m_wire, False)
        make_object("Barrier", bm, root, smooth=False)
        self.island(root)
        if not self.usn: self.ijn_funnels(root)
        for i, L in enumerate(d["landingLights"]):
            lm = Mesh()
            p = Vector(L["pos"])
            lm.box(tuple(p + v(-0.25, -0.25, -0.25)), tuple(p + v(0.25, 0.0, 0.25)), self.m_dark)
            col = (1.0, 0.1, 0.05) if L["red"] else (0.1, 1.0, 0.3)
            lm.sphere(p + v(0, 0.12, 0), 0.22, material("Lamp" + ("Red" if L["red"] else "Green"), col, 0.3, 0, 1.0, col), 8, 5)
            make_object(("LightRed%d" if L["red"] else "LightGreen%d") % i, lm, root)

    def island(self, root):
        d = self.d; b = d["island"]
        lo, hi = Vector(b["lo"]), Vector(b["hi"])
        m = Mesh()
        H = hi.y - lo.y
        if self.usn:
            m.box((lo.x, lo.y, lo.z), (hi.x, lo.y + H * 0.45, hi.z), self.m_super)
            m.box((lo.x + 4, lo.y + H * 0.45, lo.z + 0.5), (hi.x - 6, lo.y + H * 0.62, hi.z - 0.5), self.m_super)
            m.box((lo.x + 6, lo.y + H * 0.56, lo.z + 0.2), (lo.x + 16, lo.y + H * 0.6, hi.z - 0.2), self.m_glass)   # bridge windows
            # funnel, raked aft, with the cap
            fx = hi.x - 10
            m.cyl(v(fx, lo.y + H * 0.4, (lo.z + hi.z) * 0.5), v(fx - 3, hi.y, (lo.z + hi.z) * 0.5), 3.3, 3.0, 14, self.m_super)
            m.cyl(v(fx - 3, hi.y, (lo.z + hi.z) * 0.5), v(fx - 3.2, hi.y + 0.4, (lo.z + hi.z) * 0.5), 3.1, 3.1, 14, self.m_dark)
            # tripod mast with the SK air-search radar
            mx = lo.x + 14
            mz = (lo.z + hi.z) * 0.5
            for dz in (-1.2, 1.2): m.cyl(v(mx - 1, lo.y + H * 0.6, mz + dz), v(mx, hi.y + 8, mz), 0.25, 0.2, 6, self.m_super)
            m.cyl(v(mx + 1.5, lo.y + H * 0.6, mz), v(mx, hi.y + 8, mz), 0.25, 0.2, 6, self.m_super)
            m.obox(v(mx, hi.y + 9.5, mz), (0.15, 2.6, 2.6), v(1, 0, 0), v(0, 1, 0), v(0, 0, 1), self.m_dark)
            m.cyl(v(mx, hi.y + 7.9, mz), v(mx, hi.y + 12, mz), 0.12, 0.08, 5, self.m_super)
            # gun directors on the island
            for dx in (lo.x + 3, hi.x - 2):
                m.box((dx - 1.6, lo.y + H * 0.62, mz - 1.4), (dx + 1.6, lo.y + H * 0.7, mz + 1.4), self.m_super)
                m.cyl(v(dx, lo.y + H * 0.7, mz), v(dx, lo.y + H * 0.76, mz), 1.6, 1.4, 10, self.m_super)
        else:
            m.box((lo.x, lo.y, lo.z), (hi.x, lo.y + H * 0.6, hi.z), self.m_super)
            m.box((lo.x + 2, lo.y + H * 0.6, lo.z + 0.4), (hi.x - 2, lo.y + H * 0.78, hi.z - 0.4), self.m_super)
            m.box((lo.x + 2.5, lo.y + H * 0.66, lo.z + 0.3), (hi.x - 2.5, lo.y + H * 0.72, hi.z - 0.3), self.m_glass)
            mz = (lo.z + hi.z) * 0.5
            m.cyl(v((lo.x + hi.x) * 0.5, lo.y + H * 0.78, mz), v((lo.x + hi.x) * 0.5, hi.y + 6, mz), 0.25, 0.15, 6, self.m_super)
            # Type 21 radar mattress on the island top
            m.obox(v((lo.x + hi.x) * 0.5, lo.y + H * 0.86, mz), (0.12, 1.1, 1.8), v(1, 0, 0), v(0, 1, 0), v(0, 0, 1), self.m_dark)
        make_object("Island", m, root, smooth=False)

    def ijn_funnels(self, root):
        # Shokaku-style: two trunked funnels on the starboard side, curving down and outboard below the deck edge
        d = self.d; y = d["deckY"]
        m = Mesh()
        for fx in (0.0, 9.0):
            z0 = self.half_width(fx, y - 6) - 1.0
            pts = [v(fx, y - 7, z0), v(fx, y - 5, z0 + 2.5), v(fx, y - 4.5, z0 + 5.5), v(fx, y - 6.5, z0 + 8.5)]
            for k in range(len(pts) - 1):
                m.cyl(pts[k], pts[k + 1], 2.2, 2.1, 12, self.m_super, False)
            m.disc(pts[-1], pts[-1] - pts[-2], 2.1, 12, self.m_dark)
        make_object("Funnels", m, root)

    def aa_mount(self, m, a):
        p = Vector(a["pos"]); kind = a["kind"]; n = a["barrels"]
        side = a["side"]
        out = v(0, 0, side if side else 0)
        if kind in (0, 3):   # 5in/38 or 12.7 cm twin
            if kind == 0:
                m.box(tuple(p + v(-2.4, 0, -1.8)), tuple(p + v(2.4, 2.4, 1.8)), self.m_super)
                for dz in ((-0.6, 0.6) if n > 1 else (0.0,)):
                    m.cyl(p + v(1.6, 1.3, dz), p + v(6.5, 1.5, dz), 0.14, 0.12, 6, self.m_dark)
            else:
                m.cyl(p, p + v(0, 0.6, 0), 2.2, 2.2, 12, self.m_super)
                m.box(tuple(p + v(-1.2, 0.6, -1.4)), tuple(p + v(1.2, 2.4, 1.4)), self.m_super)
                for dz in (-0.5, 0.5):
                    m.cyl(p + v(0.8, 1.5, dz), p + v(5.8, 2.2, dz), 0.13, 0.11, 6, self.m_dark)
        elif kind in (1, 4):   # Bofors quad / 25 mm triple: gun tub and barrels
            m.cyl(p + v(0, -0.2, 0), p + v(0, 1.1, 0), 2.0, 2.0, 12, self.m_super, False)
            barrels = 4 if kind == 1 else 3
            for k in range(barrels):
                dz = (k - (barrels - 1) * 0.5) * 0.35
                m.cyl(p + v(0.2, 1.3, dz), p + v(3.2, 2.2, dz), 0.07, 0.06, 5, self.m_dark)
        else:   # 20 mm single with its shield
            m.box(tuple(p + v(0.2, 0.4, -0.6)), tuple(p + v(0.3, 1.4, 0.6)), self.m_super)
            m.cyl(p + v(0, 1.0, 0), p + v(2.3, 1.4, 0), 0.05, 0.04, 5, self.m_dark)

    def guns(self, root):
        m = Mesh()
        for a in self.d["aa"]: self.aa_mount(m, a)
        make_object("Guns", m, root, smooth=False)

    def destroyer(self, root):
        d = self.d; L = d["length"]; top = d["deckY"] * 0.75
        m = Mesh()
        b = d["island"]; lo, hi = Vector(b["lo"]), Vector(b["hi"])
        # forward superstructure and bridge
        m.box((lo.x, top, lo.z), (hi.x, top + (hi.y - top) * 0.55, hi.z), self.m_super)
        m.box((lo.x + 2, top + (hi.y - top) * 0.55, lo.z + 0.4), (hi.x - 1, hi.y, hi.z - 0.4), self.m_super)
        m.box((hi.x - 1.3, hi.y - 1.6, lo.z + 0.5), (hi.x - 0.95, hi.y - 0.8, hi.z - 0.5), self.m_glass)
        m.cyl(v(lo.x + 5, hi.y, 0), v(lo.x + 5, hi.y + 9, 0), 0.2, 0.12, 6, self.m_super)
        m.obox(v(lo.x + 5, hi.y + 7, 0), (0.1, 1.0, 1.6), v(1, 0, 0), v(0, 1, 0), v(0, 0, 1), self.m_dark)
        # funnels
        for fx in ((-2, -16) if self.usn else (-4, -14)):
            m.cyl(v(fx, top, 0), v(fx - 1.2, top + 8.5, 0), 1.6, 1.4, 12, self.m_super)
            m.cyl(v(fx - 1.2, top + 8.5, 0), v(fx - 1.25, top + 9.0, 0), 1.45, 1.45, 12, self.m_dark)
        # torpedo tube mounts on the centreline
        for tx in ((-9, -24) if self.usn else (-9, -22)):
            m.cyl(v(tx, top, 0), v(tx, top + 1.0, 0), 1.3, 1.3, 10, self.m_super)
            for dz in (-0.5, 0, 0.5) if not self.usn else (-0.6, -0.2, 0.2, 0.6):
                m.cyl(v(tx - 3, top + 1.4, dz), v(tx + 3.5, top + 1.4, dz), 0.28, 0.28, 6, self.m_steel)
        # deckhouse aft
        m.box((-L * 0.32, top, -2.5), (-L * 0.22, top + 3.0, 2.5), self.m_super)
        make_object("Superstructure", m, root, smooth=False)

    def build(self):
        root = empty(self.d["key"].upper())
        self.hull(root)
        if self.d["carrier"]: self.carrier(root)
        else: self.destroyer(root)
        self.guns(root)
        return root

# ================================================================== driver
def reset():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    MATS.clear()

def save_and_export(key):
    os.makedirs(out_dir, exist_ok=True); os.makedirs(blend_dir, exist_ok=True)
    bpy.context.preferences.filepaths.save_version = 0
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(blend_dir, key + ".blend"), compress=True)
    kw = dict(filepath=os.path.join(out_dir, key + ".glb"), export_format="GLB", export_yup=True, export_apply=True, use_selection=False)
    try:
        bpy.ops.export_scene.gltf(export_extras=True, **kw)
    except TypeError:
        bpy.ops.export_scene.gltf(**kw)

def main():
    jobs = [(a["key"], a, AircraftBuilder) for a in SPECS["aircraft"]] + [(s["key"], s, ShipBuilder) for s in SPECS["ships"]]
    for key, spec, B in jobs:
        if only and key not in only: continue
        reset()
        root = B(spec).build()
        n = sum(1 for o in bpy.data.objects)
        tris = sum(sum(len(p.vertices) - 2 for p in o.data.polygons) for o in bpy.data.objects if o.type == "MESH")
        save_and_export(key)
        print("built %-7s %3d objects %6d triangles" % (key, n, tris))

main()
