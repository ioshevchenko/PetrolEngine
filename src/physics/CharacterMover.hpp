#ifndef PETROLENGINE_CHARACTERMOVER_HPP
#define PETROLENGINE_CHARACTERMOVER_HPP

#include <cmath>
#include <vector>
#include "core/Math/Vector3.hpp"
#include "PhysicsWorld.hpp"     // physics::BodyId
#include "PhysicsOptions.hpp"

namespace physics {

    // Player/character mover: a capsule that walks the static collision via ray queries. Position is
    // at the feet (unit origin); the camera sits feet + ~140. Callers set horizontal velocity +
    // gravity each frame; update() integrates gravity, resolves walls (capsule cast + slide) and
    // snaps to the ground. The walls are found by sweeping the mover's own capsule, not by a ray: a
    // ray from the centre would walk the character through anything its shoulders hit.
    class CharacterMover {
    public:
        // Defaults preserve the existing centimetre player profile; pass CharacterMoverOptions to
        // configure another profile without changing the solver.
        explicit CharacterMover(const CharacterMoverOptions& options = {});

        void setPosition(const core::math::Vector3& p) { m_pos = p; }
        [[nodiscard]] float height() const { return m_height; }
        [[nodiscard]] const core::math::Vector3& position() const { return m_pos; }

        // set_velocity copies all three floats verbatim — it filters nothing. Keeping the provided
        // z matters for callers that set zero velocity or apply a jump impulse.
        void setVelocity(const core::math::Vector3& v) { m_velocity = v; }
        [[nodiscard]] const core::math::Vector3& velocity() const { return m_velocity; }

        // Damping defaults are in CharacterMoverOptions. The solver integrates velocity through expf
        // with a different rule for each state:
        //   airborne: vel = exp(-damping*dt) * vel + dt*gravity
        //   standing: vel = (vel - standingPull)*exp(-damp_standing*dt) + standingPull
        // At 0 both exponentials are 1, so airborne degenerates to the plain Euler step and standing
        // leaves velocity alone.
        void setDamping(float d)       { m_damping = d > 0.f ? d : 0.f; }
        void setDampStanding(float d)  { m_dampStanding = d > 0.f ? d : 0.f; }
        [[nodiscard]] float damping() const      { return m_damping; }
        [[nodiscard]] float dampStanding() const { return m_dampStanding; }

        void setGravity(const core::math::Vector3& g) { m_gravity = g; }
        [[nodiscard]] const core::math::Vector3& gravity() const { return m_gravity; }

        // jump() only clears the standing flags and cancels any downward velocity. The upward
        // impulse is NOT here — callers issue setVelocity(jumpVelocity) immediately afterwards.
        void jump() {
            m_grounded = false;
            if (m_velocity.z < 0.f) m_velocity.z = 0.f;
        }

        // The velocity actually ACHIEVED last step, (pos - posAtLastStep)/dt. Callers rebuild their
        // planar velocity from this every frame and accelerate from it, so a zero here would pin the
        // character to a standstill floor — no acceleration and no walk/run difference at all.
        [[nodiscard]] const core::math::Vector3& sampledVelocity() const { return m_sampledVel; }

        // Forget the sampling baseline. Call after a teleport (and at spawn): the jump across the
        // level is not motion the character performed, and reporting it as velocity would hand the
        // caller a huge speed to accelerate from.
        void resetSampling() { m_prevSample = m_pos; m_sampledVel = {0, 0, 0}; }

        [[nodiscard]] bool standing() const { return m_grounded; }

        // The body we are standing ON (INVALID_BODY while airborne).
        [[nodiscard]] BodyId standingBody() const { return m_groundBody; }

        // The motion the support imparted last frame, (supportDelta)/dt. Derived from the standing
        // body's transform (gated on that body's standing-velocity flag), which is the observable
        // ground truth whether the platform is driven by velocity or by keyframes.
        [[nodiscard]] const core::math::Vector3& surfaceVelocity() const { return m_surfaceVel; }

        // Where a rise began and how long it has lasted. `riseTime` is seconds since the rise
        // started, 0 while grounded.
        [[nodiscard]] const core::math::Vector3& riseOrigin() const { return m_riseOrigin; }
        [[nodiscard]] float riseTime() const { return m_riseTime; }

        // Crouching is a CAPSULE SWAP, not a position change. The feet stay put and only the capsule
        // changes; keeping one fixed size made the character jolt down on crouch and up on standing.
        // Both dimensions move together because the authored data gives both.
        void setSize(float radius, float height) { m_radius = radius; m_height = height; }
        [[nodiscard]] float radius() const { return m_radius; }

        // max_floor_angle in DEGREES (the default profile's is 70). The solver compares surface
        // normals against the cosine, so store that.
        void setMaxFloorAngle(float degrees) {
            m_walkableNormalZ = std::cos(degrees * 3.14159265f / 180.f);
        }
        // max_hard_floor_angle, the SECOND threshold. Walkability is the max of the two cosines,
        // so the STRICTER (larger cosine, shallower angle) wins. 0 leaves only max_floor_angle
        // acting; the constructor leaves the hard threshold disabled by default.
        void setMaxHardFloorAngle(float degrees) {
            m_hardNormalZ = std::cos(degrees * 3.14159265f / 180.f);
        }

        // The threshold the solver actually tests against.
        [[nodiscard]] float walkableNormalZ() const {
            return m_hardNormalZ > m_walkableNormalZ ? m_hardNormalZ : m_walkableNormalZ;
        }
        // The max_floor_angle cosine on its own, without the hard-angle combination.
        [[nodiscard]] float maxFloorNormalZ() const { return m_walkableNormalZ; }

        // restitution is stored as its SQUARE ROOT, matching the authored-data convention: the
        // slide multiplies the into-surface component by the STORED value, so the reflection
        // coefficient is sqrt(restitution), not restitution. This representation keeps the number
        // in the data meaning the same thing here as there.
        void setRestitution(float r) {
            m_restitutionSqrt = r > 0.f ? std::sqrt(r) : 0.f;
        }
        [[nodiscard]] float restitution() const { return m_restitutionSqrt * m_restitutionSqrt; }

        // push_force: horizontal contacts push DYNAMIC bodies and report the contact. Bodies that
        // accept mover pushes are loaded as Dynamic, and Dynamic bodies live on the Moving layer,
        // which the mover's own collision queries exclude — so this is a push WITHOUT the mover
        // being blocked. 0 disables it.
        void setPushForce(float f) { m_pushForce = f > 0.f ? f : 0.f; }
        [[nodiscard]] float pushForce() const { return m_pushForce; }

        // Mover mass. The push is an IMPULSE of `mass * push_force * velocity` — a coefficient on
        // the mover's own momentum, not a velocity added to the prop. For scale: push_force 0.0005
        // with mass 80 is 4% of the mover's momentum, whereas adding 0.0005 to a velocity is nothing
        // at all.
        void setMass(float m) { m_mass = m > 0.f ? m : 0.f; }
        [[nodiscard]] float mass() const { return m_mass; }

        // Bodies this mover passes through, seeded by the caller with the owning unit's own bodies
        // so the sweep never snags on the character's own collision. Globally mover-transparent
        // bodies are handled by PhysicsWorld and need NOT be listed here.
        void setIgnoredBodies(std::vector<BodyId> ids) { m_ignoredBodies = std::move(ids); }
        [[nodiscard]] const std::vector<BodyId>& ignoredBodies() const { return m_ignoredBodies; }

        // Diagnostics: the body the horizontal sweep last stopped against this frame (INVALID_BODY if
        // the walk was unobstructed). The binding logs its owning unit + ray types under
        // PETROL_MOVER_DEBUG to identify a blocker the player expects to pass through.
        [[nodiscard]] BodyId lastBlocker() const { return m_lastBlocker; }

        // PETROL_MOVER_DEBUG only: dump what the mover believes it is standing on. Temporary —
        // paired with the [gndray] probes in WorldBinding while the float-above-the-floor is open.
        void moverGroundDebug(class PhysicsWorld& phys) const;
        void jumpClampDebug(class PhysicsWorld& phys, float rise, float allowed, BodyId body,
                            const core::math::Vector3& n) const;
        void groundedFlipDebug() const;
        void slopeMotionDebug(float dt) const;

        // PETROL_MOVER_DEBUG only: collideMove has four stages that may each move z (along-ground
        // sweep, ground probe, step-up, burial recovery). [gndz] shows only the RESULT, which is why
        // three separate fixtures reproducing the shape of the in-game bounce all came out clean —
        // the shape does not identify the stage. This prints the z after each stage on the frames
        // where z reverses, which does.
        // `body`/`count`/`secondZ` describe what the ground probe had to choose from: a walkable
        // count above one means two floors are stacked under the same (x, y), which is duplicated
        // level collision rather than a solver defect.
        void resolveStagesDebug(float z0, float zSweep, float zProbe, float zStep, int flags,
                                BodyId body, int count, float secondZ) const;

        // Advance one frame. VERTICAL ONLY: gravity, rise/fall, landing — plus the sampled-velocity
        // bookkeeping. The horizontal half is caller-driven: a caller sets a desired position every
        // frame and that arrives through collideMove(). Splitting them the way we do is only safe
        // because we then must not integrate velocity.xy here, or the walk would be applied twice.
        void update(float dt);

        // Collide-and-slide toward an absolute target (the walking path sets a desired position each
        // frame). Resolves walls (capsule cast + slide) and snaps to the floor, updates the internal
        // position, and returns the resolved position. update()/set_velocity is for air/jump.
        core::math::Vector3 collideMove(const core::math::Vector3& target);

    private:
        [[nodiscard]] float restOn(float groundZ) const { return groundZ + m_options.contactSkin; }

        core::math::Vector3 m_pos{0, 0, 0};
        core::math::Vector3 m_velocity{0, 0, 0};
        // Position at the end of the previous step, and the velocity derived from it.
        core::math::Vector3 m_prevSample{0, 0, 0};
        core::math::Vector3 m_sampledVel{0, 0, 0};
        core::math::Vector3 m_gravity{0, 0, -982.f};
        // Default capsule: radius 30, full height 165, max floor angle 70 degrees. A profile can
        // override these through setSize/setMaxFloorAngle etc.
        float m_radius = 30.f;
        float m_height = 165.f;
        float m_walkableNormalZ = 0.342f;   // cos 70 degrees
        // sqrt(restitution). 0 = no bounce; at 0 the reflection below degenerates to dropping the
        // into-surface component.
        float m_restitutionSqrt = 0.f;
        // The second, independent floor threshold. Defaults to 0 = "no opinion", so a mover whose
        // data declares only max_floor_angle behaves exactly as before.
        float m_hardNormalZ = 0.f;
        float m_pushForce = 0.f;
        float m_mass = 0.f;
        float m_damping = 0.f;
        float m_dampStanding = 0.f;
        bool  m_grounded = false;
        // Orientation of the surface we are standing on, +Z when flat and sign-corrected for the
        // inverted-winding meshes. Used to redirect the along-ground move onto the ground PLANE
        // before sweeping, which is what stops a slope from acting as a wall to a flat sweep.
        core::math::Vector3 m_groundNormal{0.f, 0.f, 1.f};
        // The body underfoot, and the rise bookkeeping.
        BodyId m_groundBody = INVALID_BODY;
        // Moving-platform carry: the support we were riding last frame and where it was, so this
        // frame's motion can be applied to us. INVALID_BODY whenever the support changed or was lost,
        // which is what stops a platform swap from teleporting the character.
        BodyId m_carryBody = INVALID_BODY;
        core::math::Vector3 m_carryPos{0, 0, 0};
        core::math::Quaternion m_carryRot;
        core::math::Vector3 m_surfaceVel{0, 0, 0};
        core::math::Vector3 m_riseOrigin{0, 0, 0};
        float m_riseTime = 0.f;
        bool  m_wasGrounded = false;
        std::vector<BodyId> m_ignoredBodies;
        BodyId m_lastBlocker = INVALID_BODY;
        // Solver tuning read by the free helpers; shape/velocity members above carry runtime state.
        CharacterMoverOptions m_options;
    };
}

#endif
