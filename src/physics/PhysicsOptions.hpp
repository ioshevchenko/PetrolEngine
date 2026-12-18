#ifndef PETROLENGINE_PHYSICSOPTIONS_HPP
#define PETROLENGINE_PHYSICSOPTIONS_HPP

#include <cstdint>
#include "core/Math/Vector3.hpp"

namespace physics {

    // World up-axis convention. Used to orient upright capsule shapes in world queries.
    enum class UpAxis : uint8_t { X, Y, Z };

    // Neutral world configuration. Defaults preserve the existing centimetre, Z-up profile:
    // gravity -981 cm/s^2 along Z, 100 length units per metre.
    struct PhysicsWorldOptions {
        core::math::Vector3 gravity{0.f, 0.f, -981.f};
        float unitsPerMetre = 100.f;
        UpAxis upAxis = UpAxis::Z;
    };

    // Neutral character-mover defaults. The initial values preserve the existing player profile;
    // a game/profile can supply its own values through CharacterMover's constructor.
    struct CharacterMoverOptions {
        core::math::Vector3 gravity{0.f, 0.f, -982.f};
        float radius = 30.f;
        float height = 165.f;
        float maxFloorAngleDegrees = 70.f;
        // Negative disables the second (hard) floor-angle threshold.
        float maxHardFloorAngleDegrees = -1.f;
        float restitution = 0.f;
        float pushForce = 0.f;
        float mass = 0.f;
        float damping = 0.f;
        float dampStanding = 0.f;
        core::math::Vector3 standingPull{0.f, 0.f, -100.f};

        float stepHeight = 40.f;
        float magnetizeDrop = 30.f;
        float restTolerance = 2.f;
        float landingProbeBelow = 4.f;
        float contactSkin = 1.1f;
        float ignoreBelow = 1.f;
        float startBackoff = 1.f;
        float seamNudge = 0.05f;
        float pushBias = 0.1f;
        float minDepenetrationDepth = 0.5f;
        int   depenetrationPasses = 4;
        int   slideIterations = 4;
        float maxLateralDrift = 30.f;
    };
}

#endif
