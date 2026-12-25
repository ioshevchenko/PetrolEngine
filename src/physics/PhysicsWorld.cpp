#include "PhysicsWorld.hpp"

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <algorithm>
#include <Jolt/Physics/Body/BodyLockInterface.h>
#include <Jolt/Physics/Body/BodyLockMulti.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Constraints/Constraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Collision/Shape/EmptyShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/GroupFilter.h>
#include <Jolt/Physics/Collision/CollisionGroup.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <limits>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

JPH_SUPPRESS_WARNINGS

namespace physics {

    // --- Layers ------------------------------------------------------------------------------------
    namespace Layers {
        static constexpr JPH::ObjectLayer NON_MOVING = 0;
        static constexpr JPH::ObjectLayer MOVING     = 1;
        static constexpr JPH::ObjectLayer NUM_LAYERS = 2;
    }
    namespace BPLayers {
        static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
        static constexpr JPH::BroadPhaseLayer MOVING(1);
        static constexpr JPH::uint NUM_LAYERS = 2;
    }

    // Shape density and speed limits are derived from the configured length unit in init():
    // Jolt's defaults assume metres, while a centimetre profile needs density scaled by
    // 1 / unitsPerMetre^3 (1000 kg/m^3 -> 0.001 kg/cm^3) and velocity limits scaled by
    // unitsPerMetre (500 m/s -> 50000 cm/s). Gravity hides density mistakes from free fall, but
    // every impulse and force is divided by mass, so leaving Jolt's metre defaults silently freezes
    // pushing, throws and explosions in a centimetre world.

    // Give a dynamic body the speed ceiling this world needs. No-op for static/kinematic bodies,
    // which have no motion properties.
    static void applySpeedLimit(JPH::PhysicsSystem& sys, BodyId id, float maxLinearVelocity) {
        JPH::BodyLockWrite lock(sys.GetBodyLockInterface(), JPH::BodyID(id));
        if (!lock.Succeeded()) return;
        JPH::Body& b = lock.GetBody();
        if (!b.IsDynamic()) return;
        b.GetMotionProperties()->SetMaxLinearVelocity(maxLinearVelocity);
    }

    static JPH::ObjectLayer objLayer(Layer l) {
        return l == Layer::Moving ? Layers::MOVING : Layers::NON_MOVING;
    }

    // Jolt's capsule runs along its local Y axis; orient that axis along the configured world up
    // axis for upright capsule queries.
    static JPH::Quat capsuleUprightRotation(UpAxis axis) {
        switch (axis) {
            case UpAxis::X:
                return JPH::Quat::sRotation(JPH::Vec3::sAxisZ(), -0.5f * JPH::JPH_PI);
            case UpAxis::Y:
                return JPH::Quat::sIdentity();
            case UpAxis::Z:
            default:
                return JPH::Quat::sRotation(JPH::Vec3::sAxisX(), 0.5f * JPH::JPH_PI);
        }
    }

    class BPLayerInterface final : public JPH::BroadPhaseLayerInterface {
    public:
        JPH::uint GetNumBroadPhaseLayers() const override { return BPLayers::NUM_LAYERS; }
        JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer l) const override {
            return l == Layers::MOVING ? BPLayers::MOVING : BPLayers::NON_MOVING;
        }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
        const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer) const override { return "layer"; }
#endif
    };

    class ObjectVsBPFilter final : public JPH::ObjectVsBroadPhaseLayerFilter {
    public:
        bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer bp) const override {
            // Non-moving only needs to collide with moving; moving collides with everything.
            if (layer == Layers::NON_MOVING) return bp == BPLayers::MOVING;
            return true;
        }
    };

    class ObjectPairFilter final : public JPH::ObjectLayerPairFilter {
    public:
        bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
            if (a == Layers::NON_MOVING) return b == Layers::MOVING; // no static-static
            return true;
        }
    };

    static void traceImpl(const char* fmt, ...) {
        va_list list; va_start(list, fmt);
        char buf[1024]; std::vsnprintf(buf, sizeof(buf), fmt, list);
        va_end(list);
        std::printf("[jolt] %s\n", buf);
    }

    // Records contacts for bodies flagged as collision-script and overlap transitions for sensor
    // (isTrigger) bodies. OnContactAdded/Removed fire on Jolt job threads during Update, so the
    // event queues and active-pair state are mutex-guarded; the flag sets are only mutated from
    // the main thread outside step(), so reading them here without a lock is safe.
    class ScriptContactListener final : public JPH::ContactListener {
    public:
        const std::unordered_set<BodyId>* scriptBodies = nullptr;
        std::mutex mutex;
        std::vector<ContactEvent> events;
        std::vector<TriggerEvent> triggerEvents;

        struct SubKey {
            uint32_t body1 = 0, sub1 = 0, body2 = 0, sub2 = 0;
            bool operator==(const SubKey& o) const {
                return body1 == o.body1 && sub1 == o.sub1 &&
                       body2 == o.body2 && sub2 == o.sub2;
            }
        };
        struct SubKeyHash {
            size_t operator()(const SubKey& k) const {
                uint64_t h = (uint64_t(k.body1) << 32) | k.body2;
                h ^= (uint64_t(k.sub1) << 17) ^ (uint64_t(k.sub2) * 0x9E3779B97F4A7C15ull);
                h ^= h >> 33; h *= 0xFF51AFD7ED558CCDull; h ^= h >> 33;
                return static_cast<size_t>(h);
            }
        };
        struct PairKey {
            uint32_t body1 = 0, body2 = 0;
            bool operator==(const PairKey& o) const {
                return body1 == o.body1 && body2 == o.body2;
            }
        };
        struct PairKeyHash {
            size_t operator()(const PairKey& k) const {
                return static_cast<size_t>((uint64_t(k.body1) << 32) | k.body2);
            }
        };
        struct TriggerPairState {
            bool sensor1 = false;
            bool sensor2 = false;
            int subShapeCount = 0;
        };

        std::unordered_map<SubKey, SubKey, SubKeyHash> activeSubPairs;
        std::unordered_map<PairKey, TriggerPairState, PairKeyHash> activeTriggerPairs;

        static SubKey makeSubKey(const JPH::Body& b1, const JPH::Body& b2,
                                 const JPH::ContactManifold& manifold) {
            uint32_t id1 = b1.GetID().GetIndexAndSequenceNumber();
            uint32_t id2 = b2.GetID().GetIndexAndSequenceNumber();
            uint32_t s1 = manifold.mSubShapeID1.GetValue();
            uint32_t s2 = manifold.mSubShapeID2.GetValue();
            if (id1 > id2) {
                std::swap(id1, id2);
                std::swap(s1, s2);
            }
            return {id1, s1, id2, s2};
        }

        void recordTriggerEnter(const JPH::Body& b1, const JPH::Body& b2,
                                const JPH::ContactManifold& manifold) {
            if (!b1.IsSensor() && !b2.IsSensor()) return;
            uint32_t raw1 = b1.GetID().GetIndexAndSequenceNumber();
            uint32_t raw2 = b2.GetID().GetIndexAndSequenceNumber();
            const bool rawSensor1 = b1.IsSensor();
            const bool rawSensor2 = b2.IsSensor();
            const SubKey sub = makeSubKey(b1, b2, manifold);
            const bool sensor1 = raw1 == sub.body1 ? rawSensor1 : rawSensor2;
            const bool sensor2 = raw1 == sub.body1 ? rawSensor2 : rawSensor1;
            if (!activeSubPairs.emplace(sub, sub).second) return;
            const PairKey pk{sub.body1, sub.body2};
            auto& state = activeTriggerPairs[pk];
            if (state.subShapeCount == 0) {
                state.sensor1 = sensor1;
                state.sensor2 = sensor2;
                if (sensor1) triggerEvents.push_back({sub.body1, sub.body2, true});
                if (sensor2) triggerEvents.push_back({sub.body2, sub.body1, true});
            } else {
                state.sensor1 = state.sensor1 || sensor1;
                state.sensor2 = state.sensor2 || sensor2;
            }
            ++state.subShapeCount;
        }

        void recordTriggerExit(const JPH::SubShapeIDPair& pair) {
            uint32_t id1 = pair.GetBody1ID().GetIndexAndSequenceNumber();
            uint32_t id2 = pair.GetBody2ID().GetIndexAndSequenceNumber();
            uint32_t s1 = pair.GetSubShapeID1().GetValue();
            uint32_t s2 = pair.GetSubShapeID2().GetValue();
            if (id1 > id2) {
                std::swap(id1, id2);
                std::swap(s1, s2);
            }
            const SubKey sub{id1, s1, id2, s2};
            if (activeSubPairs.erase(sub) == 0) return;
            const PairKey pk{sub.body1, sub.body2};
            auto it = activeTriggerPairs.find(pk);
            if (it == activeTriggerPairs.end()) return;
            if (--it->second.subShapeCount <= 0) {
                if (it->second.sensor1) triggerEvents.push_back({pk.body1, pk.body2, false});
                if (it->second.sensor2) triggerEvents.push_back({pk.body2, pk.body1, false});
                activeTriggerPairs.erase(it);
            }
        }

        void forgetBody(BodyId id) {
            std::lock_guard<std::mutex> lock(mutex);
            for (auto it = activeSubPairs.begin(); it != activeSubPairs.end();) {
                if (it->first.body1 == id || it->first.body2 == id)
                    it = activeSubPairs.erase(it);
                else
                    ++it;
            }
            for (auto it = activeTriggerPairs.begin(); it != activeTriggerPairs.end();) {
                if (it->first.body1 == id || it->first.body2 == id)
                    it = activeTriggerPairs.erase(it);
                else
                    ++it;
            }
            events.erase(std::remove_if(events.begin(), events.end(), [id](const ContactEvent& e) {
                return e.body == id || e.other == id;
            }), events.end());
            triggerEvents.erase(std::remove_if(triggerEvents.begin(), triggerEvents.end(),
                [id](const TriggerEvent& e) {
                    return e.triggerBody == id || e.otherBody == id;
                }), triggerEvents.end());
        }

        void clearAll() {
            std::lock_guard<std::mutex> lock(mutex);
            activeSubPairs.clear();
            activeTriggerPairs.clear();
            events.clear();
            triggerEvents.clear();
        }

        // Bodies participating in an active sensor pair. Jolt removes contacts when a body goes to
        // sleep; keeping these bodies awake preserves the trigger overlap until they truly leave.
        std::vector<BodyId> triggerParticipantBodies() {
            std::vector<BodyId> out;
            std::lock_guard<std::mutex> lock(mutex);
            out.reserve(activeTriggerPairs.size() * 2);
            for (const auto& [pair, state] : activeTriggerPairs) {
                if (state.sensor1 || state.sensor2) {
                    out.push_back(pair.body1);
                    out.push_back(pair.body2);
                }
            }
            return out;
        }

        void OnContactAdded(const JPH::Body& b1, const JPH::Body& b2,
                            const JPH::ContactManifold& manifold, JPH::ContactSettings&) override {
            const bool sensorContact = b1.IsSensor() || b2.IsSensor();
            if (sensorContact) {
                std::lock_guard<std::mutex> lock(mutex);
                recordTriggerEnter(b1, b2, manifold);
            }
            // Sensor (query-only) bodies are not script impact surfaces.
            if (sensorContact) return;
            if (!scriptBodies || scriptBodies->empty()) return;
            const BodyId id1 = b1.GetID().GetIndexAndSequenceNumber();
            const BodyId id2 = b2.GetID().GetIndexAndSequenceNumber();
            const bool s1 = scriptBodies->count(id1) != 0;
            const bool s2 = scriptBodies->count(id2) != 0;
            if (!s1 && !s2) return;

            const JPH::RVec3 cp = manifold.mRelativeContactPointsOn1.empty()
                                      ? manifold.mBaseOffset
                                      : manifold.GetWorldSpaceContactPointOn1(0);
            const auto vec = [](JPH::Vec3Arg v) {
                return core::math::Vector3(v.GetX(), v.GetY(), v.GetZ());
            };
            const core::math::Vector3 pos(cp.GetX(), cp.GetY(), cp.GetZ());
            const core::math::Vector3 n = vec(manifold.mWorldSpaceNormal);
            const JPH::Vec3 v1 = b1.GetLinearVelocity();
            const JPH::Vec3 v2 = b2.GetLinearVelocity();
            std::lock_guard<std::mutex> lock(mutex);
            if (s1) events.push_back({id1, id2, pos,  n, vec(v1 - v2)});
            if (s2) events.push_back({id2, id1, pos, {-n.x, -n.y, -n.z}, vec(v2 - v1)});
        }

        void OnContactRemoved(const JPH::SubShapeIDPair& pair) override {
            std::lock_guard<std::mutex> lock(mutex);
            recordTriggerExit(pair);
        }
    };

    struct StoredConstraint {
        JPH::Ref<JPH::Constraint> ptr;
        BodyId bodyA = INVALID_BODY;
        BodyId bodyB = INVALID_BODY;
        bool enabled = true;
    };

    // Jolt asks this on job threads while solving contacts. Index 0 is the shared default
    // filter; bodies with an assigned collision_class/group get their own entry.
    class CollisionGroupFilter final : public JPH::GroupFilter {
    public:
        const std::vector<BodyCollisionFilter>* states = nullptr;
        static bool FiltersAllow(const BodyCollisionFilter& a, const BodyCollisionFilter& b) {
            // Per-unit group data describes same-owner self-collision (limb to limb of one
            // character). Every character reuses the same group numbers, so this path is scoped to
            // one owner unit; two different owners still go through the class matrix and can stay
            // non-colliding when their class pair is disabled in settings.
            const bool sameOwner = a.ownerUnit != 0 && a.ownerUnit == b.ownerUnit;
            if (!(sameOwner && a.hasGroups && b.hasGroups)) {
                // Class consent (default class forms the first bit).
                if (((a.ownClasses & b.collidesWithClasses) == 0) ||
                    ((b.ownClasses & a.collidesWithClasses) == 0))
                    return false;
            }
            if (a.hasGroups && b.hasGroups) {
                // Collision-group consent (group 0 = ungrouped/default), only when both bodies
                // carry explicit group data.
                if (((a.ownGroupBit & b.collidesWithGroups) == 0) ||
                    ((b.ownGroupBit & a.collidesWithGroups) == 0))
                    return false;
            }
            return true;
        }
        bool CanCollide(const JPH::CollisionGroup& g1, const JPH::CollisionGroup& g2) const override {
            if (!states) return true;
            const uint32_t i1 = g1.GetGroupID();
            const uint32_t i2 = g2.GetGroupID();
            if (i1 >= states->size() || i2 >= states->size()) return true;
            return FiltersAllow((*states)[i1], (*states)[i2]);
        }
    };

    class BodyActivityListener final : public JPH::BodyActivationListener {
    public:
        std::mutex mutex;
        std::unordered_set<BodyId> watched;
        std::vector<BodyActivityEvent> events;

        void OnBodyActivated(const JPH::BodyID& id, JPH::uint64) override { record(id, true); }
        void OnBodyDeactivated(const JPH::BodyID& id, JPH::uint64) override { record(id, false); }

    private:
        void record(const JPH::BodyID& id, bool awake) {
            std::lock_guard lock(mutex);
            const BodyId body = id.GetIndexAndSequenceNumber();
            if (watched.contains(body)) events.push_back({body, awake});
        }
    };

    struct PhysicsWorld::Impl {
        PhysicsWorldOptions          options;
        float                        unitDensity = 0.001f;
        float                        maxLinearVelocity = 500.f * 100.f;
        float                        angularStiffnessScale = 100.f * 100.f;
        JPH::Quat                    capsuleUpright = JPH::Quat::sIdentity();
        JPH::TempAllocatorImpl*      temp   = nullptr;
        JPH::JobSystemThreadPool*    jobs   = nullptr;
        // Declared before PhysicsSystem so bodies' CollisionGroup filters outlive the system
        // (members are destroyed in opposite declaration order).
        std::vector<BodyCollisionFilter> filterStates;
        JPH::Ref<CollisionGroupFilter> groupFilter;
        JPH::PhysicsSystem           system;
        BPLayerInterface             bpLayers;
        ObjectVsBPFilter             objVsBp;
        ObjectPairFilter             objPair;
        ScriptContactListener        contacts;
        BodyActivityListener         activity;
        std::unordered_map<ConstraintId, StoredConstraint> constraints;
        std::unordered_map<BodyId, uint32_t> bodyFilterIds;
        std::unordered_map<BodyId, float> bodySlopeCosOverrides;
        std::unordered_set<BodyId> bodyMoverDepenetrationDisabled;
        std::unordered_map<BodyId, float> bodyMoverKickVelocities;
        std::unordered_set<BodyId> bodyMoverContactForce;
        std::vector<MoverContactEvent> moverContacts;
        // Immovable, shape-less body used as the world side of one-actor constraints. A null body
        // side means "attached to world"; Jolt's two-body constraints need a real static body, so
        // the null side is resolved here (identity transform makes world-space constraint frames
        // equal to anchor-local frames).
        BodyId worldAnchor = INVALID_BODY;
        ConstraintId nextConstraintId = 1;
    };

    PhysicsWorld& PhysicsWorld::instance() {
        static PhysicsWorld s;
        return s;
    }

    PhysicsWorld::~PhysicsWorld() { shutdown(); }

    void PhysicsWorld::init(const PhysicsWorldOptions& options) {
        if (m_ready) return;
        JPH::RegisterDefaultAllocator();
        JPH::Trace = traceImpl;
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();

        m_impl = new Impl();
        m_impl->options = options;
        if (!(std::isfinite(m_impl->options.unitsPerMetre) && m_impl->options.unitsPerMetre > 0.f))
            m_impl->options.unitsPerMetre = PhysicsWorldOptions{}.unitsPerMetre;
        m_options = m_impl->options;
        {
            const float units = m_impl->options.unitsPerMetre;
            // Water density in kg per cubic simulation unit, plus Jolt's metre-based limits scaled
            // to the configured length unit.
            m_impl->unitDensity = 1000.f / (units * units * units);
            m_impl->maxLinearVelocity = 500.f * units;
            m_impl->angularStiffnessScale = units * units;
            m_impl->capsuleUpright = capsuleUprightRotation(m_impl->options.upAxis);
        }
        m_impl->temp = new JPH::TempAllocatorImpl(16 * 1024 * 1024);
        const JPH::uint workers = std::max(1u, std::thread::hardware_concurrency() - 1u);
        m_impl->jobs = new JPH::JobSystemThreadPool(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers,
                                                    static_cast<int>(workers));

        const JPH::uint maxBodies = 65536, numMutexes = 0, maxPairs = 65536, maxContacts = 16384;
        m_impl->system.Init(maxBodies, numMutexes, maxPairs, maxContacts,
                            m_impl->bpLayers, m_impl->objVsBp, m_impl->objPair);
        // Defaults preserve the Z-up centimetre profile: gravity -981 along Z, 100 units per metre.
        m_impl->system.SetGravity(JPH::Vec3(m_impl->options.gravity.x,
                                            m_impl->options.gravity.y,
                                            m_impl->options.gravity.z));

        // Every LENGTH-dimensioned tolerance in Jolt assumes metres, so scale them by the configured
        // unitsPerMetre (100 for centimetres). Leave dimensionless and time-based settings
        // (iteration counts, mTimeBeforeSleep) alone; velocity thresholds share the length scale.
        {
            JPH::PhysicsSettings ps = m_impl->system.GetPhysicsSettings();
            const float scale = m_impl->options.unitsPerMetre;
            ps.mSpeculativeContactDistance    *= scale;
            ps.mPenetrationSlop               *= scale;
            // mLinearCastThreshold and mLinearCastMaxPenetration are dimensionless fractions of a
            // body's inner radius: they must NOT be scaled by unitsPerMetre.
            ps.mManifoldTolerance             *= scale;
            ps.mMaxPenetrationDistance        *= scale;
            ps.mBodyPairCacheMaxDeltaPositionSq *= scale * scale;   // a squared length
            ps.mContactPointPreserveLambdaMaxDistSq *= scale * scale; // a squared length
            ps.mMinVelocityForRestitution     *= scale;
            ps.mPointVelocitySleepThreshold   *= scale;
            m_impl->system.SetPhysicsSettings(ps);
        }
        // Route contacts of collision-script bodies into a drainable queue.
        m_impl->contacts.scriptBodies = &m_collisionScriptBodies;
        m_impl->system.SetContactListener(&m_impl->contacts);
        m_impl->system.SetBodyActivationListener(&m_impl->activity);
        // Collision filter state: slot 0 is the shared default used by freshly created bodies.
        m_impl->filterStates.push_back(BodyCollisionFilter{});
        m_impl->groupFilter = new CollisionGroupFilter();
        m_impl->groupFilter->states = &m_impl->filterStates;
        // Shape-less static anchor for one-actor constraints (null actor = world).
        {
            JPH::BodyCreationSettings anchor(new JPH::EmptyShape(), JPH::RVec3::sZero(),
                                             JPH::Quat::sIdentity(), JPH::EMotionType::Static,
                                             Layers::NON_MOVING);
            anchor.mCollisionGroup = JPH::CollisionGroup(m_impl->groupFilter.GetPtr(), 0, 0);
            const JPH::BodyID anchorId = m_impl->system.GetBodyInterface().CreateAndAddBody(
                anchor, JPH::EActivation::DontActivate);
            if (!anchorId.IsInvalid())
                m_impl->worldAnchor = anchorId.GetIndexAndSequenceNumber();
        }
        m_ready = true;
    }

    void PhysicsWorld::shutdown() {
        if (!m_ready) return;
        m_triggerBodies.clear();
        m_moverTransparent.clear();
        m_givesStandingVelocity.clear();
        m_takesMoverForce.clear();
        m_collisionScriptBodies.clear();
        m_impl->moverContacts.clear();
        m_impl->bodyMoverKickVelocities.clear();
        m_impl->bodyMoverContactForce.clear();
        m_impl->system.SetBodyActivationListener(nullptr);
        delete m_impl->jobs;
        delete m_impl->temp;
        delete m_impl;
        m_impl = nullptr;
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
        m_ready = false;
    }

    void PhysicsWorld::step(float dt) {
        if (!m_ready || dt <= 0.f) return;
        // Clamp long frames; Jolt wants dt/collisionSteps small enough (< ~1/55 s per step).
        if (dt > 0.1f) dt = 0.1f;
        const int steps = 1 + static_cast<int>(dt / (1.f / 60.f));
        m_impl->system.Update(dt, steps, m_impl->temp, m_impl->jobs);
        if (!m_triggerBodies.empty()) {
            const auto participants = m_impl->contacts.triggerParticipantBodies();
            auto& bi = m_impl->system.GetBodyInterface();
            for (const BodyId id : participants) {
                const JPH::BodyID body(id);
                if (!bi.IsAdded(body)) continue;
                if (bi.GetMotionType(body) == JPH::EMotionType::Static) continue;
                if (!bi.IsActive(body)) bi.ActivateBody(body);
            }
        }
    }

    // --- helpers -----------------------------------------------------------------------------------
    static JPH::RVec3 toR(const core::math::Vector3& v) { return JPH::RVec3(v.x, v.y, v.z); }
    // Defense-in-depth: Jolt asserts/crashes (SetPositionAndRotationInternal, Quat::operator*) on
    // a non-normalized quaternion. Quaternion::normalized() already falls back to identity for a
    // degenerate/NaN input (see its NaN-safe EPSILON guard) — going through it here means Jolt
    // never sees a bad rotation no matter which upstream path produced one.
    static JPH::Quat  toQ(const core::math::Quaternion& q) {
        const core::math::Quaternion n = q.normalized();
        return JPH::Quat(n.x, n.y, n.z, n.w);
    }
    static core::math::Vector3 fromV(JPH::Vec3Arg v) { return core::math::Vector3(v.GetX(), v.GetY(), v.GetZ()); }
    static core::math::Quaternion fromQ(JPH::QuatArg q) {
        return core::math::Quaternion(q.GetX(), q.GetY(), q.GetZ(), q.GetW());
    }
    static JPH::EMotionType toMotion(MotionType m) {
        switch (m) {
            case MotionType::Dynamic:   return JPH::EMotionType::Dynamic;
            case MotionType::Kinematic: return JPH::EMotionType::Kinematic;
            default:                    return JPH::EMotionType::Static;
        }
    }

    void PhysicsWorld::setBodyMotionType(BodyId id, MotionType motion) {
        if (!m_ready || id == INVALID_BODY) return;
        m_impl->system.GetBodyInterface().SetMotionType(
            JPH::BodyID(id), toMotion(motion), JPH::EActivation::Activate);

        // The OBJECT LAYER has to follow the motion type, matching the rule the world loader applies:
        //
        //     layer = (Dynamic || moverTransparent) ? Moving : NonMoving
        //
        // Our pair filter lets NonMoving collide ONLY with Moving (there is no static-vs-static), so
        // a body switched to Dynamic while left on NonMoving collides with nothing at all: it neither
        // rests on the floor nor responds to being pushed. A runtime static->dynamic promotion (for
        // example a body thrown from an initially static state) therefore needs this layer update.
        applySpeedLimit(m_impl->system, id, m_impl->maxLinearVelocity);

        const bool transparent = m_moverTransparent.find(id) != m_moverTransparent.end();
        const bool trigger = m_triggerBodies.find(id) != m_triggerBodies.end();
        const JPH::ObjectLayer want =
            (motion == MotionType::Dynamic || transparent || trigger) ? Layers::MOVING
                                                                      : Layers::NON_MOVING;
        m_impl->system.GetBodyInterface().SetObjectLayer(JPH::BodyID(id), want);
    }

    void PhysicsWorld::setBodyGivesStandingVelocity(BodyId id, bool on) {
        if (id == INVALID_BODY) return;
        if (on) m_givesStandingVelocity.insert(id);
        else    m_givesStandingVelocity.erase(id);
    }

    bool PhysicsWorld::bodyGivesStandingVelocity(BodyId id) const {
        return id != INVALID_BODY
            && m_givesStandingVelocity.find(id) != m_givesStandingVelocity.end();
    }

    void PhysicsWorld::addBodyImpulse(BodyId id, const core::math::Vector3& impulse) {
        if (!m_ready || id == INVALID_BODY) return;
        // A sleeping body ignores an impulse, and a prop sitting untouched on the floor is asleep by
        // the time anyone walks into it — which is exactly when the mover pushes. Wake it first.
        m_impl->system.GetBodyInterface().ActivateBody(JPH::BodyID(id));
        m_impl->system.GetBodyInterface().AddImpulse(JPH::BodyID(id),
                                                     JPH::Vec3(impulse.x, impulse.y, impulse.z));
    }

    void PhysicsWorld::setBodyTakesMoverForce(BodyId id, bool on) {
        if (id == INVALID_BODY) return;
        if (on) m_takesMoverForce.insert(id);
        else    m_takesMoverForce.erase(id);
    }

    bool PhysicsWorld::bodyTakesMoverForce(BodyId id) const {
        return id != INVALID_BODY && m_takesMoverForce.find(id) != m_takesMoverForce.end();
    }

    void PhysicsWorld::setBodyMoverKickVelocity(BodyId id, float velocity) {
        if (!m_ready || !m_impl || id == INVALID_BODY) return;
        if (velocity > 0.f) m_impl->bodyMoverKickVelocities[id] = velocity;
        else                m_impl->bodyMoverKickVelocities.erase(id);
    }

    float PhysicsWorld::bodyMoverKickVelocity(BodyId id) const {
        if (!m_ready || !m_impl || id == INVALID_BODY) return 0.f;
        const auto it = m_impl->bodyMoverKickVelocities.find(id);
        return it == m_impl->bodyMoverKickVelocities.end() ? 0.f : it->second;
    }

    void PhysicsWorld::setBodyMoverContactForce(BodyId id, bool on) {
        if (!m_ready || !m_impl || id == INVALID_BODY) return;
        if (on) m_impl->bodyMoverContactForce.insert(id);
        else    m_impl->bodyMoverContactForce.erase(id);
    }

    bool PhysicsWorld::bodyMoverContactForce(BodyId id) const {
        if (!m_ready || !m_impl || id == INVALID_BODY) return false;
        return m_impl->bodyMoverContactForce.find(id) != m_impl->bodyMoverContactForce.end();
    }

    void PhysicsWorld::recordMoverContact(const MoverContactEvent& event) {
        if (!m_ready || !m_impl) return;
        m_impl->moverContacts.push_back(event);
    }

    std::vector<MoverContactEvent> PhysicsWorld::drainMoverContactEvents() {
        std::vector<MoverContactEvent> out;
        if (!m_ready || !m_impl) return out;
        out.swap(m_impl->moverContacts);
        return out;
    }

    void PhysicsWorld::setBodySlopeCosOverride(BodyId id, bool enabled, float cosThreshold) {
        if (!m_ready || !m_impl || id == INVALID_BODY) return;
        if (enabled) m_impl->bodySlopeCosOverrides[id] = cosThreshold;
        else          m_impl->bodySlopeCosOverrides.erase(id);
    }

    bool PhysicsWorld::getBodySlopeCosOverride(BodyId id, float& outCos) const {
        if (!m_ready || !m_impl || id == INVALID_BODY) return false;
        const auto it = m_impl->bodySlopeCosOverrides.find(id);
        if (it == m_impl->bodySlopeCosOverrides.end()) return false;
        outCos = it->second;
        return true;
    }

    void PhysicsWorld::setBodyMoverDepenetrationEnabled(BodyId id, bool enabled) {
        if (!m_ready || !m_impl || id == INVALID_BODY) return;
        if (enabled) m_impl->bodyMoverDepenetrationDisabled.erase(id);
        else          m_impl->bodyMoverDepenetrationDisabled.insert(id);
    }

    bool PhysicsWorld::bodyMoverDepenetrationEnabled(BodyId id) const {
        if (!m_ready || !m_impl || id == INVALID_BODY) return false;
        return m_impl->bodyMoverDepenetrationDisabled.find(id) ==
               m_impl->bodyMoverDepenetrationDisabled.end();
    }

    void PhysicsWorld::addBodyImpulseAtPoint(BodyId id, const core::math::Vector3& impulse,
                                             const core::math::Vector3& point) {
        if (!m_ready || id == INVALID_BODY) return;
        m_impl->system.GetBodyInterface().ActivateBody(JPH::BodyID(id));
        m_impl->system.GetBodyInterface().AddImpulse(JPH::BodyID(id),
                                                     JPH::Vec3(impulse.x, impulse.y, impulse.z),
                                                     JPH::RVec3(point.x, point.y, point.z));
    }

    void PhysicsWorld::setBodyMass(BodyId id, float massKg) {
        if (!m_ready || id == INVALID_BODY || massKg <= 0.f) return;
        JPH::BodyLockWrite lock(m_impl->system.GetBodyLockInterface(), JPH::BodyID(id));
        if (!lock.Succeeded()) return;
        JPH::Body& b = lock.GetBody();
        if (!b.IsDynamic()) return;
        JPH::MotionProperties* mp = b.GetMotionProperties();
        // Keep the inertia consistent with the new mass: Jolt stores inverse inertia, and scaling it
        // by the mass ratio preserves the shape's distribution while matching the declared total.
        const float oldMass = mp->GetInverseMass() > 0.f ? 1.f / mp->GetInverseMass() : 0.f;
        mp->SetInverseMass(1.f / massKg);
        // Inverse inertia scales INVERSELY with mass: a heavier body is harder to spin, so its
        // inverse inertia must shrink. I had this ratio upside down.
        if (oldMass > 0.f)
            mp->SetInverseInertia(mp->GetInverseInertiaDiagonal() * (oldMass / massKg),
                                  mp->GetInertiaRotation());
    }

    void PhysicsWorld::setBodyMaterial(BodyId id, float friction, float restitution,
                                       float linDamping, float angDamping) {
        if (!m_ready || id == INVALID_BODY) return;
        JPH::BodyLockWrite lock(m_impl->system.GetBodyLockInterface(), JPH::BodyID(id));
        if (!lock.Succeeded()) return;
        JPH::Body& b = lock.GetBody();
        if (friction    >= 0.f) b.SetFriction(friction);
        if (restitution >= 0.f) b.SetRestitution(restitution);
        if (!b.IsDynamic()) return;
        JPH::MotionProperties* mp = b.GetMotionProperties();
        if (linDamping >= 0.f) mp->SetLinearDamping(linDamping);
        if (angDamping >= 0.f) mp->SetAngularDamping(angDamping);
    }

    float PhysicsWorld::getBodyMass(BodyId id) const {
        if (!m_ready || id == INVALID_BODY) return 0.f;
        JPH::BodyLockRead lock(m_impl->system.GetBodyLockInterface(), JPH::BodyID(id));
        if (!lock.Succeeded()) return 0.f;
        const JPH::Body& b = lock.GetBody();
        if (!b.IsDynamic()) return 0.f;
        const float inv = b.GetMotionProperties()->GetInverseMass();
        return inv > 0.f ? 1.f / inv : 0.f;
    }

    MotionType PhysicsWorld::getBodyMotionType(BodyId id) const {
        if (!m_ready || id == INVALID_BODY) return MotionType::Static;
        switch (m_impl->system.GetBodyInterface().GetMotionType(JPH::BodyID(id))) {
            case JPH::EMotionType::Dynamic:   return MotionType::Dynamic;
            case JPH::EMotionType::Kinematic: return MotionType::Kinematic;
            default:                          return MotionType::Static;
        }
    }

    // Shared body-creation setup: trigger/sensor bodies become sensors on the Moving object layer so
    // they generate contacts with dynamic, kinematic and static bodies without physical response.
    void configureBodySettings(JPH::BodyCreationSettings& s, const JPH::Ref<CollisionGroupFilter>& filter,
                               MotionType motion, Layer layer, bool isTrigger) {
        s.mCollisionGroup = JPH::CollisionGroup(filter.GetPtr(), 0, 0);
        s.mAllowDynamicOrKinematic = true;
        if (isTrigger) {
            s.mIsSensor = true;
            s.mObjectLayer = Layers::MOVING;
        }
        if (motion == MotionType::Kinematic || isTrigger)
            s.mCollideKinematicVsNonDynamic = true;
    }

    // Dynamic and kinematic bodies start active so sensors can detect them even before their first
    // move; static bodies stay inactive until moved or explicitly enabled.
    JPH::EActivation activationFor(MotionType motion) {
        return motion == MotionType::Static ? JPH::EActivation::DontActivate
                                            : JPH::EActivation::Activate;
    }

    BodyId PhysicsWorld::createBox(const core::math::Vector3& half, const core::math::Vector3& pos,
                                   const core::math::Quaternion& rot, MotionType motion, Layer layer,
                                   bool isTrigger) {
        if (!m_ready) return INVALID_BODY;
        // Jolt requires positive, non-degenerate half-extents (>= convex radius).
        JPH::Vec3 h(std::max(half.x, 0.01f), std::max(half.y, 0.01f), std::max(half.z, 0.01f));
        JPH::BoxShape* boxShape = new JPH::BoxShape(h);
        boxShape->SetDensity(m_impl->unitDensity);
        JPH::BodyCreationSettings s(boxShape, toR(pos), toQ(rot), toMotion(motion), objLayer(layer));
        // Bodies may be promoted at runtime (static -> dynamic). Jolt only allows that if the body
        // was CREATED with mAllowDynamicOrKinematic — a static body otherwise has no motion
        // properties at all, and SetMotionType on it asserts.
        configureBodySettings(s, m_impl->groupFilter, motion, layer, isTrigger);

        JPH::BodyID id = m_impl->system.GetBodyInterface().CreateAndAddBody(
            s, activationFor(motion));
        if (id.IsInvalid()) return INVALID_BODY;
        const BodyId out = id.GetIndexAndSequenceNumber();
        if (isTrigger) m_triggerBodies.insert(out);
        applySpeedLimit(m_impl->system, out, m_impl->maxLinearVelocity);
        return out;
    }

    BodyId PhysicsWorld::createSphere(float radius, const core::math::Vector3& pos,
                                      const core::math::Quaternion& rot, MotionType motion, Layer layer,
                                      bool isTrigger) {
        if (!m_ready) return INVALID_BODY;
        JPH::SphereShape* sphereShape = new JPH::SphereShape(std::max(radius, 0.01f));
        sphereShape->SetDensity(m_impl->unitDensity);
        JPH::BodyCreationSettings s(sphereShape,
                                    toR(pos), toQ(rot), toMotion(motion), objLayer(layer));
        configureBodySettings(s, m_impl->groupFilter, motion, layer, isTrigger);

        JPH::BodyID id = m_impl->system.GetBodyInterface().CreateAndAddBody(
            s, activationFor(motion));
        if (id.IsInvalid()) return INVALID_BODY;
        const BodyId out = id.GetIndexAndSequenceNumber();
        if (isTrigger) m_triggerBodies.insert(out);
        applySpeedLimit(m_impl->system, out, m_impl->maxLinearVelocity);
        return out;
    }

    BodyId PhysicsWorld::createCapsule(float radius, float halfHeight, const core::math::Vector3& pos,
                                       const core::math::Quaternion& rot, MotionType motion, Layer layer,
                                       bool isTrigger) {
        if (!m_ready) return INVALID_BODY;
        JPH::CapsuleShape* capShape =
            new JPH::CapsuleShape(std::max(halfHeight, 0.01f), std::max(radius, 0.01f));
        capShape->SetDensity(m_impl->unitDensity);
        JPH::BodyCreationSettings s(capShape,
                                    toR(pos), toQ(rot), toMotion(motion), objLayer(layer));
        configureBodySettings(s, m_impl->groupFilter, motion, layer, isTrigger);

        JPH::BodyID id = m_impl->system.GetBodyInterface().CreateAndAddBody(
            s, activationFor(motion));
        if (id.IsInvalid()) return INVALID_BODY;
        const BodyId out = id.GetIndexAndSequenceNumber();
        if (isTrigger) m_triggerBodies.insert(out);
        applySpeedLimit(m_impl->system, out, m_impl->maxLinearVelocity);
        return out;
    }

    BodyId PhysicsWorld::createMeshBody(const float* verts, size_t vertCount,
                                        const uint32_t* indices, size_t indexCount,
                                        const core::math::Vector3& pos, const core::math::Quaternion& rot,
                                        Layer layer, bool isTrigger) {
        if (!m_ready || vertCount < 3 || indexCount < 3) return INVALID_BODY;

        // Diesel collision sections and BSP faces frequently duplicate vertex positions at
        // triangle seams. Jolt's MeshShape builds active-edge topology by vertex INDEX, so
        // unwelded duplicates turn every internal edge into an active boundary edge and make
        // the character capsule snag/bump on flat floors and stairs. Weld by position first.
        struct WeldKey {
            int64_t x, y, z;
            bool operator==(const WeldKey& o) const { return x == o.x && y == o.y && z == o.z; }
        };
        struct WeldHash {
            size_t operator()(const WeldKey& k) const {
                uint64_t h = static_cast<uint64_t>(k.x) * 0x9E3779B97F4A7C15ull;
                h ^= static_cast<uint64_t>(k.y) * 0xBF58476D1CE4E5B9ull + (h << 6) + (h >> 2);
                h ^= static_cast<uint64_t>(k.z) * 0x94D049BB133111EBull + (h << 6) + (h >> 2);
                return static_cast<size_t>(h);
            }
        };
        constexpr float kWeldTolerance = 0.01f; // 0.1 mm in centimetre world units
        constexpr float kWeldToleranceSq = kWeldTolerance * kWeldTolerance;
        auto quantize = [](float v) {
            return static_cast<int64_t>(std::llround(v / kWeldTolerance));
        };
        std::unordered_map<WeldKey, uint32_t, WeldHash> weldMap;
        weldMap.reserve(vertCount);
        std::vector<uint32_t> remap(vertCount, 0);
        JPH::VertexList vlist;
        vlist.reserve(vertCount);
        for (size_t i = 0; i < vertCount; ++i) {
            const float x = verts[i * 3 + 0];
            const float y = verts[i * 3 + 1];
            const float z = verts[i * 3 + 2];
            const WeldKey base{quantize(x), quantize(y), quantize(z)};
            uint32_t found = UINT32_MAX;
            for (int dx = -1; dx <= 1 && found == UINT32_MAX; ++dx)
                for (int dy = -1; dy <= 1 && found == UINT32_MAX; ++dy)
                    for (int dz = -1; dz <= 1 && found == UINT32_MAX; ++dz) {
                        const WeldKey k{base.x + dx, base.y + dy, base.z + dz};
                        const auto it = weldMap.find(k);
                        if (it == weldMap.end()) continue;
                        const JPH::Float3& p = vlist[it->second];
                        const float ddx = p.x - x, ddy = p.y - y, ddz = p.z - z;
                        if (ddx * ddx + ddy * ddy + ddz * ddz <= kWeldToleranceSq)
                            found = it->second;
                    }
            if (found == UINT32_MAX) {
                found = static_cast<uint32_t>(vlist.size());
                vlist.push_back(JPH::Float3(x, y, z));
                weldMap.emplace(base, found);
            }
            remap[i] = found;
        }

        JPH::IndexedTriangleList tris;
        tris.reserve(indexCount / 3);
        for (size_t i = 0; i + 2 < indexCount; i += 3) {
            const uint32_t rawA = indices[i], rawB = indices[i + 1], rawC = indices[i + 2];
            if (rawA >= vertCount || rawB >= vertCount || rawC >= vertCount) continue;
            const JPH::uint32 a = remap[rawA], b = remap[rawB], c = remap[rawC];
            if (a == b || b == c || a == c) continue;                 // skip degenerate
            tris.push_back(JPH::IndexedTriangle(a, b, c, 0));
        }
        if (tris.empty()) return INVALID_BODY;
        JPH::MeshShapeSettings settings(vlist, tris);
        JPH::ShapeSettings::ShapeResult res = settings.Create();
        if (res.HasError()) return INVALID_BODY;
        JPH::BodyCreationSettings s(res.Get(), toR(pos), toQ(rot), JPH::EMotionType::Static,
                                    objLayer(isTrigger ? Layer::Moving : layer));
        configureBodySettings(s, m_impl->groupFilter, MotionType::Static, layer, isTrigger);
        JPH::BodyID id = m_impl->system.GetBodyInterface().CreateAndAddBody(s, JPH::EActivation::DontActivate);
        if (id.IsInvalid()) return INVALID_BODY;
        const BodyId out = id.GetIndexAndSequenceNumber();
        if (isTrigger) m_triggerBodies.insert(out);
        return out;
    }

    BodyId PhysicsWorld::createConvexHullBody(const float* verts, size_t vertCount,
                                              const core::math::Vector3& pos,
                                              const core::math::Quaternion& rot,
                                              MotionType motion, Layer layer, bool isTrigger) {
        if (!m_ready || vertCount < 4) return INVALID_BODY;
        JPH::Array<JPH::Vec3> points;
        points.reserve(static_cast<JPH::uint>(vertCount));
        for (size_t i = 0; i < vertCount; ++i)
            points.push_back(JPH::Vec3(verts[i * 3 + 0], verts[i * 3 + 1], verts[i * 3 + 2]));
        JPH::ConvexHullShapeSettings settings(points);
        JPH::ShapeSettings::ShapeResult res = settings.Create();
        if (res.HasError()) return INVALID_BODY;
        JPH::Shape* shape = res.Get();
        if (auto* convex = static_cast<JPH::ConvexShape*>(shape)) convex->SetDensity(m_impl->unitDensity);
        JPH::BodyCreationSettings s(shape, toR(pos), toQ(rot), toMotion(motion), objLayer(layer));
        configureBodySettings(s, m_impl->groupFilter, motion, layer, isTrigger);
        JPH::BodyID id = m_impl->system.GetBodyInterface().CreateAndAddBody(
            s, activationFor(motion));
        if (id.IsInvalid()) return INVALID_BODY;
        const BodyId out = id.GetIndexAndSequenceNumber();
        if (isTrigger) m_triggerBodies.insert(out);
        applySpeedLimit(m_impl->system, out, m_impl->maxLinearVelocity);
        return out;
    }

    void PhysicsWorld::removeBody(BodyId id) {
        if (!m_ready || id == INVALID_BODY) return;
        // Constraints own references to bodies; drop them before the bodies disappear. Jolt
        // asserts if a constraint still points at a destroyed body.
        for (auto it = m_impl->constraints.begin(); it != m_impl->constraints.end();) {
            if (it->second.bodyA == id || it->second.bodyB == id) {
                if (it->second.ptr) m_impl->system.RemoveConstraint(it->second.ptr);
                it = m_impl->constraints.erase(it);
            } else {
                ++it;
            }
        }
        // Drop any mover-transparency / collision-script flag first: Jolt recycles the index+
        // sequence, and a stale entry would attach to a freshly created body.
        m_moverTransparent.erase(id);
        m_givesStandingVelocity.erase(id);
        m_takesMoverForce.erase(id);
        m_collisionScriptBodies.erase(id);
        m_triggerBodies.erase(id);
        m_impl->bodyFilterIds.erase(id);
        m_impl->bodySlopeCosOverrides.erase(id);
        m_impl->bodyMoverDepenetrationDisabled.erase(id);
        m_impl->bodyMoverKickVelocities.erase(id);
        m_impl->bodyMoverContactForce.erase(id);
        std::erase_if(m_impl->moverContacts,
                      [id](const MoverContactEvent& event) { return event.body == id; });
        // Drop active trigger pairs and queued events involving this body synchronously, before
        // Jolt recycles its index/sequence on a later step.
        m_impl->contacts.forgetBody(id);
        setBodyActivityEventsEnabled(id, false);
        JPH::BodyID b(id);
        auto& bi = m_impl->system.GetBodyInterface();
        // Disabled bodies were already removed from the broadphase by setBodyEnabled(false);
        // calling RemoveBody again makes BroadcastPhaseQuadTree::RemoveBodies read a freed node
        // (JPH::FixedSizeFreeList::GetStorage crash). Only remove when currently added.
        if (bi.IsAdded(b)) bi.RemoveBody(b);
        bi.DestroyBody(b);
    }

    void PhysicsWorld::setBodyEnabled(BodyId id, bool enabled) {
        if (!m_ready || id == INVALID_BODY) return;
        JPH::BodyID b(id);
        auto& bi = m_impl->system.GetBodyInterface();
        if (enabled) {
            if (!bi.IsAdded(b)) {
                // Activate: a dynamic body added with DontActivate stays asleep forever and
                // ignores gravity until something wakes it. Ragdoll parts are created disabled
                // and enabled in switch_to_ragdoll — they have to start simulating immediately.
                bi.AddBody(b, JPH::EActivation::Activate);
            } else {
                bi.ActivateBody(b);
            }
        } else {
            if (bi.IsAdded(b)) {
                bi.RemoveBody(b);
                // Removing a body from simulation is distinct from it falling asleep.
                auto& activity = m_impl->activity;
                std::lock_guard lock(activity.mutex);
                std::erase_if(activity.events, [id](const auto& event) { return event.body == id; });
            }
        }
    }

    void PhysicsWorld::setBodyCollisionResponse(BodyId id, bool enabled) {
        if (!m_ready || id == INVALID_BODY) return;
        // Sensors keep their shapes in the broadphase for explicit scene queries,
        // but the solver does not generate impulses against them.
        m_impl->system.GetBodyInterface().SetIsSensor(JPH::BodyID(id), !enabled);
    }

    // --- Joints -----------------------------------------------------------------------------------
    namespace {
        constexpr float kPi = 3.14159265358979323846f;
        float clampAngle(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }
        JPH::Vec3 axisVec(const core::math::Vector3& v) {
            const float len = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
            if (len <= 1e-6f) return JPH::Vec3(0.f, 1.f, 0.f);
            return JPH::Vec3(v.x / len, v.y / len, v.z / len);
        }
        // Resolve a null body reference (= world) to the anchor body. A valid body on both sides
        // must be distinct; INVALID on both sides is world-world and must be rejected.
        bool resolveBodyPair(BodyId anchor, BodyId a, BodyId b,
                             JPH::BodyID& outA, JPH::BodyID& outB) {
            if (anchor == INVALID_BODY) return false;
            if (a == INVALID_BODY && b == INVALID_BODY) return false;
            const BodyId ra = a == INVALID_BODY ? anchor : a;
            const BodyId rb = b == INVALID_BODY ? anchor : b;
            if (ra == rb) return false;
            outA = JPH::BodyID(ra);
            outB = JPH::BodyID(rb);
            return true;
        }
    }

    ConstraintId PhysicsWorld::createSwingTwistConstraint(
            BodyId a, BodyId b, const core::math::Vector3& pivot,
            const core::math::Vector3& twistAxis, const core::math::Vector3& planeAxis,
            float normalHalfConeAngleRad, float planeHalfConeAngleRad,
            float twistMinRad, float twistMaxRad) {
        if (!m_ready) return INVALID_CONSTRAINT;
        JPH::BodyID idFirst, idSecond;
        if (!resolveBodyPair(m_impl->worldAnchor, a, b, idFirst, idSecond)) return INVALID_CONSTRAINT;
        const JPH::BodyID ids[2] = { idFirst, idSecond };
        JPH::BodyLockMultiWrite bodies(m_impl->system.GetBodyLockInterface(), ids, 2);
        JPH::Body* ba = bodies.GetBody(0);
        JPH::Body* bb = bodies.GetBody(1);
        if (!ba || !bb) return INVALID_CONSTRAINT;

        JPH::SwingTwistConstraintSettings s;
        s.mSpace = JPH::EConstraintSpace::WorldSpace;
        s.mPosition1 = s.mPosition2 = toR(pivot);
        const JPH::Vec3 twist = axisVec(twistAxis);
        JPH::Vec3 plane = axisVec(planeAxis);
        // Make the plane axis orthogonal to the twist axis; Jolt expects that.
        plane = plane - twist * plane.Dot(twist);
        if (plane.LengthSq() < 1e-6f) plane = twist.GetNormalizedPerpendicular();
        plane = plane.Normalized();
        s.mTwistAxis1 = s.mTwistAxis2 = twist;
        s.mPlaneAxis1 = s.mPlaneAxis2 = plane;
        s.mSwingType = JPH::ESwingType::Cone;
        s.mNormalHalfConeAngle = clampAngle(normalHalfConeAngleRad, 0.f, kPi);
        s.mPlaneHalfConeAngle = clampAngle(planeHalfConeAngleRad, 0.f, kPi);
        s.mTwistMinAngle = clampAngle(twistMinRad, -kPi, 0.f);
        s.mTwistMaxAngle = clampAngle(twistMaxRad, 0.f, kPi);

        JPH::Ref<JPH::Constraint> c = s.Create(*ba, *bb);
        if (!c) return INVALID_CONSTRAINT;
        m_impl->system.AddConstraint(c);
        const ConstraintId cid = m_impl->nextConstraintId++;
        m_impl->constraints.emplace(cid, StoredConstraint{c, idFirst.GetIndexAndSequenceNumber(),
                                                         idSecond.GetIndexAndSequenceNumber(), true});
        return cid;
    }

    ConstraintId PhysicsWorld::createHingeConstraint(
            BodyId a, BodyId b, const core::math::Vector3& pivot,
            const core::math::Vector3& hingeAxis, const core::math::Vector3& normalAxis,
            float limitsMinRad, float limitsMaxRad,
            float limitSpring, float limitDamping) {
        if (!m_ready) return INVALID_CONSTRAINT;
        JPH::BodyID idFirst, idSecond;
        if (!resolveBodyPair(m_impl->worldAnchor, a, b, idFirst, idSecond)) return INVALID_CONSTRAINT;
        const JPH::BodyID ids[2] = { idFirst, idSecond };
        JPH::BodyLockMultiWrite bodies(m_impl->system.GetBodyLockInterface(), ids, 2);
        JPH::Body* ba = bodies.GetBody(0);
        JPH::Body* bb = bodies.GetBody(1);
        if (!ba || !bb) return INVALID_CONSTRAINT;

        JPH::HingeConstraintSettings s;
        s.mSpace = JPH::EConstraintSpace::WorldSpace;
        s.mPoint1 = s.mPoint2 = toR(pivot);
        const JPH::Vec3 hinge = axisVec(hingeAxis);
        JPH::Vec3 normal = axisVec(normalAxis);
        normal = normal - hinge * normal.Dot(hinge);
        if (normal.LengthSq() < 1e-6f) normal = hinge.GetNormalizedPerpendicular();
        normal = normal.Normalized();
        s.mHingeAxis1 = s.mHingeAxis2 = hinge;
        s.mNormalAxis1 = s.mNormalAxis2 = normal;
        s.mLimitsMin = clampAngle(limitsMinRad, -kPi, 0.f);
        s.mLimitsMax = clampAngle(limitsMaxRad, 0.f, kPi);
        // A limit with spring > 0 is soft; stiffness/damping are supplied in SI torque units.
        // Jolt works in simulation units, so torque stiffness scales with unitsPerMetre^2
        // (100^2 = 10000 for centimetres: 1 N*m/rad = 10000 kg*cm^2/(s^2*rad)).
        if (limitSpring > 0.f) {
            const float stiffnessScale = m_impl->angularStiffnessScale;
            s.mLimitsSpringSettings = JPH::SpringSettings(
                JPH::ESpringMode::StiffnessAndDamping,
                limitSpring * stiffnessScale,
                std::max(0.f, limitDamping) * stiffnessScale);
        }

        JPH::Ref<JPH::Constraint> c = s.Create(*ba, *bb);
        if (!c) return INVALID_CONSTRAINT;
        m_impl->system.AddConstraint(c);
        const ConstraintId cid = m_impl->nextConstraintId++;
        m_impl->constraints.emplace(cid, StoredConstraint{c, idFirst.GetIndexAndSequenceNumber(),
                                                         idSecond.GetIndexAndSequenceNumber(), true});
        return cid;
    }

    ConstraintId PhysicsWorld::createPointConstraint(BodyId a, BodyId b,
                                                     const core::math::Vector3& pivot) {
        if (!m_ready) return INVALID_CONSTRAINT;
        JPH::BodyID idFirst, idSecond;
        if (!resolveBodyPair(m_impl->worldAnchor, a, b, idFirst, idSecond)) return INVALID_CONSTRAINT;
        const JPH::BodyID ids[2] = { idFirst, idSecond };
        JPH::BodyLockMultiWrite bodies(m_impl->system.GetBodyLockInterface(), ids, 2);
        JPH::Body* ba = bodies.GetBody(0);
        JPH::Body* bb = bodies.GetBody(1);
        if (!ba || !bb) return INVALID_CONSTRAINT;

        JPH::PointConstraintSettings s;
        s.mSpace = JPH::EConstraintSpace::WorldSpace;
        s.mPoint1 = s.mPoint2 = toR(pivot);
        JPH::Ref<JPH::Constraint> c = s.Create(*ba, *bb);
        if (!c) return INVALID_CONSTRAINT;
        m_impl->system.AddConstraint(c);
        const ConstraintId cid = m_impl->nextConstraintId++;
        m_impl->constraints.emplace(cid, StoredConstraint{c, idFirst.GetIndexAndSequenceNumber(),
                                                         idSecond.GetIndexAndSequenceNumber(), true});
        return cid;
    }

    ConstraintId PhysicsWorld::createFixedConstraint(BodyId a, BodyId b,
                                                     const core::math::Vector3& pivot) {
        if (!m_ready) return INVALID_CONSTRAINT;
        JPH::BodyID idFirst, idSecond;
        if (!resolveBodyPair(m_impl->worldAnchor, a, b, idFirst, idSecond)) return INVALID_CONSTRAINT;
        const JPH::BodyID ids[2] = { idFirst, idSecond };
        JPH::BodyLockMultiWrite bodies(m_impl->system.GetBodyLockInterface(), ids, 2);
        JPH::Body* ba = bodies.GetBody(0);
        JPH::Body* bb = bodies.GetBody(1);
        if (!ba || !bb) return INVALID_CONSTRAINT;

        JPH::FixedConstraintSettings s;
        s.mSpace = JPH::EConstraintSpace::WorldSpace;
        // Same world frame for both sides: each body's local frame is derived from its current
        // transform, so the fixed joint preserves the current relative pose at the pivot frame.
        s.mPoint1 = s.mPoint2 = toR(pivot);
        s.mAxisX1 = s.mAxisX2 = JPH::Vec3::sAxisX();
        s.mAxisY1 = s.mAxisY2 = JPH::Vec3::sAxisY();
        JPH::Ref<JPH::Constraint> c = s.Create(*ba, *bb);
        if (!c) return INVALID_CONSTRAINT;
        m_impl->system.AddConstraint(c);
        const ConstraintId cid = m_impl->nextConstraintId++;
        m_impl->constraints.emplace(cid, StoredConstraint{c, idFirst.GetIndexAndSequenceNumber(),
                                                         idSecond.GetIndexAndSequenceNumber(), true});
        return cid;
    }

    void PhysicsWorld::setConstraintEnabled(ConstraintId id, bool enabled) {
        if (!m_ready || id == INVALID_CONSTRAINT) return;
        const auto it = m_impl->constraints.find(id);
        if (it == m_impl->constraints.end() || !it->second.ptr) return;
        it->second.ptr->SetEnabled(enabled);
        it->second.enabled = enabled;
        if (enabled) {
            auto& bi = m_impl->system.GetBodyInterface();
            const auto activateDynamic = [&bi](BodyId id) {
                if (id == INVALID_BODY) return;
                const JPH::BodyID b(id);
                if (bi.IsAdded(b) && bi.GetMotionType(b) == JPH::EMotionType::Dynamic)
                    bi.ActivateBody(b);
            };
            activateDynamic(it->second.bodyA);
            activateDynamic(it->second.bodyB);
        }
    }

    void PhysicsWorld::removeConstraint(ConstraintId id) {
        if (!m_ready || id == INVALID_CONSTRAINT) return;
        const auto it = m_impl->constraints.find(id);
        if (it == m_impl->constraints.end()) return;
        if (it->second.ptr) m_impl->system.RemoveConstraint(it->second.ptr);
        m_impl->constraints.erase(it);
    }

    void PhysicsWorld::setBodyCollisionFilter(BodyId id, const BodyCollisionFilter& filter) {
        if (!m_ready || id == INVALID_BODY) return;
        const JPH::BodyID bodyId(id);
        auto& bi = m_impl->system.GetBodyInterface();
        if (!bi.IsAdded(bodyId)) {
            // A disabled body is still in the body manager; update its group so re-enabling it
            // picks up the filter too.
        }
        const uint32_t index = static_cast<uint32_t>(m_impl->filterStates.size());
        m_impl->filterStates.push_back(filter);
        m_impl->bodyFilterIds[id] = index;
        bi.SetCollisionGroup(bodyId, JPH::CollisionGroup(m_impl->groupFilter.GetPtr(), index, 0));
    }

    bool PhysicsWorld::collisionFiltersAllow(BodyId a, BodyId b) const {
        if (!m_ready || a == INVALID_BODY || b == INVALID_BODY) return false;
        if (a == b) return false;
        auto filterAt = [&](BodyId id) -> const BodyCollisionFilter& {
            const auto it = m_impl->bodyFilterIds.find(id);
            const uint32_t index = it == m_impl->bodyFilterIds.end() ? 0u : it->second;
            return m_impl->filterStates[index];
        };
        return CollisionGroupFilter::FiltersAllow(filterAt(a), filterAt(b));
    }

    void PhysicsWorld::setBodyTransform(BodyId id, const core::math::Vector3& pos,
                                        const core::math::Quaternion& rot) {
        if (!m_ready || id == INVALID_BODY) return;
        // Teleport: disabled/inactive bodies and fixed-pose sync. Active keyframed bodies use
        // moveBodyKinematic so they carry real velocity.
        m_impl->system.GetBodyInterface().SetPositionAndRotation(
            JPH::BodyID(id), toR(pos), toQ(rot), JPH::EActivation::DontActivate);
    }

    void PhysicsWorld::moveBodyKinematic(BodyId id, const core::math::Vector3& pos,
                                         const core::math::Quaternion& rot, float dt) {
        if (!m_ready || id == INVALID_BODY) return;
        auto& bi = m_impl->system.GetBodyInterface();
        const JPH::BodyID body(id);
        if (!(dt > 0.f) || !bi.IsAdded(body)) {
            setBodyTransform(id, pos, rot);
            return;
        }
        // Jolt MoveKinematic computes the kinematic linear/angular velocity from target minus
        // current pose over dt.
        bi.MoveKinematic(body, toR(pos), toQ(rot), dt);
    }

    void PhysicsWorld::getBodyTransform(BodyId id, core::math::Vector3& pos,
                                        core::math::Quaternion& rot) const {
        if (!m_ready || id == INVALID_BODY) return;
        JPH::RVec3 p; JPH::Quat q;
        m_impl->system.GetBodyInterface().GetPositionAndRotation(JPH::BodyID(id), p, q);
        pos = core::math::Vector3(p.GetX(), p.GetY(), p.GetZ());
        rot = fromQ(q);
    }

    void PhysicsWorld::getBodyWorldBounds(BodyId id, core::math::Vector3& outMin,
                                          core::math::Vector3& outMax) const {
        if (!m_ready || id == INVALID_BODY) return;
        JPH::BodyLockRead lock(m_impl->system.GetBodyLockInterface(), JPH::BodyID(id));
        if (!lock.Succeeded()) return;
        const JPH::AABox b = lock.GetBody().GetWorldSpaceBounds();
        outMin = core::math::Vector3(b.mMin.GetX(), b.mMin.GetY(), b.mMin.GetZ());
        outMax = core::math::Vector3(b.mMax.GetX(), b.mMax.GetY(), b.mMax.GetZ());
    }

    bool PhysicsWorld::isBodyActive(BodyId id) const {
        if (!m_ready || id == INVALID_BODY) return false;
        return m_impl->system.GetBodyInterface().IsAdded(JPH::BodyID(id));
    }

    bool PhysicsWorld::isTriggerBody(BodyId id) const {
        return id != INVALID_BODY && m_triggerBodies.find(id) != m_triggerBodies.end();
    }

    // --- Internal Jolt access for CharacterController (keeps Jolt out of PhysicsWorld.hpp) ---------
    void* PhysicsWorldJoltAccess::system(PhysicsWorld& world) {
        return world.m_ready && world.m_impl ? static_cast<void*>(&world.m_impl->system) : nullptr;
    }

    void* PhysicsWorldJoltAccess::tempAllocator(PhysicsWorld& world) {
        return world.m_ready && world.m_impl ? static_cast<void*>(world.m_impl->temp) : nullptr;
    }

    bool PhysicsWorld::isBodyAwake(BodyId id) const {
        if (!m_ready || id == INVALID_BODY) return false;
        JPH::BodyLockRead lock(m_impl->system.GetBodyLockInterface(), JPH::BodyID(id));
        if (!lock.Succeeded()) return false;
        const auto& body = lock.GetBody();
        return body.IsInBroadPhase() && (body.IsStatic() || body.IsActive());
    }

    void PhysicsWorld::setBodyActivityEventsEnabled(BodyId id, bool enabled) {
        if (!m_ready || id == INVALID_BODY) return;
        auto& activity = m_impl->activity;
        std::lock_guard lock(activity.mutex);
        if (enabled) {
            activity.watched.insert(id);
        } else {
            activity.watched.erase(id);
            std::erase_if(activity.events, [id](const auto& event) { return event.body == id; });
        }
    }

    std::vector<BodyActivityEvent> PhysicsWorld::drainBodyActivityEvents() {
        if (!m_ready) return {};
        auto& activity = m_impl->activity;
        std::lock_guard lock(activity.mutex);
        std::vector<BodyActivityEvent> events;
        events.swap(activity.events);
        return events;
    }

    void PhysicsWorld::clearBodyActivityEvents() {
        if (!m_ready) return;
        auto& activity = m_impl->activity;
        std::lock_guard lock(activity.mutex);
        activity.watched.clear();
        activity.events.clear();
    }

    core::math::Vector3 PhysicsWorld::getBodyLinearVelocity(BodyId id) const {
        if (!m_ready || id == INVALID_BODY) return {0.f, 0.f, 0.f};
        JPH::Vec3 v = m_impl->system.GetBodyInterface().GetLinearVelocity(JPH::BodyID(id));
        return fromV(v);
    }

    core::math::Vector3 PhysicsWorld::getBodyAngularVelocity(BodyId id) const {
        if (!m_ready || id == INVALID_BODY) return {0.f, 0.f, 0.f};
        JPH::Vec3 v = m_impl->system.GetBodyInterface().GetAngularVelocity(JPH::BodyID(id));
        return fromV(v);
    }

    void PhysicsWorld::setBodyVelocity(BodyId id, const core::math::Vector3& lin,
                                       const core::math::Vector3& ang) {
        setBodyLinearVelocity(id, lin);
        setBodyAngularVelocity(id, ang);
    }

    void PhysicsWorld::setBodyLinearVelocity(BodyId id, const core::math::Vector3& lin) {
        if (!m_ready || id == INVALID_BODY) return;
        m_impl->system.GetBodyInterface().SetLinearVelocity(
            JPH::BodyID(id), JPH::Vec3(lin.x, lin.y, lin.z));
    }

    void PhysicsWorld::setBodyAngularVelocity(BodyId id, const core::math::Vector3& ang) {
        if (!m_ready || id == INVALID_BODY) return;
        m_impl->system.GetBodyInterface().SetAngularVelocity(
            JPH::BodyID(id), JPH::Vec3(ang.x, ang.y, ang.z));
    }

    void PhysicsWorld::addBodyLinearVelocityDelta(BodyId id, const core::math::Vector3& delta) {
        if (!m_ready || id == INVALID_BODY) return;
        auto& bi = m_impl->system.GetBodyInterface();
        const JPH::BodyID b(id);
        if (!bi.IsAdded(b) || bi.GetMotionType(b) != JPH::EMotionType::Dynamic) return;
        bi.AddLinearVelocity(b, JPH::Vec3(delta.x, delta.y, delta.z));
        bi.ActivateBody(b);
    }

    void PhysicsWorld::addBodyAngularVelocityDelta(BodyId id, const core::math::Vector3& delta) {
        if (!m_ready || id == INVALID_BODY) return;
        auto& bi = m_impl->system.GetBodyInterface();
        const JPH::BodyID b(id);
        if (!bi.IsAdded(b) || bi.GetMotionType(b) != JPH::EMotionType::Dynamic) return;
        const JPH::Vec3 w = bi.GetAngularVelocity(b);
        bi.SetAngularVelocity(b, w + JPH::Vec3(delta.x, delta.y, delta.z));
        bi.ActivateBody(b);
    }

    void PhysicsWorld::setBodyMoverCollision(BodyId id, bool collides) {
        if (id == INVALID_BODY) return;
        if (collides) m_moverTransparent.erase(id);
        else          m_moverTransparent.insert(id);
    }

    bool PhysicsWorld::bodyCollidesWithMover(BodyId id) const {
        return id == INVALID_BODY || m_moverTransparent.find(id) == m_moverTransparent.end();
    }

    void PhysicsWorld::setBodyCollisionScript(BodyId id, bool active) {
        if (id == INVALID_BODY) return;
        if (active) m_collisionScriptBodies.insert(id);
        else        m_collisionScriptBodies.erase(id);
    }

    std::vector<ContactEvent> PhysicsWorld::drainContactEvents() {
        std::vector<ContactEvent> out;
        if (!m_ready) return out;
        std::lock_guard<std::mutex> lock(m_impl->contacts.mutex);
        out.swap(m_impl->contacts.events);
        return out;
    }

    std::vector<TriggerEvent> PhysicsWorld::drainTriggerEvents() {
        std::vector<TriggerEvent> out;
        if (!m_ready) return out;
        std::lock_guard<std::mutex> lock(m_impl->contacts.mutex);
        out.swap(m_impl->contacts.triggerEvents);
        return out;
    }

    // Restricts a query to object layers whose bit is set in the mask (bit i = ObjectLayer i). The
    // character mover passes bit 0 only (NON_MOVING = static level geometry), so it never ray-hits
    // character bodies that live on MOVING.
    class MaskObjectLayerFilter final : public JPH::ObjectLayerFilter {
    public:
        explicit MaskObjectLayerFilter(uint32_t m) : mask(m) {}
        bool ShouldCollide(JPH::ObjectLayer layer) const override { return (mask & (1u << layer)) != 0u; }
        uint32_t mask;
    };

    // Default query filter: trigger bodies (isTrigger) generate overlap events without blocking
    // rays, character sweeps or physical depenetration. Distinct from setBodyQueryOnly() bodies,
    // which are also Jolt sensors (so dynamic bags pass through) yet must still block queries.
    class NonTriggerBodyFilter final : public JPH::BodyFilter {
    public:
        explicit NonTriggerBodyFilter(const std::unordered_set<BodyId>& triggers)
            : m_triggers(triggers) {}
        bool ShouldCollide(const JPH::BodyID& id) const override {
            return m_triggers.empty() || !m_triggers.count(id.GetIndexAndSequenceNumber());
        }
    private:
        const std::unordered_set<BodyId>& m_triggers;
    };

    // Per-body reject list for the mover queries: a body is skipped if it is a trigger,
    // globally mover-transparent or in this mover's personal ignore set.
    class MoverBodyFilter final : public JPH::BodyFilter {
    public:
        MoverBodyFilter(const std::unordered_set<BodyId>& transparent,
                        const std::unordered_set<BodyId>& triggers,
                        const std::vector<BodyId>* ignore)
            : m_transparent(transparent), m_triggers(triggers), m_ignore(ignore) {}
        bool ShouldCollide(const JPH::BodyID& id) const override {
            const BodyId b = id.GetIndexAndSequenceNumber();
            if (!m_triggers.empty() && m_triggers.count(b)) return false;
            if (!m_transparent.empty() && m_transparent.count(b)) return false;
            if (m_ignore)
                for (const BodyId i : *m_ignore) if (i == b) return false;
            return true;
        }
    private:
        const std::unordered_set<BodyId>& m_transparent;
        const std::unordered_set<BodyId>& m_triggers;
        const std::vector<BodyId>*        m_ignore;
    };

    std::vector<RaycastHit> PhysicsWorld::raycastAll(const core::math::Vector3& from,
                                                     const core::math::Vector3& to,
                                                     uint32_t layerMask,
                                                     const std::vector<BodyId>* moverIgnore) const {
        std::vector<RaycastHit> out;
        if (!m_ready) return out;
        const JPH::RVec3 f = toR(from);
        const JPH::Vec3  dir(to.x - from.x, to.y - from.y, to.z - from.z);
        const JPH::RRayCast ray{ f, dir };

        // Every intersection along the ray, not just the closest: callers may filter the list in
        // order to decide what stops them.
        JPH::RayCastSettings settings;
        settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
        JPH::AllHitCollisionCollector<JPH::CastRayCollector> collector;
        const MaskObjectLayerFilter objFilter(layerMask);
        const NonTriggerBodyFilter nonTriggerFilter(m_triggerBodies);
        const MoverBodyFilter bodyFilter(m_moverTransparent, m_triggerBodies, moverIgnore);
        // A mover query installs the mover body filter; a plain query (bullets/traces) skips
        // only trigger sensors so a mover-transparent railing still stops a bullet.
        if (moverIgnore)
            m_impl->system.GetNarrowPhaseQuery().CastRay(ray, settings, collector, {}, objFilter, bodyFilter);
        else if (layerMask == 0xFFFFFFFFu)
            m_impl->system.GetNarrowPhaseQuery().CastRay(ray, settings, collector, {}, {}, nonTriggerFilter);
        else
            m_impl->system.GetNarrowPhaseQuery().CastRay(ray, settings, collector, {}, objFilter, nonTriggerFilter);

        // Near to far — the traversal order callers assume when they break on the first blocker.
        collector.Sort();
        out.reserve(collector.mHits.size());
        for (const auto& h : collector.mHits) {
            RaycastHit rh;
            rh.hit = true;
            rh.fraction = h.mFraction;
            const JPH::RVec3 hp = ray.GetPointOnRay(h.mFraction);
            rh.point = core::math::Vector3(hp.GetX(), hp.GetY(), hp.GetZ());
            rh.body = h.mBodyID.GetIndexAndSequenceNumber();
            JPH::BodyLockRead lock(m_impl->system.GetBodyLockInterface(), h.mBodyID);
            if (lock.Succeeded()) {
                const JPH::Vec3 n = lock.GetBody().GetWorldSpaceSurfaceNormal(h.mSubShapeID2, hp);
                rh.normal = core::math::Vector3(n.GetX(), n.GetY(), n.GetZ());
            }
            out.push_back(rh);
        }
        return out;
    }

    std::vector<RaycastHit> PhysicsWorld::sphereCastAll(const core::math::Vector3& from,
                                                        const core::math::Vector3& to, float radius,
                                                        uint32_t layerMask,
                                                        const std::vector<BodyId>* moverIgnore) const {
        // A zero/negative radius IS the line. The script binding's sphere-cast radius defaults to 0
        // when the caller omits the parameter, with no separate "this is a sphere cast" flag — so
        // degenerating here rather than rejecting keeps ordinary raycasts working through one path.
        if (radius <= 0.f) return raycastAll(from, to, layerMask, moverIgnore);

        std::vector<RaycastHit> out;
        if (!m_ready) return out;

        const JPH::SphereShape shape(radius);
        const JPH::Vec3 dir(to.x - from.x, to.y - from.y, to.z - from.z);
        const JPH::RMat44 start = JPH::RMat44::sTranslation(toR(from));
        const JPH::RShapeCast cast(&shape, JPH::Vec3::sReplicate(1.0f), start, dir);

        JPH::ShapeCastSettings settings;
        // Collide with BACK faces, for the same reason sphereCast/capsuleCast do: our collision
        // meshes come from render geometry whose winding is deliberately inverted (ShaderManager
        // sets FrontCounterClockwise), so a wall's triangles read as back-facing from outside.
        // Without this the sweep sails through every mesh collider while plain rays — which the
        // no-settings CastRay overload tests double-sided — still report the very same bodies.
        settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
        // Every contact along the sweep, not just the nearest: the script binding filters hits AFTER
        // the cast (no owning unit, ignored unit, outside the slot mask, mover-transparent on a
        // "mover" ray) and returns the first survivor. A closest-hit sweep would hand it a single
        // contact that its own filter may reject, and the ground check would read "no ground"
        // again — the very failure the sphere cast exists to prevent.
        JPH::AllHitCollisionCollector<JPH::CastShapeCollector> collector;
        const MaskObjectLayerFilter objFilter(layerMask);
        const NonTriggerBodyFilter nonTriggerFilter(m_triggerBodies);
        const MoverBodyFilter bodyFilter(m_moverTransparent, m_triggerBodies, moverIgnore);
        // Same three-way dispatch as raycastAll: a mover query installs the mover body filter; a plain
        // query skips only trigger bodies so a mover-transparent railing still stops a bullet.
        if (moverIgnore)
            m_impl->system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(),
                                                           collector, {}, objFilter, bodyFilter);
        else if (layerMask == 0xFFFFFFFFu)
            m_impl->system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(),
                                                           collector, {}, {}, nonTriggerFilter);
        else
            m_impl->system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(),
                                                           collector, {}, objFilter, nonTriggerFilter);

        // Near to far — the traversal order callers assume when they break on the first blocker.
        collector.Sort();
        out.reserve(collector.mHits.size());
        for (const auto& h : collector.mHits) {
            RaycastHit rh;
            rh.hit = true;
            rh.fraction = h.mFraction;
            // For a swept shape the reported point is the contact ON THE HIT BODY (mContactPointOn2),
            // i.e. the surface the caller wants, NOT the sphere centre at the moment of contact —
            // those are a radius apart, and the ground check's hit.position feeds effects placement.
            const JPH::RVec3 cp = h.mContactPointOn2;
            rh.point = core::math::Vector3(cp.GetX(), cp.GetY(), cp.GetZ());
            // Jolt reports the axis along which the shapes penetrate; the surface normal is its
            // opposite. mPenetrationAxis is NOT normalized — Jolt documents its magnitude as
            // meaningless — so the normalization here is load-bearing, not cosmetic: every caller
            // compares normal.z against a walkability cosine.
            //
            // Unlike the ray path we do NOT ask the body for its triangle normal at the point.
            // Not because an edge contact lacks a face: mActiveEdgeMode defaults to
            // CollideOnlyWithActive, and ActiveEdges::FixNormal snaps an inactive-edge contact back
            // to the triangle's own face normal, so the seam case this exists for is well defined.
            // The reason is that FixNormal feeds that face normal as `back_facing ? tri_n : -tri_n`,
            // which makes the result winding-INDEPENDENT — a floor answers +Z whether or not its
            // triangles are wound inside out, and ours are (see mBackFaceModeTriangles above).
            // GetWorldSpaceSurfaceNormal has no such correction and returns the raw triangle normal,
            // which on our inverted meshes points into the solid. That is why the swept path and the
            // ray path disagree in sign on mesh geometry; this one is the correct half.
            // (tests/spherecast_test.cpp: sphere +1.0000 vs ray -1.0000 on the same floor triangle.)
            const JPH::Vec3 n = -h.mPenetrationAxis.NormalizedOr(JPH::Vec3::sAxisZ());
            rh.normal = core::math::Vector3(n.GetX(), n.GetY(), n.GetZ());
            rh.body = h.mBodyID2.GetIndexAndSequenceNumber();
            out.push_back(rh);
        }
        return out;
    }

    RaycastHit PhysicsWorld::sphereCast(const core::math::Vector3& from, const core::math::Vector3& to,
                                        float radius, uint32_t layerMask) const {
        RaycastHit out;
        if (!m_ready || radius <= 0.f) return out;

        // A character has volume; a ray does not. Sweeping the mover's own radius is what stops it
        // against a crate, a door frame or any edge the centre line happens to miss — the thin ray
        // let it walk straight through those.
        const JPH::SphereShape shape(radius);
        const JPH::Vec3 dir(to.x - from.x, to.y - from.y, to.z - from.z);
        const JPH::RMat44 start = JPH::RMat44::sTranslation(toR(from));
        const JPH::RShapeCast cast(&shape, JPH::Vec3::sReplicate(1.0f), start, dir);

        JPH::ShapeCastSettings settings;
        // Collide with BACK faces. Our collision meshes come from render geometry whose winding is
        // deliberately inverted (ShaderManager sets FrontCounterClockwise), so from outside a wall
        // its triangles read as back-facing. Ignoring them let the character sweep straight through
        // every mesh collider while plain rays — which the no-settings CastRay overload tests
        // double-sided — still reported the very same bodies.
        settings.mBackFaceModeTriangles = JPH::EBackFaceMode::CollideWithBackFaces;
        JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
        const MaskObjectLayerFilter objFilter(layerMask);
        const NonTriggerBodyFilter nonTriggerFilter(m_triggerBodies);
        if (layerMask == 0xFFFFFFFFu)
            m_impl->system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), collector,
                                                           {}, {}, nonTriggerFilter);
        else
            m_impl->system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), collector,
                                                           {}, objFilter, nonTriggerFilter);
        if (!collector.HadHit()) return out;

        const auto& h = collector.mHit;
        out.hit = true;
        out.fraction = h.mFraction;
        const JPH::RVec3 cp = h.mContactPointOn2;
        out.point = core::math::Vector3(cp.GetX(), cp.GetY(), cp.GetZ());
        // Jolt reports the axis along which the shapes penetrate; the surface normal is its
        // opposite, normalized.
        JPH::Vec3 n = -h.mPenetrationAxis.NormalizedOr(JPH::Vec3::sAxisZ());
        out.normal = core::math::Vector3(n.GetX(), n.GetY(), n.GetZ());
        out.body = h.mBodyID2.GetIndexAndSequenceNumber();
        return out;
    }

    std::vector<OverlapContact> PhysicsWorld::overlapCapsule(const core::math::Vector3& centre,
                                                             float radius, float halfHeight,
                                                             uint32_t layerMask,
                                                             const std::vector<BodyId>* moverIgnore,
                                                             bool collideBackFaces) const {
        std::vector<OverlapContact> out;
        if (!m_ready || radius <= 0.f) return out;

        const float cylHalf = std::max(halfHeight - radius, 0.01f);
        const JPH::CapsuleShape shape(cylHalf, radius);
        const JPH::Quat upright = m_impl->capsuleUpright;
        const JPH::RMat44 xf = JPH::RMat44::sRotationTranslation(upright, toR(centre));

        JPH::CollideShapeSettings settings;
        // Collide with BACK faces too. Once the body has sunk below a floor, that floor's triangles
        // face away from it; ignoring them means no contacts, nothing to push against, and the
        // character stays buried to the waist forever. Depenetration has to be able to climb out
        // from the inside — this is the one query where back faces matter. A mover configured to
        // ignore back faces opts out so it can pass through inverted-winding quads.
        settings.mBackFaceMode = collideBackFaces
            ? JPH::EBackFaceMode::CollideWithBackFaces
            : JPH::EBackFaceMode::IgnoreBackFaces;
        JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
        const MaskObjectLayerFilter objFilter(layerMask);
        const NonTriggerBodyFilter nonTriggerFilter(m_triggerBodies);
        const MoverBodyFilter bodyFilter(m_moverTransparent, m_triggerBodies, moverIgnore);
        if (moverIgnore)
            m_impl->system.GetNarrowPhaseQuery().CollideShape(&shape, JPH::Vec3::sReplicate(1.0f), xf,
                                                              settings, JPH::RVec3::sZero(), collector,
                                                              {}, objFilter, bodyFilter);
        else if (layerMask == 0xFFFFFFFFu)
            m_impl->system.GetNarrowPhaseQuery().CollideShape(&shape, JPH::Vec3::sReplicate(1.0f), xf,
                                                              settings, JPH::RVec3::sZero(), collector,
                                                              {}, {}, nonTriggerFilter);
        else
            m_impl->system.GetNarrowPhaseQuery().CollideShape(&shape, JPH::Vec3::sReplicate(1.0f), xf,
                                                              settings, JPH::RVec3::sZero(), collector,
                                                              {}, objFilter, nonTriggerFilter);

        out.reserve(collector.mHits.size());
        for (const auto& h : collector.mHits) {
            OverlapContact c;
            // Jolt's axis points the way the OTHER shape must move; ours is the opposite.
            const JPH::Vec3 n = -h.mPenetrationAxis.NormalizedOr(JPH::Vec3::sAxisZ());
            c.normal = core::math::Vector3(n.GetX(), n.GetY(), n.GetZ());
            c.depth = h.mPenetrationDepth;
            c.body = h.mBodyID2.GetIndexAndSequenceNumber();
            out.push_back(c);
        }
        return out;
    }

    // --- Analytic capsule overlap ---------------------------------------------------------------
    namespace {
        constexpr float kAnalyticEps = 1e-4f;
        constexpr float kMaxTiny = 1e-8f;
        constexpr int kMaxMeshOverlapTriangles = 20;

        JPH::Vec3 closestPointOnSegment(const JPH::Vec3& p, const JPH::Vec3& a, const JPH::Vec3& b) {
            const JPH::Vec3 ab = b - a;
            const float len2 = ab.LengthSq();
            if (len2 <= kMaxTiny) return a;
            const float t = std::clamp((p - a).Dot(ab) / len2, 0.f, 1.f);
            return a + ab * t;
        }

        void closestPointsSegmentSegment(const JPH::Vec3& p1, const JPH::Vec3& q1,
                                         const JPH::Vec3& p2, const JPH::Vec3& q2,
                                         JPH::Vec3& outC1, JPH::Vec3& outC2) {
            const JPH::Vec3 d1 = q1 - p1;
            const JPH::Vec3 d2 = q2 - p2;
            const JPH::Vec3 r = p1 - p2;
            const float a = d1.Dot(d1);
            const float e = d2.Dot(d2);
            const float f = d2.Dot(r);
            float s = 0.f;
            float t = 0.f;

            if (a <= kMaxTiny && e <= kMaxTiny) {
                outC1 = p1;
                outC2 = p2;
                return;
            }
            if (a <= kMaxTiny) {
                s = 0.f;
                t = std::clamp(f / e, 0.f, 1.f);
            } else if (e <= kMaxTiny) {
                t = 0.f;
                s = std::clamp(-d1.Dot(r) / a, 0.f, 1.f);
            } else {
                const float c = d1.Dot(r);
                const float b = d1.Dot(d2);
                const float denom = a * e - b * b;
                if (denom > kMaxTiny * a * e) {
                    s = std::clamp((b * f - c * e) / denom, 0.f, 1.f);
                    t = (b * s + f) / e;
                    if (t < 0.f) {
                        t = 0.f;
                        s = std::clamp(-c / a, 0.f, 1.f);
                    } else if (t > 1.f) {
                        t = 1.f;
                        s = std::clamp((b - c) / a, 0.f, 1.f);
                    }
                } else {
                    const float s0 = (p2 - p1).Dot(d1) / a;
                    const float s1 = (q2 - p1).Dot(d1) / a;
                    const float lo = std::max(0.f, std::min(s0, s1));
                    const float hi = std::min(1.f, std::max(s0, s1));
                    if (lo <= hi) s = 0.5f * (lo + hi);
                    else s = (std::max(s0, s1) < 0.f) ? 0.f : 1.f;
                    t = std::clamp((b * s + f) / e, 0.f, 1.f);
                }
            }
            outC1 = p1 + d1 * s;
            outC2 = p2 + d2 * t;
        }

        float supportRadiusAlong(const JPH::Vec3& n, const JPH::Vec3& halfExtent) {
            return std::fabs(n.GetX()) * halfExtent.GetX() +
                   std::fabs(n.GetY()) * halfExtent.GetY() +
                   std::fabs(n.GetZ()) * halfExtent.GetZ();
        }

        JPH::Vec3 boxAxisPushOut(const JPH::Vec3& axis, const JPH::Vec3& pBottom,
                                 const JPH::Vec3& pTop, float radius, const JPH::Vec3& halfExtent) {
            const float len2 = axis.LengthSq();
            if (len2 <= kMaxTiny) return JPH::Vec3::sZero();
            const JPH::Vec3 n = axis / std::sqrt(len2);
            const float boxHalf = supportRadiusAlong(n, halfExtent);
            const float capCenter = n.Dot((pBottom + pTop) * 0.5f);
            const float capHalf = std::fabs(n.Dot((pBottom - pTop) * 0.5f)) + radius;
            if (capCenter <= 0.f) {
                const float depth = std::max(0.f, (capCenter + capHalf) - (-boxHalf));
                return -n * depth;
            }
            const float depth = std::max(0.f, boxHalf - (capCenter - capHalf));
            return n * depth;
        }

        JPH::Vec3 capsuleBoxPushOut(const JPH::Vec3& pBottom, const JPH::Vec3& pTop,
                                    float radius, const JPH::Vec3& halfExtent) {
            const JPH::Vec3 axes[3] = {
                JPH::Vec3(1.f, 0.f, 0.f),
                JPH::Vec3(0.f, 1.f, 0.f),
                JPH::Vec3(0.f, 0.f, 1.f)
            };
            JPH::Vec3 candidates[5];
            int count = 0;
            for (int i = 0; i < 3; ++i) candidates[count++] = axes[i];
            const JPH::Vec3 spine = pBottom - pTop;
            if (spine.LengthSq() > kMaxTiny) {
                candidates[count++] = spine.Normalized();
            }
            const JPH::Vec3 mid = (pBottom + pTop) * 0.5f;
            if (mid.LengthSq() > kMaxTiny) {
                candidates[count++] = (-mid).Normalized();
            }

            JPH::Vec3 best = JPH::Vec3::sZero();
            float bestLen2 = std::numeric_limits<float>::max();
            for (int i = 0; i < count; ++i) {
                const JPH::Vec3 candidate =
                    boxAxisPushOut(candidates[i], pBottom, pTop, radius, halfExtent);
                const float len2 = candidate.LengthSq();
                if (len2 < bestLen2) {
                    bestLen2 = len2;
                    best = candidate;
                }
            }
            return best;
        }

        JPH::Vec3 capsuleConvexPushOut(const JPH::Vec3& pBottom, const JPH::Vec3& pTop,
                                       float radius, const JPH::ConvexHullShape& hull) {
            const JPH::Array<JPH::Plane>& planes = hull.GetPlanes();
            if (planes.empty()) return JPH::Vec3::sZero();

            JPH::Vec3 best = JPH::Vec3::sZero();
            float bestDepth = std::numeric_limits<float>::max();
            for (const JPH::Plane& plane : planes) {
                const JPH::Vec3 n = plane.GetNormal();
                const float planeCoord = -plane.GetConstant();
                const float capMin = std::min(n.Dot(pBottom), n.Dot(pTop)) - radius;
                const float depth = planeCoord - capMin;
                if (depth <= 0.f) return JPH::Vec3::sZero();
                if (depth < bestDepth) {
                    bestDepth = depth;
                    best = n * depth;
                }
            }
            return best;
        }

        bool intervalPushOut(const JPH::Vec3& axis, const JPH::Vec3& pBottom, const JPH::Vec3& pTop,
                             float radius, const JPH::Vec3& v0, const JPH::Vec3& v1,
                             const JPH::Vec3& v2, JPH::Vec3& outPush) {
            const float len2 = axis.LengthSq();
            if (len2 <= kMaxTiny) return true;
            const JPH::Vec3 n = axis / std::sqrt(len2);
            const float capMin = std::min(n.Dot(pBottom), n.Dot(pTop)) - radius;
            const float capMax = std::max(n.Dot(pBottom), n.Dot(pTop)) + radius;
            const float triMin = std::min(n.Dot(v0), std::min(n.Dot(v1), n.Dot(v2)));
            const float triMax = std::max(n.Dot(v0), std::max(n.Dot(v1), n.Dot(v2)));
            if (capMax <= triMin || triMax <= capMin) return false;
            const float dA = capMax - triMin;
            const float dB = triMax - capMin;
            if (dA <= dB) outPush = -n * dA;
            else          outPush =  n * dB;
            return true;
        }

        bool capsuleTrianglePushOut(const JPH::Vec3& pBottom, const JPH::Vec3& pTop, float radius,
                                    const JPH::Vec3& v0, const JPH::Vec3& v1, const JPH::Vec3& v2,
                                    JPH::Vec3& outPush) {
            const JPH::Vec3 normal = (v1 - v0).Cross(v2 - v0);
            if (normal.LengthSq() <= kMaxTiny) return false;

            JPH::Vec3 best = JPH::Vec3::sZero();
            float bestLen2 = std::numeric_limits<float>::max();
            bool found = false;
            auto consider = [&](const JPH::Vec3& axis) -> bool {
                JPH::Vec3 candidate;
                if (!intervalPushOut(axis, pBottom, pTop, radius, v0, v1, v2, candidate))
                    return false;
                const float len2 = candidate.LengthSq();
                if (!found || len2 < bestLen2) {
                    best = candidate;
                    bestLen2 = len2;
                    found = true;
                }
                return true;
            };

            if (!consider(normal)) return false;
            const JPH::Vec3 segDir = pTop - pBottom;
            if (segDir.LengthSq() > kMaxTiny && !consider(segDir)) return false;

            const JPH::Vec3 tri[3] = {v0, v1, v2};
            for (int i = 0; i < 3; ++i) {
                const JPH::Vec3 cur = tri[i];
                const JPH::Vec3 next = tri[(i + 1) % 3];
                const JPH::Vec3 edge = next - cur;
                if (edge.LengthSq() <= kMaxTiny) continue;
                const JPH::Vec3 edgeNormal = normal.Cross(edge);
                if (edgeNormal.LengthSq() > kMaxTiny && !consider(edgeNormal)) return false;
                if (segDir.LengthSq() > kMaxTiny) {
                    const JPH::Vec3 edgeSep = segDir.Cross(edge);
                    if (edgeSep.LengthSq() > kMaxTiny && !consider(edgeSep)) return false;
                }
                for (int j = 0; j < 3; ++j) {
                    const JPH::Vec3 q = closestPointOnSegment(tri[j], pBottom, pTop);
                    const JPH::Vec3 dir = tri[j] - q;
                    if (dir.LengthSq() > kMaxTiny && !consider(dir)) return false;
                }
            }
            if (!found) return false;
            outPush = best;
            return best.LengthSq() > kMaxTiny;
        }

        JPH::Vec3 capsuleMeshPushOut(const JPH::Vec3& pBottom, const JPH::Vec3& pTop, float radius,
                                     const JPH::MeshShape& mesh) {
            const JPH::Vec3 lo(std::min(pBottom.GetX(), pTop.GetX()) - radius,
                               std::min(pBottom.GetY(), pTop.GetY()) - radius,
                               std::min(pBottom.GetZ(), pTop.GetZ()) - radius);
            const JPH::Vec3 hi(std::max(pBottom.GetX(), pTop.GetX()) + radius,
                               std::max(pBottom.GetY(), pTop.GetY()) + radius,
                               std::max(pBottom.GetZ(), pTop.GetZ()) + radius);
            JPH::AABox queryBox(lo, hi);
            JPH::Shape::GetTrianglesContext ctx;
            mesh.GetTrianglesStart(ctx, queryBox, JPH::Vec3::sZero(),
                                   JPH::Quat::sIdentity(), JPH::Vec3::sReplicate(1.f));

            constexpr int kTrianglesPerBatch = 32;
            JPH::Float3 vertices[kTrianglesPerBatch * 3];
            JPH::Vec3 accum = JPH::Vec3::sZero();
            int overlapping = 0;
            for (;;) {
                const int count = mesh.GetTrianglesNext(ctx, kTrianglesPerBatch, vertices);
                if (count <= 0) break;
                for (int i = 0; i < count && overlapping < kMaxMeshOverlapTriangles; ++i) {
                    const int base = i * 3;
                    const JPH::Vec3 v0(vertices[base + 0].x, vertices[base + 0].y, vertices[base + 0].z);
                    const JPH::Vec3 v1(vertices[base + 1].x, vertices[base + 1].y, vertices[base + 1].z);
                    const JPH::Vec3 v2(vertices[base + 2].x, vertices[base + 2].y, vertices[base + 2].z);
                    JPH::Vec3 push;
                    if (!capsuleTrianglePushOut(pBottom, pTop, radius, v0, v1, v2, push))
                        continue;
                    const float len2 = push.LengthSq();
                    if (len2 <= kMaxTiny) continue;
                    ++overlapping;
                    const float proj = accum.Dot(push);
                    if (proj < len2) {
                        accum += push * (1.f - proj / len2);
                    }
                }
                if (overlapping >= kMaxMeshOverlapTriangles) break;
            }
            return accum;
        }
    }

    std::vector<OverlapContact> PhysicsWorld::overlapCapsuleAnalytic(
            const core::math::Vector3& centre, float radius, float halfHeight,
            uint32_t layerMask, const std::vector<BodyId>* moverIgnore,
            bool collideBackFaces) const {
        std::vector<OverlapContact> out;
        if (!m_ready || radius <= 0.f) return out;

        const float cylHalf = std::max(halfHeight - radius, 0.01f);
        core::math::Vector3 up(0.f, 0.f, 1.f);
        switch (m_options.upAxis) {
            case UpAxis::X: up = {1.f, 0.f, 0.f}; break;
            case UpAxis::Y: up = {0.f, 1.f, 0.f}; break;
            case UpAxis::Z:
            default:        up = {0.f, 0.f, 1.f}; break;
        }
        const double bx = double(centre.x) - double(up.x) * double(cylHalf);
        const double by = double(centre.y) - double(up.y) * double(cylHalf);
        const double bz = double(centre.z) - double(up.z) * double(cylHalf);
        const double tx = double(centre.x) + double(up.x) * double(cylHalf);
        const double ty = double(centre.y) + double(up.y) * double(cylHalf);
        const double tz = double(centre.z) + double(up.z) * double(cylHalf);

        const std::vector<OverlapContact> candidates =
            overlapCapsule(centre, radius, halfHeight, layerMask, moverIgnore, collideBackFaces);
        std::vector<BodyId> bodies;
        bodies.reserve(candidates.size());
        for (const OverlapContact& c : candidates) {
            if (c.body == INVALID_BODY) continue;
            if (std::find(bodies.begin(), bodies.end(), c.body) != bodies.end()) continue;
            bodies.push_back(c.body);
        }

        out.reserve(bodies.size());
        auto& bi = m_impl->system.GetBodyInterface();
        for (const BodyId id : bodies) {
            const JPH::BodyID bodyId(id);
            if (!bi.IsAdded(bodyId)) continue;
            JPH::BodyLockRead lock(m_impl->system.GetBodyLockInterface(), bodyId);
            if (!lock.Succeeded()) continue;
            const JPH::Body& body = lock.GetBody();
            const JPH::Shape* shape = body.GetShape();
            if (!shape) continue;

            const JPH::RVec3 com = body.GetCenterOfMassPosition();
            const JPH::Quat rot = body.GetRotation();
            auto toLocal = [&](double wx, double wy, double wz) {
                const JPH::Vec3 rel(static_cast<float>(wx - com.GetX()),
                                    static_cast<float>(wy - com.GetY()),
                                    static_cast<float>(wz - com.GetZ()));
                return rot.InverseRotate(rel);
            };
            const JPH::Vec3 pBottom = toLocal(bx, by, bz);
            const JPH::Vec3 pTop = toLocal(tx, ty, tz);

            JPH::Vec3 pushLocal = JPH::Vec3::sZero();
            bool handled = false;
            const JPH::EShapeType type = shape->GetType();
            const JPH::EShapeSubType subType = shape->GetSubType();
            if (type == JPH::EShapeType::Convex) {
                switch (subType) {
                    case JPH::EShapeSubType::Sphere: {
                        const auto* sphere = static_cast<const JPH::SphereShape*>(shape);
                        const JPH::Vec3 p = closestPointOnSegment(JPH::Vec3::sZero(), pBottom, pTop);
                        const JPH::Vec3 diff = p; // closest mover point - shape centre (origin)
                        const float dist = diff.Length();
                        const float sum = sphere->GetRadius() + radius;
                        if (dist < sum) {
                            const JPH::Vec3 unit = dist >= kAnalyticEps
                                ? diff / dist
                                : JPH::Vec3::sZero();
                            pushLocal = unit * (sum - dist);
                        }
                        handled = true;
                        break;
                    }
                    case JPH::EShapeSubType::Capsule: {
                        const auto* capsule = static_cast<const JPH::CapsuleShape*>(shape);
                        const float h = capsule->GetHalfHeightOfCylinder();
                        const JPH::Vec3 c0(0.f, -h, 0.f);
                        const JPH::Vec3 c1(0.f, h, 0.f);
                        JPH::Vec3 pm, po;
                        closestPointsSegmentSegment(pBottom, pTop, c0, c1, pm, po);
                        const JPH::Vec3 diff = pm - po; // capsule spine point - obstacle spine point
                        const float dist = diff.Length();
                        const float sum = capsule->GetRadius() + radius;
                        if (dist < sum) {
                            const JPH::Vec3 unit = dist >= kAnalyticEps
                                ? diff / dist
                                : JPH::Vec3::sZero();
                            pushLocal = unit * (sum - dist);
                        }
                        handled = true;
                        break;
                    }
                    case JPH::EShapeSubType::Box: {
                        const auto* box = static_cast<const JPH::BoxShape*>(shape);
                        pushLocal = capsuleBoxPushOut(pBottom, pTop, radius, box->GetHalfExtent());
                        handled = true;
                        break;
                    }
                    case JPH::EShapeSubType::ConvexHull: {
                        const auto* hull = static_cast<const JPH::ConvexHullShape*>(shape);
                        pushLocal = capsuleConvexPushOut(pBottom, pTop, radius, *hull);
                        handled = true;
                        break;
                    }
                    default:
                        break;
                }
            } else if (type == JPH::EShapeType::Mesh) {
                const auto* mesh = static_cast<const JPH::MeshShape*>(shape);
                pushLocal = capsuleMeshPushOut(pBottom, pTop, radius, *mesh);
                handled = true;
            }

            if (!handled) {
                const JPH::AABox localBounds = shape->GetLocalBounds();
                const JPH::Vec3 lo = localBounds.mMin;
                const JPH::Vec3 hi = localBounds.mMax;
                const JPH::Vec3 p1 = pBottom;
                const JPH::Vec3 p2 = pTop;
                struct FaceCandidate { float distance; JPH::Vec3 dir; };
                const FaceCandidate faces[6] = {
                    {std::max(p1.GetX(), p2.GetX()) + radius - lo.GetX(), JPH::Vec3(-1.f, 0.f, 0.f)},
                    {hi.GetX() - std::min(p1.GetX(), p2.GetX()) + radius, JPH::Vec3( 1.f, 0.f, 0.f)},
                    {std::max(p1.GetY(), p2.GetY()) + radius - lo.GetY(), JPH::Vec3(0.f, -1.f, 0.f)},
                    {hi.GetY() - std::min(p1.GetY(), p2.GetY()) + radius, JPH::Vec3(0.f,  1.f, 0.f)},
                    {std::max(p1.GetZ(), p2.GetZ()) + radius - lo.GetZ(), JPH::Vec3(0.f, 0.f, -1.f)},
                    {hi.GetZ() - std::min(p1.GetZ(), p2.GetZ()) + radius, JPH::Vec3(0.f, 0.f,  1.f)}
                };
                float best = std::numeric_limits<float>::max();
                JPH::Vec3 bestDir = JPH::Vec3::sZero();
                bool separated = false;
                for (const FaceCandidate& f : faces) {
                    if (f.distance <= kAnalyticEps) { separated = true; break; }
                    if (f.distance < best) {
                        best = f.distance;
                        bestDir = f.dir;
                    }
                }
                if (!separated && best < std::numeric_limits<float>::max())
                    pushLocal = bestDir * best;
            }

            const float depth = pushLocal.Length();
            if (depth <= kAnalyticEps) continue;
            const JPH::Vec3 pushWorld = rot * pushLocal;
            const float worldDepth = pushWorld.Length();
            if (worldDepth <= kAnalyticEps) continue;
            OverlapContact c;
            c.normal = fromV(pushWorld / worldDepth);
            c.depth = worldDepth;
            c.body = id;
            out.push_back(c);
        }
        return out;
    }

    // --- Area queries (find_bodies / find_units) ---------------------------------------------------
    namespace {
        // Collide `shape` placed at `xf` against the whole scene and return the unique body ids.
        // Back faces are included for the same reason overlapCapsule includes them: our meshes are
        // built from inverted-winding render geometry, and a volume query must still find a body
        // that is already inside a wall/floor — an explosion at ground level has to see the floor
        // its splinters land on.
        std::vector<BodyId> collideShapeIds(JPH::PhysicsSystem& system, const JPH::Shape* shape,
                                            const JPH::RMat44& xf) {
            JPH::CollideShapeSettings settings;
            settings.mBackFaceMode = JPH::EBackFaceMode::CollideWithBackFaces;
            JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
            system.GetNarrowPhaseQuery().CollideShape(shape, JPH::Vec3::sReplicate(1.0f), xf, settings,
                                                      JPH::RVec3::sZero(), collector);
            std::vector<BodyId> out;
            out.reserve(collector.mHits.size());
            for (const auto& h : collector.mHits) {
                const BodyId id = h.mBodyID2.GetIndexAndSequenceNumber();
                if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
            }
            return out;
        }

        // Segment -> (midpoint, rotation that maps Jolt's +Y axis onto the segment, half length).
        struct SegmentAxis {
            JPH::Vec3 mid;
            JPH::Quat rot;
            float halfLength;
        };
        SegmentAxis segmentAxis(const core::math::Vector3& from, const core::math::Vector3& to) {
            const JPH::Vec3 d(to.x - from.x, to.y - from.y, to.z - from.z);
            const float len = d.Length();
            SegmentAxis a;
            a.mid = JPH::Vec3((from.x + to.x) * 0.5f, (from.y + to.y) * 0.5f, (from.z + to.z) * 0.5f);
            a.rot = len > 1e-4f ? JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), d / len)
                                : JPH::Quat::sIdentity();
            a.halfLength = std::max(len * 0.5f, 1e-3f);
            return a;
        }
    }

    std::vector<BodyId> PhysicsWorld::overlapSphereIds(const core::math::Vector3& centre,
                                                       float radius) const {
        if (!m_ready || radius <= 0.f) return {};
        const JPH::SphereShape shape(radius);
        return collideShapeIds(m_impl->system, &shape, JPH::RMat44::sTranslation(toR(centre)));
    }

    std::vector<BodyId> PhysicsWorld::overlapCapsuleIds(const core::math::Vector3& from,
                                                        const core::math::Vector3& to,
                                                        float radius) const {
        if (!m_ready || radius <= 0.f) return {};
        const SegmentAxis a = segmentAxis(from, to);
        // Compatibility note: the query stores the FULL |to-from| distance as half-height, so the
        // capsule reaches twice as far as the from..to segment. Jolt's half-height has the same
        // meaning (half of the cylinder part), hence halfLength*2 here.
        const JPH::CapsuleShape shape(std::max(a.halfLength * 2.f, 1e-3f), radius);
        return collideShapeIds(m_impl->system, &shape, JPH::RMat44::sRotationTranslation(a.rot, a.mid));
    }

    std::vector<BodyId> PhysicsWorld::overlapCylinderIds(const core::math::Vector3& from,
                                                         const core::math::Vector3& to,
                                                         float radius) const {
        if (!m_ready || radius <= 0.f) return {};
        const SegmentAxis a = segmentAxis(from, to);
        // The "cylinder" query is NOT a cylinder: it builds a box with half extents
        // (radius, |to-from|/2, radius) rotated onto the segment. Reproduce the box.
        // convexRadius 0: a box whose half extent is below Jolt's default convex radius trips a
        // debug assert, and a degenerate/small query (from == to, radius < 0.05) is legal input.
        const JPH::BoxShape shape(JPH::Vec3(radius, a.halfLength, radius), 0.0f);
        return collideShapeIds(m_impl->system, &shape, JPH::RMat44::sRotationTranslation(a.rot, a.mid));
    }

    std::vector<BodyId> PhysicsWorld::overlapBoxIds(const core::math::Vector3& centre,
                                                    const core::math::Vector3& halfExtents,
                                                    const core::math::Quaternion& rotation) const {
        if (!m_ready || halfExtents.x <= 0.f || halfExtents.y <= 0.f || halfExtents.z <= 0.f)
            return {};
        const JPH::BoxShape shape(JPH::Vec3(halfExtents.x, halfExtents.y, halfExtents.z), 0.0f);
        return collideShapeIds(m_impl->system, &shape,
                               JPH::RMat44::sRotationTranslation(toQ(rotation), toR(centre)));
    }

    std::vector<BodyId> PhysicsWorld::overlapConeIds(const core::math::Vector3& apex,
                                                     const core::math::Vector3& base,
                                                     float radius) const {
        if (!m_ready || radius <= 0.f) return {};
        const JPH::Vec3 a(apex.x, apex.y, apex.z), b(base.x, base.y, base.z);
        const JPH::Vec3 d = b - a;
        const float len = d.Length();
        const JPH::Quat rot = len > 1e-4f ? JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), d / len)
                                          : JPH::Quat::sIdentity();
        // The cone is approximated with three boxes, tried in order:
        //   centre_i = (((base-apex)*i/3 + apex) + base) / 2
        //   halfLen_i = |base - centre_i|
        //   halfXZ_i  = (i+1) * radius / 3
        // The union of the three is the query volume. Query them one by one (a Jolt
        // StaticCompoundShape re-centres its sub-shapes on the compound's centre of mass, which
        // moved the boxes in the query) and union the body ids.
        std::vector<BodyId> out;
        for (int i = 0; i < 3; ++i) {
            const JPH::Vec3 mid = ((b - a) * (static_cast<float>(i) / 3.0f) + a + b) * 0.5f;
            const float halfLen = (b - mid).Length();
            const float r = (static_cast<float>(i) + 1.0f) * radius / 3.0f;
            const JPH::BoxShape box(JPH::Vec3(r, halfLen, r), 0.0f);
            for (const BodyId id : collideShapeIds(m_impl->system, &box,
                                                   JPH::RMat44::sRotationTranslation(rot, mid))) {
                if (std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
            }
        }
        return out;
    }

    RaycastHit PhysicsWorld::capsuleCast(const core::math::Vector3& from, const core::math::Vector3& to,
                                         float radius, float halfHeight, uint32_t layerMask,
                                         const std::vector<BodyId>* moverIgnore,
                                         bool useSurfaceNormal, bool collideBackFaces) const {
        RaycastHit out;
        if (!m_ready || radius <= 0.f) return out;

        // Jolt's capsule runs along its local Y; stand it upright along the configured up axis.
        // The cylinder part excludes the caps, hence halfHeight - radius.
        const float cylHalf = std::max(halfHeight - radius, 0.01f);
        const JPH::CapsuleShape shape(cylHalf, radius);
        const JPH::Quat upright = m_impl->capsuleUpright;
        const JPH::Vec3 dir(to.x - from.x, to.y - from.y, to.z - from.z);
        const JPH::RMat44 start = JPH::RMat44::sRotationTranslation(upright, toR(from));
        const JPH::RShapeCast cast(&shape, JPH::Vec3::sReplicate(1.0f), start, dir);

        JPH::ShapeCastSettings settings;
        // Collide with BACK faces. Our collision meshes come from render geometry whose winding is
        // deliberately inverted (ShaderManager sets FrontCounterClockwise), so from outside a wall
        // its triangles read as back-facing. Ignoring them let the character sweep straight through
        // every mesh collider while plain rays — which the no-settings CastRay overload tests
        // double-sided — still reported the very same bodies.
        settings.mBackFaceModeTriangles = collideBackFaces
            ? JPH::EBackFaceMode::CollideWithBackFaces
            : JPH::EBackFaceMode::IgnoreBackFaces;
        JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
        const MaskObjectLayerFilter objFilter(layerMask);
        const NonTriggerBodyFilter nonTriggerFilter(m_triggerBodies);
        const MoverBodyFilter bodyFilter(m_moverTransparent, m_triggerBodies, moverIgnore);
        if (moverIgnore)
            m_impl->system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), collector,
                                                           {}, objFilter, bodyFilter);
        else if (layerMask == 0xFFFFFFFFu)
            m_impl->system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), collector,
                                                           {}, {}, nonTriggerFilter);
        else
            m_impl->system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), collector,
                                                           {}, objFilter, nonTriggerFilter);
        if (!collector.HadHit()) return out;

        const auto& h = collector.mHit;
        out.hit = true;
        out.fraction = h.mFraction;
        const JPH::RVec3 cp = h.mContactPointOn2;
        out.point = core::math::Vector3(cp.GetX(), cp.GetY(), cp.GetZ());
        JPH::Vec3 n = -h.mPenetrationAxis.NormalizedOr(JPH::Vec3::sAxisZ());
        if (useSurfaceNormal) {
            JPH::BodyLockRead lock(m_impl->system.GetBodyLockInterface(), h.mBodyID2);
            if (lock.Succeeded())
                n = lock.GetBody().GetWorldSpaceSurfaceNormal(h.mSubShapeID2, cp);
        }
        out.normal = core::math::Vector3(n.GetX(), n.GetY(), n.GetZ());
        out.body = h.mBodyID2.GetIndexAndSequenceNumber();
        return out;
    }

    RaycastHit PhysicsWorld::raycast(const core::math::Vector3& from, const core::math::Vector3& to,
                                     uint32_t layerMask) const {
        RaycastHit out;
        if (!m_ready) return out;
        const JPH::RVec3 f = toR(from);
        const JPH::Vec3  dir(to.x - from.x, to.y - from.y, to.z - from.z);
        JPH::RRayCast ray{ f, dir };
        JPH::RayCastResult res;
        const MaskObjectLayerFilter objFilter(layerMask);
        const NonTriggerBodyFilter nonTriggerFilter(m_triggerBodies);
        const bool hit = (layerMask == 0xFFFFFFFFu)
            ? m_impl->system.GetNarrowPhaseQuery().CastRay(ray, res, {}, {}, nonTriggerFilter)
            : m_impl->system.GetNarrowPhaseQuery().CastRay(ray, res, {}, objFilter, nonTriggerFilter);
        if (hit) {
            out.hit = true;
            out.fraction = res.mFraction;
            const JPH::RVec3 hp = ray.GetPointOnRay(res.mFraction);
            out.point = core::math::Vector3(hp.GetX(), hp.GetY(), hp.GetZ());
            out.body = res.mBodyID.GetIndexAndSequenceNumber();
            // Surface normal at the hit (for the mover's wall slide). Needs a body-lock read.
            JPH::BodyLockRead lock(m_impl->system.GetBodyLockInterface(), res.mBodyID);
            if (lock.Succeeded()) {
                const JPH::Vec3 n = lock.GetBody().GetWorldSpaceSurfaceNormal(res.mSubShapeID2, hp);
                out.normal = core::math::Vector3(n.GetX(), n.GetY(), n.GetZ());
            }
        }
        return out;
    }
}
