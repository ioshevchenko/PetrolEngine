#ifndef PETROLENGINE_CHARACTERCONTROLLER_HPP
#define PETROLENGINE_CHARACTERCONTROLLER_HPP

#include <cstdint>
#include <memory>
#include <vector>

#include "core/Math/Quaternion.hpp"
#include "core/Math/Vector3.hpp"
#include "PhysicsOptions.hpp"
#include "PhysicsWorld.hpp"

namespace physics {

    // One contact recorded during the last CharacterController::step(). `normal` points out of the
    // surface and towards the character (Jolt's contact normal convention).
    struct CharacterContact {
        core::math::Vector3 normal;
        core::math::Vector3 point;
        BodyId body = INVALID_BODY;
    };

    // Neutral kinematic capsule controller. Public header is Jolt-free; the implementation lives
    // in CharacterController.cpp behind a pimpl. It uses backoff/skin sweeps, a resting gap above
    // surfaces, grounded slope redistribution and separate along-ground/vertical moves with
    // multi-plane sliding. Position is at the feet (shape bottom at local origin), on the
    // configured world up axis.
    class CharacterController {
    public:
        explicit CharacterController(const CharacterControllerOptions& options = {});
        ~CharacterController();

        CharacterController(const CharacterController& other);
        CharacterController& operator=(const CharacterController& other);
        CharacterController(CharacterController&& other) noexcept;
        CharacterController& operator=(CharacterController&& other) noexcept;

        // Feet-origin position in world units.
        void setPosition(const core::math::Vector3& p);
        [[nodiscard]] const core::math::Vector3& position() const;

        // Full 3D velocity in world units per second. setVelocity stores it verbatim.
        void setVelocity(const core::math::Vector3& v);
        [[nodiscard]] const core::math::Vector3& velocity() const;

        // Character facing. Carried by rotating supports while grounded and moving downward, then
        // clamped to pure yaw (pitch/roll stripped) at the end of every step.
        void setOrientation(const core::math::Quaternion& orientation);
        [[nodiscard]] const core::math::Quaternion& orientation() const;

        // Swap the capsule shape while keeping the feet where they are. Returns false if the new
        // shape would penetrate the world too deeply (e.g. standing up under a low ceiling); in
        // that case the old shape/size is preserved.
        bool setSize(float radius, float height);
        [[nodiscard]] float radius() const;
        [[nodiscard]] float height() const;

        // Maximum walkable slope angle in degrees.
        void setMaxFloorAngleDegrees(float degrees);
        [[nodiscard]] float maxFloorAngleDegrees() const;

        // Second/hard floor threshold (negative disables). Effective walkability uses
        // max(cos(maxFloorAngleDegrees), cos(maxHardFloorAngleDegrees)).
        void setMaxHardFloorAngleDegrees(float degrees);
        [[nodiscard]] float maxHardFloorAngleDegrees() const;

        // Stored internally as sqrt(restitution).
        void setRestitution(float restitution);
        [[nodiscard]] float restitution() const;

        // Ground slope speed scale and high-quality solver settings (iteration caps, dual
        // vertical cast, penetration cadence, direct-move threshold).
        void setUphillCost(float cost);
        [[nodiscard]] float uphillCost() const;
        void setHighQuality(bool highQuality);
        [[nodiscard]] bool highQuality() const;
        void setStiff(bool stiff);
        [[nodiscard]] bool stiff() const;
        // Observe-only uphill cost accumulator: walkable accepted sweeps decay by dt toward 0
        // (with a snap to 1 when above 1+dt), steep contacts grow by 2*dt. It does not gate
        // walkability.
        [[nodiscard]] float accumulatedUphillCost() const;

        // Bodies this controller ignores (the owning character's own collision, etc). Global
        // mover-transparent bodies are handled by PhysicsWorld automatically.
        void setIgnoredBodies(std::vector<BodyId> ids);
        [[nodiscard]] const std::vector<BodyId>& ignoredBodies() const;

        // Bitmask of ObjectLayer bits to collide with (bit 0 = NonMoving/static, bit 1 = Moving).
        void setCollisionMask(uint32_t mask);
        [[nodiscard]] uint32_t collisionMask() const;

        // Triangle-mesh back-face handling. Defaults to CollideWithBackFaces for compatibility with
        // level meshes authored with inverted render winding.
        void setBackFaceMode(BackFaceMode mode);
        [[nodiscard]] BackFaceMode backFaceMode() const;

        // Enable or disable the overlap depenetration pass. Enabled by default.
        void setDepenetrationEnabled(bool enabled);
        [[nodiscard]] bool depenetrationEnabled() const;

        // Advance one frame. The controller integrates gravity/desired velocity, resolves the
        // along-ground sweep (with stair-nosing roll and slope redistribution) and then the
        // vertical sweep/support probe. `desiredVelocity` is the commanded velocity for this step
        // (horizontal input plus any jump impulse).
        void step(float dt, const core::math::Vector3& desiredVelocity,
                  const core::math::Vector3& gravity);

        // Snap feet back to ground within stickToFloorStepDown (used after cresting a ramp without jumping).
        bool stickToFloor();

        // OnGround only (not OnSteepGround).
        [[nodiscard]] bool grounded() const;
        // Body underfoot while grounded; INVALID_BODY otherwise.
        [[nodiscard]] BodyId groundBody() const;
        // World-space ground normal; world up when not grounded.
        [[nodiscard]] const core::math::Vector3& groundNormal() const;
        // Motion imparted by the support this frame (world units/s). Only non-zero for bodies
        // flagged with PhysicsWorld::setBodyGivesStandingVelocity.
        [[nodiscard]] const core::math::Vector3& surfaceVelocity() const;
        // Angular velocity of the support body (rad/s). Only non-zero for bodies flagged with
        // PhysicsWorld::setBodyGivesStandingVelocity.
        [[nodiscard]] const core::math::Vector3& surfaceAngularVelocity() const;

        // Contacts recorded by the last step (surfaces normals towards the character).
        [[nodiscard]] const std::vector<CharacterContact>& contacts() const;

        [[nodiscard]] const CharacterControllerOptions& options() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

} // namespace physics

#endif
