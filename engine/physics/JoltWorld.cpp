#include "physics/JoltWorld.hpp"

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/StateRecorderImpl.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CompoundShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/ScaledShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>

#include <algorithm>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>

namespace foundry::physics {

namespace {
// Object layer = user layer * 2 + (moves ? 1 : 0). Two broadphase trees: static and moving.
constexpr JPH::uint kUserLayers = 16, kObjectLayers = kUserLayers * 2;
const JPH::BroadPhaseLayer kBpStatic(0), kBpMoving(1);
inline JPH::ObjectLayer objLayer(uint8_t user, bool moving) { return JPH::ObjectLayer((user & 15) * 2 + (moving ? 1 : 0)); }

inline JPH::Vec3 jv(V3 v) { return {v.x, v.y, v.z}; }
inline JPH::RVec3 jr(DV3 v) { return {v.x, v.y, v.z}; }
inline JPH::Quat jq(Quat q) { return JPH::Quat(q.x, q.y, q.z, q.w).Normalized(); }
inline V3 fv(JPH::Vec3 v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
inline DV3 fr(JPH::RVec3 v) { return {double(v.GetX()), double(v.GetY()), double(v.GetZ())}; }
inline Quat fq(JPH::Quat q) { return {q.GetW(), q.GetX(), q.GetY(), q.GetZ()}; }
inline JPH::BodyID jb(BodyId id) { return JPH::BodyID(id); }
inline JPH::EMotionType jm(Motion m) {
    return m == Motion::Static ? JPH::EMotionType::Static : m == Motion::Kinematic ? JPH::EMotionType::Kinematic : JPH::EMotionType::Dynamic;
}

std::mutex gInitMutex;
int gInitCount = 0;
void joltInit() {
    std::lock_guard<std::mutex> lock(gInitMutex);
    if (gInitCount++ == 0) {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    }
}
void joltShutdown() {
    std::lock_guard<std::mutex> lock(gInitMutex);
    if (--gInitCount == 0) {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
}

// Ray / overlap filter: only the user layers in the mask.
class MaskLayerFilter final : public JPH::ObjectLayerFilter {
public:
    explicit MaskLayerFilter(uint16_t m) : mask(m) {}
    bool ShouldCollide(JPH::ObjectLayer l) const override { return (mask >> (l / 2)) & 1; }
    uint16_t mask;
};
} // namespace

JoltWorld::Config::Config() {
    for (auto& row : collide) for (bool& c : row) c = true;
}

struct JoltWorld::Impl : public JPH::ContactListener {
    JPH::BroadPhaseLayerInterfaceTable bpInterface{kObjectLayers, 2};
    JPH::ObjectLayerPairFilterTable pairFilter{kObjectLayers};
    std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilterTable> objVsBp;
    std::unique_ptr<JPH::TempAllocatorImpl> temp;
    std::unique_ptr<JPH::JobSystemThreadPool> jobs;
    JPH::PhysicsSystem system;

    std::vector<JPH::RefConst<JPH::Shape>> shapes;   // ShapeId - 1
    std::vector<uint32_t> freeShapes;
    struct ConstraintSlot { JPH::Ref<JPH::TwoBodyConstraint> c; int kind = 0; };   // 1 fixed 2 point 3 hinge 4 slider 5 distance
    std::vector<ConstraintSlot> constraints;           // ConstraintId - 1
    size_t liveConstraints = 0;
    struct Char { std::unique_ptr<JPH::CharacterVirtual> c; CharacterDesc desc; };
    std::vector<Char> chars;                           // CharacterId - 1
    std::set<uint32_t> sensors;
    std::unordered_map<uint64_t, int> jointPairs;     // bodies joined by a constraint don't collide with each other
    size_t bodies = 0;

    // contact bookkeeping (callbacks arrive on worker threads)
    std::mutex mu;
    std::map<std::pair<uint32_t, uint32_t>, int> pairCount;
    std::vector<JoltContact> pending;

    JPH::BodyInterface& bi() { return system.GetBodyInterfaceNoLock(); }
    const JPH::BodyInterface& bi() const { return system.GetBodyInterfaceNoLock(); }

    JPH::RefConst<JPH::Shape> shape(ShapeId id) const {
        return id >= 1 && id <= shapes.size() ? shapes[id - 1] : nullptr;
    }
    ShapeId addShape(const JPH::RefConst<JPH::Shape>& s) {
        if (!freeShapes.empty()) { uint32_t i = freeShapes.back(); freeShapes.pop_back(); shapes[i] = s; return i + 1; }
        shapes.push_back(s);
        return ShapeId(shapes.size());
    }
    JPH::TwoBodyConstraint* constraint(ConstraintId id, int kind = 0) const {
        if (id < 1 || id > constraints.size() || !constraints[id - 1].c) return nullptr;
        if (kind && constraints[id - 1].kind != kind) return nullptr;
        return constraints[id - 1].c.GetPtr();
    }
    ConstraintId addConstraintSlot(JPH::TwoBodyConstraint* c, int kind) {
        system.AddConstraint(c);
        joinPair(c, +1);
        ++liveConstraints;
        for (size_t i = 0; i < constraints.size(); ++i)
            if (!constraints[i].c) { constraints[i] = {c, kind}; return ConstraintId(i + 1); }
        constraints.push_back({c, kind});
        return ConstraintId(constraints.size());
    }

    static uint64_t pairKey(JPH::BodyID a, JPH::BodyID b) {
        uint64_t x = a.GetIndexAndSequenceNumber(), y = b.GetIndexAndSequenceNumber();
        return x < y ? (x << 32 | y) : (y << 32 | x);
    }
    void joinPair(const JPH::TwoBodyConstraint* c, int delta) {
        uint64_t k = pairKey(c->GetBody1()->GetID(), c->GetBody2()->GetID());
        if ((jointPairs[k] += delta) <= 0) jointPairs.erase(k);
    }
    // read-only during step() (the map only changes between steps)
    JPH::ValidateResult OnContactValidate(const JPH::Body& b1, const JPH::Body& b2, JPH::RVec3Arg, const JPH::CollideShapeResult&) override {
        if (!jointPairs.empty() && jointPairs.count(pairKey(b1.GetID(), b2.GetID()))) return JPH::ValidateResult::RejectAllContactsForThisBodyPair;
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }
    static std::pair<uint32_t, uint32_t> key(JPH::BodyID a, JPH::BodyID b) {
        uint32_t x = a.GetIndexAndSequenceNumber(), y = b.GetIndexAndSequenceNumber();
        return x < y ? std::pair{x, y} : std::pair{y, x};
    }
    void OnContactAdded(const JPH::Body& b1, const JPH::Body& b2, const JPH::ContactManifold& m, JPH::ContactSettings&) override {
        JoltContact e;
        e.kind = JoltContact::Begin;
        e.a = b1.GetID().GetIndexAndSequenceNumber(); e.b = b2.GetID().GetIndexAndSequenceNumber();
        e.sensor = b1.IsSensor() || b2.IsSensor();
        JPH::RVec3 p = m.GetWorldSpaceContactPointOn1(0);
        e.point = fr(p);
        e.normal = fv(m.mWorldSpaceNormal);
        e.approachSpeed = (b1.GetPointVelocity(p) - b2.GetPointVelocity(p)).Dot(m.mWorldSpaceNormal);
        std::lock_guard<std::mutex> lock(mu);
        if (pairCount[key(b1.GetID(), b2.GetID())]++ == 0) pending.push_back(e);
    }
    void OnContactRemoved(const JPH::SubShapeIDPair& pair) override {
        std::lock_guard<std::mutex> lock(mu);
        auto it = pairCount.find(key(pair.GetBody1ID(), pair.GetBody2ID()));
        if (it == pairCount.end()) return;
        if (--it->second == 0) {
            JoltContact e;
            e.kind = JoltContact::End;
            e.a = pair.GetBody1ID().GetIndexAndSequenceNumber(); e.b = pair.GetBody2ID().GetIndexAndSequenceNumber();
            e.sensor = sensors.count(e.a) || sensors.count(e.b);
            pending.push_back(e);
            pairCount.erase(it);
        }
    }
    void forgetBody(uint32_t id) {   // removing a body drops its contacts without OnContactRemoved
        std::lock_guard<std::mutex> lock(mu);
        for (auto it = pairCount.begin(); it != pairCount.end();) {
            if (it->first.first == id || it->first.second == id) {
                JoltContact e; e.kind = JoltContact::End; e.a = it->first.first; e.b = it->first.second;
                e.sensor = sensors.count(e.a) || sensors.count(e.b);
                pending.push_back(e);
                it = pairCount.erase(it);
            } else ++it;
        }
        sensors.erase(id);
    }
};

JoltWorld::JoltWorld() : JoltWorld(Config{}) {}

JoltWorld::JoltWorld(const Config& cfg) {
    joltInit();
    m_ = std::make_unique<Impl>();
    Impl& m = *m_;
    for (JPH::uint u = 0; u < kUserLayers; ++u) {
        m.bpInterface.MapObjectToBroadPhaseLayer(objLayer(uint8_t(u), false), kBpStatic);
        m.bpInterface.MapObjectToBroadPhaseLayer(objLayer(uint8_t(u), true), kBpMoving);
    }
    for (JPH::uint a = 0; a < kUserLayers; ++a)
        for (JPH::uint b = 0; b < kUserLayers; ++b) {
            if (!cfg.collide[a][b] || !cfg.collide[b][a]) continue;
            // moving vs moving, moving vs static (never static vs static)
            m.pairFilter.EnableCollision(objLayer(uint8_t(a), true), objLayer(uint8_t(b), true));
            m.pairFilter.EnableCollision(objLayer(uint8_t(a), true), objLayer(uint8_t(b), false));
        }
    m.objVsBp = std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterTable>(m.bpInterface, 2, m.pairFilter, kObjectLayers);
    m.temp = std::make_unique<JPH::TempAllocatorImpl>(32u << 20);
    int threads = cfg.threads < 0 ? std::max(1, int(std::thread::hardware_concurrency()) - 1) : cfg.threads;
    m.jobs = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, threads);
    m.system.Init(cfg.maxBodies, 0, cfg.maxBodyPairs, cfg.maxContactConstraints, m.bpInterface, *m.objVsBp, m.pairFilter);
    m.system.SetContactListener(&m);
    JPH::PhysicsSettings ps = m.system.GetPhysicsSettings();
    ps.mPenetrationSlop = cfg.penetrationSlop;
    ps.mSpeculativeContactDistance = std::max(cfg.penetrationSlop, 0.01f);
    m.system.SetPhysicsSettings(ps);
    m.system.SetGravity(jv(cfg.gravity));
}

JoltWorld::~JoltWorld() {
    if (m_) {
        Impl& m = *m_;
        m.chars.clear();
        for (auto& c : m.constraints) if (c.c) m.system.RemoveConstraint(c.c);
        m.constraints.clear();
        JPH::BodyIDVector ids;
        m.system.GetBodies(ids);
        if (!ids.empty()) {
            JPH::BodyIDVector added;
            for (JPH::BodyID id : ids) if (m.bi().IsAdded(id)) added.push_back(id);
            if (!added.empty()) m.bi().RemoveBodies(added.data(), int(added.size()));
            m.bi().DestroyBodies(ids.data(), int(ids.size()));
        }
        m.shapes.clear();
        m_.reset();
    }
    joltShutdown();
}

// ---------------------------------------------------------------- shapes
ShapeId JoltWorld::createBox(V3 h, float density, float convexRadius) {
    JPH::BoxShapeSettings s(jv(h), std::min(convexRadius, std::min({h.x, h.y, h.z}) * 0.5f));
    s.SetDensity(density);
    auto r = s.Create();
    if (r.HasError()) { error_ = r.GetError().c_str(); return 0; }
    return m_->addShape(r.Get());
}
ShapeId JoltWorld::createSphere(float radius, float density) {
    JPH::SphereShapeSettings s(radius);
    s.SetDensity(density);
    auto r = s.Create();
    if (r.HasError()) { error_ = r.GetError().c_str(); return 0; }
    return m_->addShape(r.Get());
}
ShapeId JoltWorld::createCapsule(float halfHeight, float radius, float density) {
    JPH::CapsuleShapeSettings s(halfHeight, radius);
    s.SetDensity(density);
    auto r = s.Create();
    if (r.HasError()) { error_ = r.GetError().c_str(); return 0; }
    return m_->addShape(r.Get());
}
ShapeId JoltWorld::createCylinder(float halfHeight, float radius, float density) {
    JPH::CylinderShapeSettings s(halfHeight, radius, std::min(0.02f, std::min(halfHeight, radius) * 0.5f));
    s.SetDensity(density);
    auto r = s.Create();
    if (r.HasError()) { error_ = r.GetError().c_str(); return 0; }
    return m_->addShape(r.Get());
}
ShapeId JoltWorld::createConvexHull(const std::vector<V3>& points, float density, float convexRadius) {
    JPH::Array<JPH::Vec3> pts;
    pts.reserve(points.size());
    for (V3 p : points) pts.push_back(jv(p));
    JPH::ConvexHullShapeSettings s(pts, convexRadius);
    s.SetDensity(density);
    auto r = s.Create();
    if (r.HasError()) { error_ = r.GetError().c_str(); return 0; }
    return m_->addShape(r.Get());
}
ShapeId JoltWorld::createMesh(const std::vector<V3>& tv) {
    JPH::TriangleList tris;
    tris.reserve(tv.size() / 3);
    for (size_t i = 0; i + 2 < tv.size(); i += 3)
        tris.push_back(JPH::Triangle(JPH::Float3(tv[i].x, tv[i].y, tv[i].z), JPH::Float3(tv[i + 1].x, tv[i + 1].y, tv[i + 1].z),
                                     JPH::Float3(tv[i + 2].x, tv[i + 2].y, tv[i + 2].z)));
    JPH::MeshShapeSettings s(tris);
    auto r = s.Create();
    if (r.HasError()) { error_ = r.GetError().c_str(); return 0; }
    return m_->addShape(r.Get());
}
ShapeId JoltWorld::createCompound(const std::vector<CompoundChild>& children) {
    JPH::StaticCompoundShapeSettings s;
    for (const CompoundChild& c : children) {
        JPH::RefConst<JPH::Shape> sh = m_->shape(c.shape);
        if (!sh) { error_ = "createCompound: invalid child shape"; return 0; }
        s.AddShape(jv(c.position), jq(c.rotation), sh);
    }
    auto r = s.Create(*m_->temp);
    if (r.HasError()) { error_ = r.GetError().c_str(); return 0; }
    return m_->addShape(r.Get());
}
ShapeId JoltWorld::createScaled(ShapeId shape, V3 scale) {
    JPH::RefConst<JPH::Shape> sh = m_->shape(shape);
    if (!sh) { error_ = "createScaled: invalid shape"; return 0; }
    auto r = sh->ScaleShape(jv(scale));
    if (r.HasError()) { error_ = r.GetError().c_str(); return 0; }
    return m_->addShape(r.Get());
}
ShapeId JoltWorld::createOffsetCenterOfMass(ShapeId shape, V3 offset) {
    JPH::RefConst<JPH::Shape> sh = m_->shape(shape);
    if (!sh) { error_ = "createOffsetCenterOfMass: invalid shape"; return 0; }
    JPH::OffsetCenterOfMassShapeSettings s(jv(offset), sh);
    auto r = s.Create();
    if (r.HasError()) { error_ = r.GetError().c_str(); return 0; }
    return m_->addShape(r.Get());
}
void JoltWorld::releaseShape(ShapeId id) {
    if (id < 1 || id > m_->shapes.size() || !m_->shapes[id - 1]) return;
    m_->shapes[id - 1] = nullptr;
    m_->freeShapes.push_back(id - 1);
}
V3 JoltWorld::shapeCenterOfMass(ShapeId id) const {
    JPH::RefConst<JPH::Shape> sh = m_->shape(id);
    return sh ? fv(sh->GetCenterOfMass()) : V3{};
}

// ---------------------------------------------------------------- bodies
BodyId JoltWorld::addBody(const JoltBodyDesc& d, bool activate) {
    JPH::RefConst<JPH::Shape> sh = m_->shape(d.shape);
    if (!sh) { error_ = "addBody: invalid shape"; return kNoBody; }
    const bool moving = d.motion != Motion::Static;
    JPH::BodyCreationSettings s(sh.GetPtr(), jr(d.position), jq(d.rotation), jm(d.motion), objLayer(d.layer, moving));
    s.mAllowDynamicOrKinematic = sh->GetType() != JPH::EShapeType::Mesh;
    s.mIsSensor = d.sensor;
    s.mAllowSleeping = d.allowSleep;
    s.mMotionQuality = d.continuous ? JPH::EMotionQuality::LinearCast : JPH::EMotionQuality::Discrete;
    s.mFriction = d.friction;
    s.mRestitution = d.restitution;
    s.mLinearDamping = d.linearDamping;
    s.mAngularDamping = d.angularDamping;
    s.mGravityFactor = d.gravityFactor;
    s.mLinearVelocity = jv(d.linearVelocity);
    s.mAngularVelocity = jv(d.angularVelocity);
    s.mUserData = d.userData;
    if (d.sensor && d.motion != Motion::Dynamic) s.mCollideKinematicVsNonDynamic = true;
    if (d.mass > 0) {
        s.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        s.mMassPropertiesOverride.mMass = d.mass;
    }
    JPH::BodyID id = m_->bi().CreateAndAddBody(s, activate && moving ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
    if (id.IsInvalid()) { error_ = "addBody: out of bodies"; return kNoBody; }
    ++m_->bodies;
    if (d.sensor) m_->sensors.insert(id.GetIndexAndSequenceNumber());
    return id.GetIndexAndSequenceNumber();
}
void JoltWorld::removeBody(BodyId id) {
    if (!valid(id)) return;
    // constraints that reference the body go first
    for (size_t i = 0; i < m_->constraints.size(); ++i) {
        auto& c = m_->constraints[i];
        if (c.c && (c.c->GetBody1()->GetID() == jb(id) || c.c->GetBody2()->GetID() == jb(id))) removeConstraint(ConstraintId(i + 1));
    }
    m_->bi().RemoveBody(jb(id));
    m_->bi().DestroyBody(jb(id));
    m_->forgetBody(id);
    --m_->bodies;
}
bool JoltWorld::valid(BodyId id) const {
    if (id == kNoBody) return false;
    JPH::BodyLockRead lock(m_->system.GetBodyLockInterfaceNoLock(), jb(id));
    return lock.Succeeded();
}
size_t JoltWorld::bodyCount() const { return m_->bodies; }

DV3 JoltWorld::position(BodyId id) const { return fr(m_->bi().GetPosition(jb(id))); }
Quat JoltWorld::rotation(BodyId id) const { return fq(m_->bi().GetRotation(jb(id))); }
DV3 JoltWorld::centerOfMass(BodyId id) const { return fr(m_->bi().GetCenterOfMassPosition(jb(id))); }
V3 JoltWorld::linearVelocity(BodyId id) const { return fv(m_->bi().GetLinearVelocity(jb(id))); }
V3 JoltWorld::angularVelocity(BodyId id) const { return fv(m_->bi().GetAngularVelocity(jb(id))); }
float JoltWorld::mass(BodyId id) const {
    JPH::BodyLockRead lock(m_->system.GetBodyLockInterfaceNoLock(), jb(id));
    if (!lock.Succeeded() || !lock.GetBody().GetMotionPropertiesUnchecked()) return 0;
    float inv = lock.GetBody().GetMotionPropertiesUnchecked()->GetInverseMassUnchecked();
    return inv > 0 ? 1.0f / inv : 0.0f;
}
bool JoltWorld::active(BodyId id) const { return m_->bi().IsActive(jb(id)); }
Motion JoltWorld::motion(BodyId id) const {
    switch (m_->bi().GetMotionType(jb(id))) {
    case JPH::EMotionType::Static: return Motion::Static;
    case JPH::EMotionType::Kinematic: return Motion::Kinematic;
    default: return Motion::Dynamic;
    }
}
uint64_t JoltWorld::userData(BodyId id) const { return m_->bi().GetUserData(jb(id)); }
void JoltWorld::setUserData(BodyId id, uint64_t data) { m_->bi().SetUserData(jb(id), data); }

void JoltWorld::setTransform(BodyId id, DV3 p, Quat q, bool act) {
    m_->bi().SetPositionAndRotation(jb(id), jr(p), jq(q), act ? JPH::EActivation::Activate : JPH::EActivation::DontActivate);
}
void JoltWorld::moveKinematic(BodyId id, DV3 p, Quat q, float dt) { m_->bi().MoveKinematic(jb(id), jr(p), jq(q), dt); }
void JoltWorld::setLinearVelocity(BodyId id, V3 v) { m_->bi().SetLinearVelocity(jb(id), jv(v)); }
void JoltWorld::setAngularVelocity(BodyId id, V3 w) { m_->bi().SetAngularVelocity(jb(id), jv(w)); }
void JoltWorld::addForce(BodyId id, V3 f) { m_->bi().AddForce(jb(id), jv(f)); }
void JoltWorld::addForceAt(BodyId id, V3 f, DV3 p) { m_->bi().AddForce(jb(id), jv(f), jr(p)); }
void JoltWorld::addTorque(BodyId id, V3 t) { m_->bi().AddTorque(jb(id), jv(t)); }
void JoltWorld::addImpulse(BodyId id, V3 i) { m_->bi().AddImpulse(jb(id), jv(i)); }
void JoltWorld::addImpulseAt(BodyId id, V3 i, DV3 p) { m_->bi().AddImpulse(jb(id), jv(i), jr(p)); }
void JoltWorld::setMotion(BodyId id, Motion mo) {
    JPH::ObjectLayer cur = m_->bi().GetObjectLayer(jb(id));
    m_->bi().SetMotionType(jb(id), jm(mo), mo == Motion::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
    m_->bi().SetObjectLayer(jb(id), objLayer(uint8_t(cur / 2), mo != Motion::Static));
}
void JoltWorld::setShape(BodyId id, ShapeId shape, bool updateMass) {
    JPH::RefConst<JPH::Shape> sh = m_->shape(shape);
    if (sh) m_->bi().SetShape(jb(id), sh.GetPtr(), updateMass, JPH::EActivation::Activate);
}
void JoltWorld::setFriction(BodyId id, float f) { m_->bi().SetFriction(jb(id), f); }
void JoltWorld::setRestitution(BodyId id, float r) { m_->bi().SetRestitution(jb(id), r); }
void JoltWorld::setGravityFactor(BodyId id, float g) { m_->bi().SetGravityFactor(jb(id), g); }
void JoltWorld::activate(BodyId id) { m_->bi().ActivateBody(jb(id)); }
void JoltWorld::deactivate(BodyId id) { m_->bi().DeactivateBody(jb(id)); }

// ---------------------------------------------------------------- constraints
namespace {
JPH::Vec3 perpendicular(JPH::Vec3 a) { return a.GetNormalizedPerpendicular(); }
}
ConstraintId JoltWorld::addFixed(BodyId a, BodyId b) {
    JPH::FixedConstraintSettings s;
    s.mAutoDetectPoint = true;
    JPH::TwoBodyConstraint* c = m_->system.GetBodyInterfaceNoLock().CreateConstraint(&s, jb(a), jb(b));
    return c ? m_->addConstraintSlot(c, 1) : 0;
}
ConstraintId JoltWorld::addPoint(BodyId a, BodyId b, DV3 p) {
    JPH::PointConstraintSettings s;
    s.mPoint1 = s.mPoint2 = jr(p);
    JPH::TwoBodyConstraint* c = m_->bi().CreateConstraint(&s, jb(a), jb(b));
    return c ? m_->addConstraintSlot(c, 2) : 0;
}
ConstraintId JoltWorld::addHinge(BodyId a, BodyId b, DV3 p, V3 axis, float lo, float hi) {
    JPH::HingeConstraintSettings s;
    s.mPoint1 = s.mPoint2 = jr(p);
    s.mHingeAxis1 = s.mHingeAxis2 = jv(normalize(axis));
    s.mNormalAxis1 = s.mNormalAxis2 = perpendicular(s.mHingeAxis1);
    if (lo <= hi) { s.mLimitsMin = std::max(lo, -JPH::JPH_PI); s.mLimitsMax = std::min(hi, JPH::JPH_PI); }
    JPH::TwoBodyConstraint* c = m_->bi().CreateConstraint(&s, jb(a), jb(b));
    return c ? m_->addConstraintSlot(c, 3) : 0;
}
ConstraintId JoltWorld::addSlider(BodyId a, BodyId b, DV3 p, V3 axis, float lo, float hi) {
    JPH::SliderConstraintSettings s;
    s.mPoint1 = s.mPoint2 = jr(p);
    s.SetSliderAxis(jv(normalize(axis)));
    if (lo <= hi) { s.mLimitsMin = lo; s.mLimitsMax = hi; }
    JPH::TwoBodyConstraint* c = m_->bi().CreateConstraint(&s, jb(a), jb(b));
    return c ? m_->addConstraintSlot(c, 4) : 0;
}
ConstraintId JoltWorld::addDistance(BodyId a, BodyId b, DV3 pa, DV3 pb, float mn, float mx, float freq, float damp) {
    JPH::DistanceConstraintSettings s;
    s.mPoint1 = jr(pa); s.mPoint2 = jr(pb);
    s.mMinDistance = mn; s.mMaxDistance = mx;
    if (freq > 0) s.mLimitsSpringSettings = JPH::SpringSettings(JPH::ESpringMode::FrequencyAndDamping, freq, damp);
    JPH::TwoBodyConstraint* c = m_->bi().CreateConstraint(&s, jb(a), jb(b));
    return c ? m_->addConstraintSlot(c, 5) : 0;
}
void JoltWorld::removeConstraint(ConstraintId id) {
    JPH::TwoBodyConstraint* c = m_->constraint(id);
    if (!c) return;
    m_->bi().ActivateConstraint(c);   // wake both sides so they react to the change
    m_->system.RemoveConstraint(c);
    m_->joinPair(c, -1);
    m_->constraints[id - 1] = {};
    --m_->liveConstraints;
}
void JoltWorld::setConstraintEnabled(ConstraintId id, bool on) {
    if (JPH::TwoBodyConstraint* c = m_->constraint(id)) { c->SetEnabled(on); m_->bi().ActivateConstraint(c); }
}
void JoltWorld::setMotorVelocity(ConstraintId id, float target, float maxForce) {
    if (auto* h = static_cast<JPH::HingeConstraint*>(m_->constraint(id, 3))) {
        h->GetMotorSettings().SetTorqueLimit(maxForce);
        h->SetMotorState(JPH::EMotorState::Velocity);
        h->SetTargetAngularVelocity(target);
        m_->bi().ActivateConstraint(h);
    } else if (auto* s = static_cast<JPH::SliderConstraint*>(m_->constraint(id, 4))) {
        s->GetMotorSettings().SetForceLimit(maxForce);
        s->SetMotorState(JPH::EMotorState::Velocity);
        s->SetTargetVelocity(target);
        m_->bi().ActivateConstraint(s);
    }
}
void JoltWorld::setMotorPosition(ConstraintId id, float target, float maxForce) {
    if (auto* h = static_cast<JPH::HingeConstraint*>(m_->constraint(id, 3))) {
        h->GetMotorSettings().SetTorqueLimit(maxForce);
        h->SetMotorState(JPH::EMotorState::Position);
        h->SetTargetAngle(target);
        m_->bi().ActivateConstraint(h);
    } else if (auto* s = static_cast<JPH::SliderConstraint*>(m_->constraint(id, 4))) {
        s->GetMotorSettings().SetForceLimit(maxForce);
        s->SetMotorState(JPH::EMotorState::Position);
        s->SetTargetPosition(target);
        m_->bi().ActivateConstraint(s);
    }
}
void JoltWorld::setMotorOff(ConstraintId id) {
    if (auto* h = static_cast<JPH::HingeConstraint*>(m_->constraint(id, 3))) h->SetMotorState(JPH::EMotorState::Off);
    else if (auto* s = static_cast<JPH::SliderConstraint*>(m_->constraint(id, 4))) s->SetMotorState(JPH::EMotorState::Off);
}
float JoltWorld::hingeAngle(ConstraintId id) const {
    auto* h = static_cast<JPH::HingeConstraint*>(m_->constraint(id, 3));
    return h ? h->GetCurrentAngle() : 0.0f;
}
float JoltWorld::sliderPosition(ConstraintId id) const {
    auto* s = static_cast<JPH::SliderConstraint*>(m_->constraint(id, 4));
    return s ? s->GetCurrentPosition() : 0.0f;
}
float JoltWorld::constraintImpulse(ConstraintId id) const {
    JPH::TwoBodyConstraint* c = m_->constraint(id);
    if (!c) return 0;
    switch (m_->constraints[id - 1].kind) {
    case 1: { auto* f = static_cast<JPH::FixedConstraint*>(c); return f->GetTotalLambdaPosition().Length() + f->GetTotalLambdaRotation().Length(); }
    case 2: return static_cast<JPH::PointConstraint*>(c)->GetTotalLambdaPosition().Length();
    case 3: {
        auto* h = static_cast<JPH::HingeConstraint*>(c);
        auto r = h->GetTotalLambdaRotation();
        return h->GetTotalLambdaPosition().Length() + std::sqrt(r[0] * r[0] + r[1] * r[1]) + std::fabs(h->GetTotalLambdaRotationLimits()) +
               std::fabs(h->GetTotalLambdaMotor());
    }
    case 4: {
        auto* sl = static_cast<JPH::SliderConstraint*>(c);
        auto l = sl->GetTotalLambdaPosition();
        return std::sqrt(l[0] * l[0] + l[1] * l[1]) + sl->GetTotalLambdaRotation().Length() + std::fabs(sl->GetTotalLambdaPositionLimits()) +
               std::fabs(sl->GetTotalLambdaMotor());
    }
    case 5: return std::fabs(static_cast<JPH::DistanceConstraint*>(c)->GetTotalLambdaPosition());
    default: return 0;
    }
}
size_t JoltWorld::constraintCount() const { return m_->liveConstraints; }

// ---------------------------------------------------------------- simulation
void JoltWorld::step(float dt, int collisionSteps) {
    m_->system.Update(dt, std::max(1, collisionSteps), m_->temp.get(), m_->jobs.get());
    std::lock_guard<std::mutex> lock(m_->mu);
    events_.swap(m_->pending);
    m_->pending.clear();
}
void JoltWorld::setGravity(V3 g) { m_->system.SetGravity(jv(g)); }
V3 JoltWorld::gravity() const { return fv(m_->system.GetGravity()); }
void JoltWorld::optimizeBroadPhase() { m_->system.OptimizeBroadPhase(); }

// ---------------------------------------------------------------- queries
bool JoltWorld::raycast(DV3 origin, V3 dir, float maxDist, JoltRayHit& hit, uint16_t mask, BodyId ignore) const {
    V3 d = normalize(dir) * maxDist;
    JPH::RRayCast ray{jr(origin), jv(d)};
    JPH::RayCastResult r;
    MaskLayerFilter layers(mask);
    JPH::IgnoreSingleBodyFilter skip(jb(ignore));
    JPH::BodyFilter all;
    if (!m_->system.GetNarrowPhaseQueryNoLock().CastRay(ray, r, {}, layers, ignore != kNoBody ? static_cast<const JPH::BodyFilter&>(skip) : all))
        return false;
    hit.body = r.mBodyID.GetIndexAndSequenceNumber();
    hit.fraction = r.mFraction;
    JPH::RVec3 p = ray.GetPointOnRay(r.mFraction);
    hit.point = fr(p);
    hit.child = -1;
    JPH::BodyLockRead lock(m_->system.GetBodyLockInterfaceNoLock(), r.mBodyID);
    if (lock.Succeeded()) {
        const JPH::Body& b = lock.GetBody();
        hit.normal = fv(b.GetWorldSpaceSurfaceNormal(r.mSubShapeID2, p));
        hit.userData = b.GetUserData();
        // which compound child (the body shape may be wrapped by scale / centre-of-mass decorators)
        const JPH::Shape* s = b.GetShape();
        JPH::SubShapeID sub = r.mSubShapeID2;
        while (s) {
            if (s->GetType() == JPH::EShapeType::Compound) {
                JPH::SubShapeID rem;
                hit.child = int(static_cast<const JPH::CompoundShape*>(s)->GetSubShapeIndexFromID(sub, rem));
                break;
            }
            if (s->GetType() == JPH::EShapeType::Decorated) s = static_cast<const JPH::DecoratedShape*>(s)->GetInnerShape();
            else break;
        }
    }
    return true;
}
std::vector<BodyId> JoltWorld::overlapSphere(DV3 c, float radius, uint16_t mask) const {
    std::vector<BodyId> out;
    JPH::SphereShape sphere(radius);
    sphere.SetEmbedded();
    JPH::CollideShapeSettings settings;
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
    MaskLayerFilter layers(mask);
    m_->system.GetNarrowPhaseQueryNoLock().CollideShape(&sphere, JPH::Vec3::sReplicate(1.0f), JPH::RMat44::sTranslation(jr(c)), settings,
                                                        jr(c), collector, {}, layers);
    for (const auto& h : collector.mHits) {
        BodyId id = h.mBodyID2.GetIndexAndSequenceNumber();
        if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
    }
    return out;
}

// ---------------------------------------------------------------- characters
CharacterId JoltWorld::addCharacter(const CharacterDesc& d, DV3 feet) {
    const float r = d.radius, halfCyl = std::max(0.01f, d.height * 0.5f - r);
    JPH::Ref<JPH::CharacterVirtualSettings> s = new JPH::CharacterVirtualSettings();
    s->mShape = JPH::RotatedTranslatedShapeSettings(JPH::Vec3(0, halfCyl + r, 0), JPH::Quat::sIdentity(), new JPH::CapsuleShape(halfCyl, r)).Create().Get();
    s->mMaxSlopeAngle = JPH::DegreesToRadians(d.maxSlopeDeg);
    s->mMass = d.mass;
    s->mMaxStrength = d.maxPushForce;
    s->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -r);   // contacts below the lower hemisphere centre support
    s->mInnerBodyLayer = objLayer(d.layer, true);
    s->mInnerBodyShape = new JPH::CapsuleShape(halfCyl, r * 0.9f);
    auto c = std::make_unique<JPH::CharacterVirtual>(s.GetPtr(), jr(feet), JPH::Quat::sIdentity(), d.userData, &m_->system);
    for (size_t i = 0; i < m_->chars.size(); ++i)
        if (!m_->chars[i].c) { m_->chars[i] = {std::move(c), d}; return CharacterId(i + 1); }
    m_->chars.push_back({std::move(c), d});
    return CharacterId(m_->chars.size());
}
void JoltWorld::removeCharacter(CharacterId id) {
    if (id >= 1 && id <= m_->chars.size()) m_->chars[id - 1] = {};
}
void JoltWorld::moveCharacter(CharacterId id, V3 horiz, float jump, float dt) {
    if (id < 1 || id > m_->chars.size() || !m_->chars[id - 1].c || dt <= 0) return;
    JPH::CharacterVirtual& ch = *m_->chars[id - 1].c;
    const CharacterDesc& d = m_->chars[id - 1].desc;
    ch.UpdateGroundVelocity();
    const JPH::Vec3 up = ch.GetUp(), gravity = m_->system.GetGravity();
    JPH::Vec3 vel = ch.GetLinearVelocity();
    JPH::Vec3 vertical = up * vel.Dot(up);
    JPH::Vec3 ground = ch.GetGroundVelocity();
    const bool towardsGround = (vertical.Dot(up) - ground.Dot(up)) < 0.1f;
    JPH::Vec3 nv;
    if (ch.GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround && towardsGround) {
        nv = ground;
        if (jump > 0) nv += up * jump;
    } else nv = vertical;
    nv += gravity * dt;
    nv += jv(horiz) - up * jv(horiz).Dot(up);
    ch.SetLinearVelocity(nv);
    JPH::CharacterVirtual::ExtendedUpdateSettings us;
    us.mWalkStairsStepUp = up * d.maxStepHeight;
    us.mStickToFloorStepDown = -up * std::max(0.5f, d.maxStepHeight);
    const JPH::ObjectLayer layer = objLayer(d.layer, true);
    ch.ExtendedUpdate(dt, gravity, us, m_->system.GetDefaultBroadPhaseLayerFilter(layer), m_->system.GetDefaultLayerFilter(layer), {}, {},
                      *m_->temp);
}
DV3 JoltWorld::characterPosition(CharacterId id) const {
    return id >= 1 && id <= m_->chars.size() && m_->chars[id - 1].c ? fr(m_->chars[id - 1].c->GetPosition()) : DV3{};
}
void JoltWorld::setCharacterPosition(CharacterId id, DV3 p) {
    if (id >= 1 && id <= m_->chars.size() && m_->chars[id - 1].c) {
        m_->chars[id - 1].c->SetPosition(jr(p));
        m_->chars[id - 1].c->SetLinearVelocity(JPH::Vec3::sZero());
    }
}
V3 JoltWorld::characterVelocity(CharacterId id) const {
    return id >= 1 && id <= m_->chars.size() && m_->chars[id - 1].c ? fv(m_->chars[id - 1].c->GetLinearVelocity()) : V3{};
}
bool JoltWorld::characterGrounded(CharacterId id) const {
    return id >= 1 && id <= m_->chars.size() && m_->chars[id - 1].c &&
           m_->chars[id - 1].c->GetGroundState() == JPH::CharacterVirtual::EGroundState::OnGround;
}
BodyId JoltWorld::characterGround(CharacterId id) const {
    if (id < 1 || id > m_->chars.size() || !m_->chars[id - 1].c) return kNoBody;
    JPH::BodyID g = m_->chars[id - 1].c->GetGroundBodyID();
    return g.IsInvalid() ? kNoBody : g.GetIndexAndSequenceNumber();
}

// ---------------------------------------------------------------- state
std::vector<uint8_t> JoltWorld::saveState() const {
    JPH::StateRecorderImpl rec;
    m_->system.SaveState(rec);
    std::string s = rec.GetData();
    return std::vector<uint8_t>(s.begin(), s.end());
}
bool JoltWorld::restoreState(const std::vector<uint8_t>& data) {
    JPH::StateRecorderImpl rec;
    rec.WriteBytes(data.data(), data.size());
    rec.Rewind();
    return m_->system.RestoreState(rec);
}

} // namespace foundry::physics
