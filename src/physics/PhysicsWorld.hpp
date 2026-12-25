#ifndef PETROLENGINE_PHYSICSWORLD_HPP
#define PETROLENGINE_PHYSICSWORLD_HPP

#include <cstdint>
#include <vector>
#include <unordered_set>
#include "core/Math/Vector3.hpp"
#include "core/Math/Quaternion.hpp"
#include "PhysicsOptions.hpp"

// Public physics API. Deliberately Jolt-free so it can be included from modules (world, scripting)
// that don't have Jolt on their include path — all JPH usage lives in PhysicsWorld.cpp.
namespace physics {

    // Opaque handle to a physics body (wraps a Jolt BodyID's index+sequence). INVALID_BODY == none.
    using BodyId = uint32_t;
    inline constexpr BodyId INVALID_BODY = 0xFFFFFFFFu;
    using ConstraintId = uint32_t;
    inline constexpr ConstraintId INVALID_CONSTRAINT = 0xFFFFFFFFu;

    enum class MotionType : uint8_t { Static, Kinematic, Dynamic };

    // Body-vs-body collision filter (collision-class matrix + per-body group masks). Both sides
    // must consent: two bodies collide only when each one's own mask intersects the other's
    // collide mask. The defaults reproduce an unclassed body (class bit 0, ungrouped group 0,
    // colliding with everything).
    struct BodyCollisionFilter {
        uint64_t ownClasses = 1ull;
        uint64_t collidesWithClasses = 1ull;
        uint32_t ownGroupBit = 1u;
        uint32_t collidesWithGroups = 0xFFFFFFFFu;
        // Group masks are only applied between two bodies that both declare group data; an
        // ungrouped body (static world, generic prop) doesn't veto collisions this way.
        bool hasGroups = false;
        // Unique owning unit id (0 = generic/world body). Group masks are per-unit self-collision
        // data (every character reuses the same group numbers), so same-unit grouped pairs use the
        // group masks instead of the class matrix; cross-unit pairs still obey the class matrix.
        uint64_t ownerUnit = 0;
    };

    // Broadphase/object layer buckets. NonMoving = static world + keyframed bodies (they don't need
    // to collide with each other); Moving = dynamic bodies (ragdolls, props).
    enum class Layer : uint8_t { NonMoving, Moving };

    // One overlap of the mover capsule with a body. `normal` points OUT of that body (the direction
    // the capsule has to move), `depth` is how far it is buried along it.
    struct OverlapContact {
        core::math::Vector3 normal;
        float depth = 0.f;
        BodyId body = INVALID_BODY;
    };

    struct RaycastHit {
        bool hit = false;
        float fraction = 1.f;          // 0..1 along from->to
        core::math::Vector3 point;
        core::math::Vector3 normal;
        BodyId body = INVALID_BODY;
    };

    // A contact reported for a body that asked for collision-script callbacks.
    // `body` is the flagged body; `other` is what it hit. relativeVelocity is body minus other at
    // the contact, in simulation units per second — the script layer reads its magnitude for
    // impact responses.
    struct ContactEvent {
        BodyId body = INVALID_BODY;
        BodyId other = INVALID_BODY;
        core::math::Vector3 position;
        core::math::Vector3 normal;
        core::math::Vector3 relativeVelocity;
    };

    // A body-vs-mover contact recorded during the mover push pass. `body` is the pushed body,
    // `ownerToken` identifies the mover's owning unit, `position` is the approximate contact
    // point, `normal` is the horizontal push direction, `collisionVelocity` is the body speed
    // projected onto that direction, and the final three fields report the body and mover
    // velocities at the contact.
    struct MoverContactEvent {
        BodyId body = INVALID_BODY;
        uint64_t ownerToken = 0;
        core::math::Vector3 position;
        core::math::Vector3 normal;
        core::math::Vector3 collisionVelocity;
        core::math::Vector3 moverVelocity;
        core::math::Vector3 bodyVelocity;
    };

    // A sensor (trigger) overlap transition. `triggerBody` is the sensor body, `otherBody` the
    // body entering or leaving it. Events are emitted once per body pair (not per sub-shape).
    struct TriggerEvent {
        BodyId triggerBody = INVALID_BODY;
        BodyId otherBody = INVALID_BODY;
        bool entered = false;
    };

    struct BodyActivityEvent {
        BodyId body = INVALID_BODY;
        bool awake = false;
    };

    // Internal bridge used by CharacterController.cpp to reach the Jolt system without putting
    // Jolt types in this public header. Returns opaque pointers (JPH::PhysicsSystem*, etc.).
    class PhysicsWorld;
    class PhysicsWorldJoltAccess {
    public:
        static void* system(PhysicsWorld& world);
        static void* tempAllocator(PhysicsWorld& world);
    };

    class PhysicsWorld {
    public:
        static PhysicsWorld& instance();

        // Initialise the physics system with neutral profile options. Defaults preserve the
        // centimetre, Z-up profile (-981 cm/s^2, 100 units per metre).
        void init(const PhysicsWorldOptions& options = {});
        void shutdown();
        bool ready() const { return m_ready; }
        [[nodiscard]] const PhysicsWorldOptions& options() const { return m_options; }
        [[nodiscard]] float unitsPerMetre() const { return m_options.unitsPerMetre; }
        [[nodiscard]] UpAxis upAxis() const { return m_options.upAxis; }
        [[nodiscard]] core::math::Vector3 gravity() const { return m_options.gravity; }
        void setBodyMotionType(BodyId id, MotionType motion);
        // What kind of body this is. The mover needs it to tell a DYNAMIC prop it may push from the
        // other things sharing the Moving layer — a mover-transparent Static or Kinematic body lands
        // there too (the world layer puts mover-transparent bodies on Moving).
        [[nodiscard]] MotionType getBodyMotionType(BodyId id) const;

        // Advance the simulation. Safe no-op before init().
        void step(float dt);

        // --- Body creation (shape from collision-object bounds) -----------------------------------
        // half = box half-extents; radius/halfHeight for sphere/capsule (capsule half-height excludes
        // the caps). pos/rot are world-space. Returns INVALID_BODY on failure.
        BodyId createBox(const core::math::Vector3& half, const core::math::Vector3& pos,
                         const core::math::Quaternion& rot, MotionType motion, Layer layer,
                         bool isTrigger = false);
        BodyId createSphere(float radius, const core::math::Vector3& pos,
                            const core::math::Quaternion& rot, MotionType motion, Layer layer,
                            bool isTrigger = false);
        BodyId createCapsule(float radius, float halfHeight, const core::math::Vector3& pos,
                             const core::math::Quaternion& rot, MotionType motion, Layer layer,
                             bool isTrigger = false);

        // Static triangle-mesh collision (level geometry). verts is a tightly packed x,y,z array of
        // vertCount vertices; indices is indexCount vertex indices (triangle list). Local space —
        // pos/rot place it in the world.
        BodyId createMeshBody(const float* verts, size_t vertCount,
                              const uint32_t* indices, size_t indexCount,
                              const core::math::Vector3& pos, const core::math::Quaternion& rot,
                              Layer layer, bool isTrigger = false);
        // Convex-hull collision shape that honours the requested motion type.
        BodyId createConvexHullBody(const float* verts, size_t vertCount,
                                    const core::math::Vector3& pos, const core::math::Quaternion& rot,
                                    MotionType motion, Layer layer, bool isTrigger = false);

        void removeBody(BodyId id);
        // Explicit destruction alias matching the trigger/body cleanup contract.
        void destroyBody(BodyId id) { removeBody(id); }
        void setBodyEnabled(BodyId id, bool enabled);
        // True when the body was created as a sensor (isTrigger). Character movers skip sensors.
        [[nodiscard]] bool isTriggerBody(BodyId id) const;

        // --- Joints (ragdoll / limited_hinge / ball_and_socket / fixed) ------------------------
        // The pivot and axes are passed in WORLD space at the moment the constraint is created.
        // Jolt converts them to body-local frames using the two bodies' current transforms.
        // One body may be INVALID_BODY, attaching that side to a static world anchor; both INVALID
        // is rejected.
        ConstraintId createSwingTwistConstraint(BodyId a, BodyId b,
                                                const core::math::Vector3& pivot,
                                                const core::math::Vector3& twistAxis,
                                                const core::math::Vector3& planeAxis,
                                                float normalHalfConeAngleRad,
                                                float planeHalfConeAngleRad,
                                                float twistMinRad, float twistMaxRad);
        ConstraintId createHingeConstraint(BodyId a, BodyId b,
                                           const core::math::Vector3& pivot,
                                           const core::math::Vector3& hingeAxis,
                                           const core::math::Vector3& normalAxis,
                                           float limitsMinRad, float limitsMaxRad,
                                           float limitSpring = 0.f, float limitDamping = 0.f);
        ConstraintId createPointConstraint(BodyId a, BodyId b,
                                           const core::math::Vector3& pivot);
        ConstraintId createFixedConstraint(BodyId a, BodyId b,
                                           const core::math::Vector3& pivot);
        void setConstraintEnabled(ConstraintId id, bool enabled);
        void removeConstraint(ConstraintId id);
        // Apply the collision-class/group filter to an existing body.
        void setBodyCollisionFilter(BodyId id, const BodyCollisionFilter& filter);
        // Test whether two bodies' collision filters permit contact.
        bool collisionFiltersAllow(BodyId a, BodyId b) const;
        // Query-only bodies remain ray/mover-visible without pushing simulated props.
        void setBodyCollisionResponse(BodyId id, bool enabled);

        // Keyframed bodies follow their attach node each frame: push the node's world transform.
        void setBodyTransform(BodyId id, const core::math::Vector3& pos, const core::math::Quaternion& rot);
        // Kinematic-target move: moves an active kinematic body over dt so Jolt derives kinematic
        // velocity; falls back to a teleport for dt <= 0 / inactive body.
        void moveBodyKinematic(BodyId id, const core::math::Vector3& pos,
                               const core::math::Quaternion& rot, float dt);
        // Public name for the Jolt MoveKinematic path (kept alongside the legacy spelling).
        void moveKinematic(BodyId id, const core::math::Vector3& pos,
                           const core::math::Quaternion& rot, float dt) {
            moveBodyKinematic(id, pos, rot, dt);
        }
        void getBodyTransform(BodyId id, core::math::Vector3& pos, core::math::Quaternion& rot) const;

        // Scene-space AABB of the body's shape (diagnostics: is an invisible blocker the size it
        // should be, and where?). Leaves outMin/outMax untouched on an invalid id.
        void getBodyWorldBounds(BodyId id, core::math::Vector3& outMin, core::math::Vector3& outMax) const;

        // Is the body currently part of the simulation? A body switched off via setBodyEnabled is
        // removed from the broadphase and answers no query — the collision overlay uses this so it
        // never draws a shape the physics world is not actually using.
        bool isBodyActive(BodyId id) const;
        // An added body is awake if it is static or currently simulating.
        bool isBodyAwake(BodyId id) const;
        void setBodyActivityEventsEnabled(BodyId id, bool enabled);
        std::vector<BodyActivityEvent> drainBodyActivityEvents();
        void clearBodyActivityEvents();

        // Live velocities of a dynamic body (simulation units: units/s, rad/s). {0,0,0} if invalid.
        core::math::Vector3 getBodyLinearVelocity(BodyId id) const;
        core::math::Vector3 getBodyAngularVelocity(BodyId id) const;

        // Set a dynamic body's velocities (simulation units: units/s, rad/s). No-op if invalid.
        void setBodyVelocity(BodyId id, const core::math::Vector3& lin, const core::math::Vector3& ang);
        // Separate linear-only and angular-only setters.
        void setBodyLinearVelocity(BodyId id, const core::math::Vector3& lin);
        void setBodyAngularVelocity(BodyId id, const core::math::Vector3& ang);
        // Continuous acceleration integration: add delta velocity to an active dynamic body.
        void addBodyLinearVelocityDelta(BodyId id, const core::math::Vector3& delta);
        void addBodyAngularVelocityDelta(BodyId id, const core::math::Vector3& delta);
        // Apply a linear impulse (mass * velocity). The mover pushes props with one rather than
        // setting a velocity, because the resulting speed must depend on what is being pushed.
        void addBodyImpulse(BodyId id, const core::math::Vector3& impulse);
        // Mass of a body, in the same kg the shape density implies. 0 for static/kinematic bodies.
        [[nodiscard]] float getBodyMass(BodyId id) const;

        // Override a body's mass with a caller-supplied value. The density-derived figure is only a
        // fallback for shapes that do not state one.
        void setBodyMass(BodyId id, float massKg);

        // Per-body simulation properties (friction, restitution, linear/angular damping) supplied
        // by the caller. A negative value means "not stated": leave Jolt's default.
        void setBodyMaterial(BodyId id, float friction, float restitution,
                             float linDamping, float angDamping);

        // Impulse applied at a world point, so it imparts spin as well as motion.
        void addBodyImpulseAtPoint(BodyId id, const core::math::Vector3& impulse,
                                   const core::math::Vector3& point);

        // Mover transparency: a body flagged here is invisible to character-mover queries
        // (capsuleCast / overlapCapsule, and raycastAll when a mover-ignore list is supplied) while
        // staying solid for rays and bullets. The world loader can flag bodies at creation; a runtime
        // toggle routes here too, including bodies already on the NonMoving layer.
        void setBodyMoverCollision(BodyId id, bool collides);
        bool bodyCollidesWithMover(BodyId id) const;

        // Standing-velocity flag: a character standing on such a body is CARRIED by it; the solver
        // samples surface velocity only from bodies with this set. Default false.
        void setBodyGivesStandingVelocity(BodyId id, bool on);
        [[nodiscard]] bool bodyGivesStandingVelocity(BodyId id) const;

        // Mover-force flag: may the character mover push this body. Default false, so a dynamic prop
        // is not automatically shovable.
        void setBodyTakesMoverForce(BodyId id, bool on);
        [[nodiscard]] bool bodyTakesMoverForce(BodyId id) const;

        // Extra horizontal speed applied to a pushed body along the mover->body direction.
        // Zero/negative means no bonus impulse.
        void setBodyMoverKickVelocity(BodyId id, float velocity);
        [[nodiscard]] float bodyMoverKickVelocity(BodyId id) const;

        // Whether mover contact callbacks should fire for this body's collision script.
        void setBodyMoverContactForce(BodyId id, bool on);
        [[nodiscard]] bool bodyMoverContactForce(BodyId id) const;

        // Recorded mover contacts, drained alongside body contact events by the script layer.
        void recordMoverContact(const MoverContactEvent& event);
        std::vector<MoverContactEvent> drainMoverContactEvents();

        // Optional per-body walkable-surface threshold override. When enabled, the cosine replaces
        // the controller's default threshold for contacts with this body. Disabled by default.
        void setBodySlopeCosOverride(BodyId id, bool enabled, float cosThreshold);
        [[nodiscard]] bool getBodySlopeCosOverride(BodyId id, float& outCos) const;

        // Whether the character mover should apply overlap depenetration responses for this body.
        // Enabled by default; disabled bodies are still found by queries but ignored by the
        // character depenetration pass.
        void setBodyMoverDepenetrationEnabled(BodyId id, bool enabled);
        [[nodiscard]] bool bodyMoverDepenetrationEnabled(BodyId id) const;

        // Collision-script callbacks: a body flagged here reports every contact it makes through
        // drainContactEvents(). Flag off = no events.
        void setBodyCollisionScript(BodyId id, bool active);
        // Take and clear the contacts recorded since the last call (each physics step appends).
        std::vector<ContactEvent> drainContactEvents();
        // Take and clear the sensor (isTrigger) enter/exit events since the last call.
        std::vector<TriggerEvent> drainTriggerEvents();

        // Cast a ray; only bodies whose layer is in layerMask (bit per Layer) are considered.
        RaycastHit raycast(const core::math::Vector3& from, const core::math::Vector3& to,
                           uint32_t layerMask = 0xFFFFFFFFu) const;

        // Sweep a sphere from->to and report the first blocking contact. The character mover needs
        // this rather than a ray: a ray has no width, so it slips past crates and door frames that
        // the body itself would hit. The script layer also exposes a sphere-cast radius.
        RaycastHit sphereCast(const core::math::Vector3& from, const core::math::Vector3& to,
                              float radius, uint32_t layerMask = 0xFFFFFFFFu) const;

        // Sweep an UPRIGHT CAPSULE (oriented along the configured up axis; `from`/`to` are the
        // capsule CENTRE). A sphere at chest height sails over crates and stair treads; the full
        // capsule is what stops on them.
        //
        // `moverIgnore` marks the call as a MOVER query: when non-null the sweep skips every
        // mover-transparent body (see setBodyMoverCollision) PLUS every id in the list (the mover's
        // personal ignore set, seeded with the character's own bodies). Pass an empty vector to get
        // transparency skipping with no personal ignores; pass null (the default) for a plain sweep
        // that honours neither.
        RaycastHit capsuleCast(const core::math::Vector3& from, const core::math::Vector3& to,
                               float radius, float halfHeight,
                               uint32_t layerMask = 0xFFFFFFFFu,
                               const std::vector<BodyId>* moverIgnore = nullptr,
                               bool useSurfaceNormal = false,
                               bool collideBackFaces = true) const;

        // Everything the mover capsule currently overlaps. The mover runs this every frame next to
        // the sweep and pushes the body out along each contact; that pass is also where `standing`
        // and the surface it stands on come from. `moverIgnore` behaves as in capsuleCast.
        std::vector<OverlapContact> overlapCapsule(const core::math::Vector3& centre, float radius,
                                                   float halfHeight,
                                                   uint32_t layerMask = 0xFFFFFFFFu,
                                                   const std::vector<BodyId>* moverIgnore = nullptr,
                                                   bool collideBackFaces = true) const;

        // Shape-aware overlap contacts computed analytically against each overlapped body's
        // sphere, capsule, box, convex hull, triangle mesh or bounds. Uses the same inputs and
        // filtering as overlapCapsule; `halfHeight` is half the total capsule height and the
        // capsule spine runs from centre - cylHalf to centre + cylHalf along world up, where
        // cylHalf = max(halfHeight - radius, 0.01f). Returned normals point out of the overlapped
        // body toward the capsule and depths are the corresponding penetration distances.
        std::vector<OverlapContact> overlapCapsuleAnalytic(
            const core::math::Vector3& centre, float radius, float halfHeight,
            uint32_t layerMask = 0xFFFFFFFFu,
            const std::vector<BodyId>* moverIgnore = nullptr,
            bool collideBackFaces = true) const;

        // --- Area (volume-overlap) queries ---------------------------------------------------------
        // Every body whose shape intersects the query volume, deduplicated. These are plain scene
        // queries — no mover-transparency filtering, every layer included. The script query layer
        // maps the returned body ids back to handles.
        std::vector<BodyId> overlapSphereIds(const core::math::Vector3& centre, float radius) const;
        // The query shape's AXIS runs from `from` to `to`; for the capsule the radius caps only the
        // two ends, for the cylinder it is the radius of the whole volume.
        std::vector<BodyId> overlapCapsuleIds(const core::math::Vector3& from,
                                              const core::math::Vector3& to, float radius) const;
        std::vector<BodyId> overlapCylinderIds(const core::math::Vector3& from,
                                               const core::math::Vector3& to, float radius) const;
        // Oriented box (obb/aabb/object/unit query shapes).
        std::vector<BodyId> overlapBoxIds(const core::math::Vector3& centre,
                                          const core::math::Vector3& halfExtents,
                                          const core::math::Quaternion& rotation) const;
        // Public overlapBox spelling (same Jolt CollideShape box query).
        std::vector<BodyId> overlapBox(const core::math::Vector3& center,
                                       const core::math::Vector3& halfExtents,
                                       const core::math::Quaternion& rotation) const {
            return overlapBoxIds(center, halfExtents, rotation);
        }
        // Cone query shape. A cone is approximated by three stacked boxes, and this returns that
        // union.
        std::vector<BodyId> overlapConeIds(const core::math::Vector3& apex,
                                           const core::math::Vector3& base, float radius) const;

        // Every hit along the ray, sorted near to far. Callers can filter the whole list to decide
        // what stops them — a shield, an enemy, a wall of the right ray type.
        // `moverIgnore` behaves as in capsuleCast: the mover's ground probe passes it so a
        // mover-transparent floor/rail is skipped; bullets pass null and hit everything.
        std::vector<RaycastHit> raycastAll(const core::math::Vector3& from, const core::math::Vector3& to,
                                           uint32_t layerMask = 0xFFFFFFFFu,
                                           const std::vector<BodyId>* moverIgnore = nullptr) const;

        // raycastAll's swept-SPHERE form — the script raycast's `sphere_cast_radius` parameter.
        // A ground check uses a wide sphere over a short span, not a line: the width finds a floor
        // under any part of the footprint, so a mesh seam, grate slot or platform edge never reads
        // as "airborne". A thin ray can miss at such spots and latch an airborne state.
        //
        // The *All* form, not the single-hit sphereCast, because the script binding filters hits
        // AFTER the cast (no owning unit / ignored unit / outside the slot mask / mover-transparent
        // on a "mover" ray) and returns the first survivor; a closest-hit sweep would answer nil
        // whenever the nearest contact is one of those.
        //
        // `radius` <= 0 degenerates to raycastAll: the binding parameter defaults to 0 when the
        // caller omits it — a zero-radius sphere IS the line. `layerMask`/`moverIgnore` behave
        // exactly as in raycastAll.
        std::vector<RaycastHit> sphereCastAll(const core::math::Vector3& from,
                                              const core::math::Vector3& to, float radius,
                                              uint32_t layerMask = 0xFFFFFFFFu,
                                              const std::vector<BodyId>* moverIgnore = nullptr) const;

    private:
        friend class PhysicsWorldJoltAccess;
        PhysicsWorld() = default;
        ~PhysicsWorld();
        PhysicsWorld(const PhysicsWorld&) = delete;
        PhysicsWorld& operator=(const PhysicsWorld&) = delete;

        bool m_ready = false;
        PhysicsWorldOptions m_options;
        // Bodies the character mover passes through (mover-transparent).
        std::unordered_set<BodyId> m_moverTransparent;
        // Bodies that carry whatever stands on them (standing-velocity flag).
        std::unordered_set<BodyId> m_givesStandingVelocity;
        // Bodies the mover may push (mover-force flag).
        std::unordered_set<BodyId> m_takesMoverForce;
        // Bodies that want contact-script callbacks. Read by the contact listener on Jolt's job
        // threads during step(); only mutated from the main thread outside step(), so no lock is
        // needed on the set itself.
        std::unordered_set<BodyId> m_collisionScriptBodies;
        // Bodies created as sensors (isTrigger). Kept on the Moving object layer so they generate
        // contacts against both moving and non-moving bodies without physical response.
        std::unordered_set<BodyId> m_triggerBodies;
        struct Impl;
        Impl* m_impl = nullptr;
    };
}

#endif
