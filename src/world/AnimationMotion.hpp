#pragma once

#include <cmath>

#include "core/Math/Quaternion.hpp"
#include "core/Math/Vector3.hpp"

namespace world {

// Rigid-body velocity implied by the last sampled reference-node motion of a disabled body.
// Engine units: cm/s and rad/s (the port simulates in centimetres).
struct AnimationBodyVelocity {
    core::math::Vector3 linear;
    core::math::Vector3 angular;
    bool hasAngular = false;
};

// Bounds of the transfer: dt must exceed 1e-5s; angular velocity is only
// set when |w| < 0.9999 (~1.62 deg/frame), and uses the quaternion component formula
// omega = delta.xyz * (2 / dt) (no shortest-arc atan2, no hemisphere flip).
[[nodiscard]] inline bool computeAnimationBodyVelocity(const core::math::Vector3& prevPos,
                                                       const core::math::Quaternion& prevRot,
                                                       const core::math::Vector3& currPos,
                                                       const core::math::Quaternion& currRot,
                                                       float dt,
                                                       AnimationBodyVelocity& out) {
    out = {};
    if (!(dt > 1e-5f)) return false;
    out.linear = (currPos - prevPos) * (1.f / dt);
    core::math::Quaternion delta = (currRot * prevRot.inverse()).normalized();
    if (std::fabs(delta.w) < 0.9999f) {
        const float s = std::sqrt(delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
        if (s > 0.f) {
            out.angular = {delta.x * (2.f / dt), delta.y * (2.f / dt), delta.z * (2.f / dt)};
            out.hasAngular = true;
        }
    }
    return true;
}

// Per-body motion cache: current/previous world pose + saved frame dt. While a dynamic body has
// no physics actor (disabled ragdoll/debris parts), each frame shifts current -> previous and
// stores the reference node's current pose. Enabling the body transfers (current - previous)/dt.
struct AnimationMotionTracker {
    bool hasSample = false;
    core::math::Vector3 currentPos;
    core::math::Vector3 previousPos;
    core::math::Quaternion currentRot;
    core::math::Quaternion previousRot;
    float sampleDt = 0.f;

    // First sample is the baseline (previous == current, zero implied velocity); later samples
    // shift the old current into previous and store the new pose/dt.
    void sample(const core::math::Vector3& pos, const core::math::Quaternion& rot, float dt) {
        if (!hasSample) {
            currentPos = previousPos = pos;
            currentRot = previousRot = rot;
            sampleDt = dt > 0.f ? dt : 0.f;
            hasSample = true;
            return;
        }
        previousPos = currentPos;
        previousRot = currentRot;
        currentPos = pos;
        currentRot = rot;
        sampleDt = dt > 0.f ? dt : 0.f;
    }

    // Post-enable refresh: current pose becomes the live reference pose while previous and saved
    // dt are left untouched.
    void refreshCurrent(const core::math::Vector3& pos, const core::math::Quaternion& rot) {
        currentPos = pos;
        currentRot = rot;
    }

    [[nodiscard]] bool computeVelocity(AnimationBodyVelocity& out) const {
        if (!hasSample) {
            out = {};
            return false;
        }
        return computeAnimationBodyVelocity(previousPos, previousRot, currentPos, currentRot,
                                            sampleDt, out);
    }
};

} // namespace world
