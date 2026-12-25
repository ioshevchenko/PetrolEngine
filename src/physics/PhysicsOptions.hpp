#ifndef PETROLENGINE_PHYSICSOPTIONS_HPP
#define PETROLENGINE_PHYSICSOPTIONS_HPP

#include <cstdint>
#include "core/Math/Quaternion.hpp"
#include "core/Math/Vector3.hpp"

namespace physics {

    // World up-axis convention. Used to orient upright capsule shapes in world queries.
    enum class UpAxis : uint8_t { X, Y, Z };

    // How a character sweep treats triangle-mesh back faces. Mirrors Jolt's EBackFaceMode without
    // exposing Jolt through the public physics header.
    enum class BackFaceMode : uint8_t { IgnoreBackFaces, CollideWithBackFaces };
    using CharacterBackFaceMode = BackFaceMode;

    // Neutral world configuration. Defaults preserve the existing centimetre, Z-up profile:
    // gravity -981 cm/s^2 along Z, 100 length units per metre.
    struct PhysicsWorldOptions {
        core::math::Vector3 gravity{0.f, 0.f, -981.f};
        float unitsPerMetre = 100.f;
        UpAxis upAxis = UpAxis::Z;
    };

    // Neutral character-controller configuration. All lengths are in world (simulation) units;
    // values left at their sentinel (< 0) are derived from metre-based defaults scaled by
    // PhysicsWorld::unitsPerMetre().
    struct CharacterControllerOptions {
        float radius = 30.f;
        float height = 165.f;
        float maxFloorAngleDegrees = 70.f;
        // Second (hard) floor-angle threshold. Negative disables it; when enabled the stricter
        // threshold (larger cosine) is the effective walkability limit.
        float maxHardFloorAngleDegrees = -1.f;
        float restitution = 0.f;
        BackFaceMode backFaceMode = BackFaceMode::CollideWithBackFaces;

        // Legacy tolerance/step fields retained for source compatibility. The kinematic mover
        // uses the Diesel constants directly: 1.0 cm sweep backoff, 1.1 cm resting skin and a
        // 0.5 m stick-to-floor probe.
        float predictiveContactDistance = -1.f;
        float collisionTolerance = -1.f;
        float characterPadding = -1.f;

        // Uphill slope speed tradeoff. The grounded slope redistribution scales horizontal travel
        // by sqrt(h^2 / (h^2 + rise^2 * uphillCost^2)); the player profile declares 0.2, which
        // keeps almost all horizontal speed on stairs/ramps.
        float uphillCost = 0.2f;
        bool highQuality = false;
        // Stiff movers keep their caller-supplied velocity and always use the multi-plane
        // horizontal solver once above the direct-move threshold.
        bool stiff = false;

        // ExtendedUpdateSettings-compatible lengths. Negative means "use the scaled default":
        // stick 0.5 m; the stair step-up fields are retained for source compatibility only.
        float stickToFloorStepDown = -1.f;
        float walkStairsStepUp = -1.f;
        float walkStairsMinStepForward = -1.f;
        float walkStairsStepForwardTest = -1.f;
        float walkStairsStepDownExtra = -1.f;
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
