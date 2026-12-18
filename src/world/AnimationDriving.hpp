#pragma once

#include <string_view>

#include "core/Math/Quaternion.hpp"
#include "core/Math/Vector3.hpp"

namespace world {

// Unit:set_driving(mode) — who owns a unit's world transform this frame.
//
// One of three modes, stored as an int:
//   0 "animation"          — the ENGINE moves the unit by the root track each evaluated frame.
//   1 "script"             — Lua owns the position (movement():set_position). This is the spawn/init
//                            default.
//   2 "orientation_object" — the unit follows its orientation object; only accepted when the unit
//                            actually has one.
//
// Mode 0 is what makes a scripted act carry the character. The unit update differences the
// root object's world position across the animation evaluation, and while the mode is Animation
// feeds that difference straight into Unit:move() and the matching
// rotation difference into Unit:rotate_with(). Nothing in Lua sets a position during
// such an act: CopActionAct:update (copactionact.lua:1902-1911) calls set_driving("animation") once
// and from then on only MIRRORS the unit's transform back into the movement extension's cache, and
// restores set_driving("script") when the act ends (copactionact.lua:1584). So with mode 0 not
// implemented, every scripted act — an AI running to a marker before going down, a dive, a climb —
// plays on the spot.
enum class DrivingMode {
    Animation = 0,
    Script = 1,
    OrientationObject = 2,
};

// Lua passes the mode as a string. An unrecognized name leaves the mode untouched: the three names
// are compared and it simply falls through on no match.
[[nodiscard]] inline DrivingMode parseDrivingMode(std::string_view name, DrivingMode current) {
    if (name == "animation") return DrivingMode::Animation;
    if (name == "script") return DrivingMode::Script;
    if (name == "orientation_object") return DrivingMode::OrientationObject;
    return current;
}

// Unit:driving() string form (0 -> "animation", 1 -> "script",
// 2 -> "orientation_object", anything else -> "unknown").
[[nodiscard]] inline std::string_view drivingModeName(DrivingMode mode) {
    switch (mode) {
        case DrivingMode::Animation: return "animation";
        case DrivingMode::Script: return "script";
        case DrivingMode::OrientationObject: return "orientation_object";
    }
    return "unknown";
}

struct DrivenTransform {
    core::math::Vector3 position;
    core::math::Quaternion rotation;
};

// Fold one evaluated frame's root motion into a unit's world transform.
//
// `deltaPosition` is the WORLD-space displacement of this evaluation (cached position + d);
// AnimationController already applied the unit rotation to the body-frame root delta
// once, so it must NOT be rotated again here (that was a double rotation once the root yaw
// accumulated). `deltaRotation` = conj(before) * after of the animator root; the unit rotation is
// post-multiplied by it, the order GameObject::update applies move() and rotate_with() in. The root track is
// authored absolute, so only the difference may ever be applied. Any mode other than Animation leaves
// the transform exactly as it was.
[[nodiscard]] inline DrivenTransform applyAnimationDriving(DrivingMode mode,
                                                           const core::math::Vector3& position,
                                                           const core::math::Quaternion& rotation,
                                                           const core::math::Vector3& deltaPosition,
                                                           const core::math::Quaternion& deltaRotation) {
    if (mode != DrivingMode::Animation) return {position, rotation};
    return {position + deltaPosition, (rotation * deltaRotation).normalized()};
}

} // namespace world
