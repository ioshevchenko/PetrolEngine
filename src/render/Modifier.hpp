#ifndef PETROLENGINE_MODIFIER_HPP
#define PETROLENGINE_MODIFIER_HPP

// Animator modifiers: the parsed `<modifier type="ik">` definition, the persistent per-machine
// instance the Lua `machine:get_modifier()` hands out (fade weight + script rotator/positioner
// targets) and the one-shot enable/disable record.
//
// Also holds the Mirror modifier definition (`type="mirror"`, `kind` below) and drives the position
// solve through `hasPositioner` / `setTargetPosition`. Out of scope (no shipped user): the
// lock/animation positioner and rotator types.

#include <cfloat>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include "FadeRecord.hpp"
#include "animation/AnimationAssets.hpp"
#include "core/Math/Quaternion.hpp"
#include "core/Math/Vector3.hpp"

namespace render {

using animation::IkBoneWeight;
using animation::IkModifier;
using animation::MirrorPair;

// Persistent modifier object. Created lazily per name by the
// machine and kept for its lifetime: set_target_* values persist until the next setter.
class ModifierInstance {
public:
    static constexpr float kDefaultBlend = -FLT_MAX;   // "use the definition's default" marker
    enum class RotatorMode { Quaternion = 0, Axis = 1, LookAt = 2 };

    ModifierInstance(std::shared_ptr<const std::vector<IkModifier>> owner, const IkModifier* def)
        : m_owner(std::move(owner)), m_def(def) {}

    [[nodiscard]] const IkModifier* def() const { return m_def; }
    // machine:get_modifier(..):blend() - the CURRENT fade weight.
    [[nodiscard]] float blend() const { return m_fade.current; }
    [[nodiscard]] const FadeRecord& fade() const { return m_fade; }
    void advanceFade(float dt) { m_fade.update(dt); }

    // Fade-in: default (1-current)*blend_in; ALWAYS restarts from current.
    void fadeIn(float t) {
        if (t == kDefaultBlend) t = (1.f - m_fade.current) * (m_def ? m_def->blendIn : 0.f);
        m_fade.start = m_fade.current;
        m_fade.target = 1.f;
        m_fade.dur = t;
        m_fade.elapsed = 0.f;
        if (t == 0.f) m_fade.current = m_fade.start = 1.f;
    }
    // Fade-out: default current*blend_out; never extends a fade-out in progress.
    void fadeOut(float t) {
        if (t == kDefaultBlend) t = m_fade.current * (m_def ? m_def->blendOut : 0.f);
        m_fade.startTo(0.f, t);
    }
    // The animator pass removes an instance once it rests at 0.
    [[nodiscard]] bool finished() const { return m_fade.target == 0.f && m_fade.current == 0.f; }

    // ---- script rotator (ScriptRotatorInstance). Starts in mode 0 with the IDENTITY world
    // rotation (no synthetic forward target) ----
    void setTargetRotation(const core::math::Quaternion& q) { m_mode = RotatorMode::Quaternion; m_quat = q; }
    // set_target_x|y|z(dir): mode 1, dir normalised at set time (|v| < 1e-4 -> zero).
    void setTargetAxis(int axis, const core::math::Vector3& v) {
        m_mode = RotatorMode::Axis;
        m_axis = axis;
        const float len = v.length();
        m_dir = len < 1e-4f ? core::math::Vector3(0.f, 0.f, 0.f)
                            : core::math::Vector3(v.x / len, v.y / len, v.z / len);
    }
    // set_target_*_look_at(p): mode 2. TODO: bind the *_look_at Lua wrappers (not used by shipped Lua).
    void setTargetLookAt(int axis, const core::math::Vector3& p) { m_mode = RotatorMode::LookAt; m_axis = axis; m_look = p; }
    // set_target_position: the script positioner target (world space), initially the world origin.
    void setTargetPosition(const core::math::Vector3& p) { m_position = p; }
    [[nodiscard]] const core::math::Vector3& targetPosition() const { return m_position; }
    [[nodiscard]] RotatorMode rotatorMode() const { return m_mode; }

    // getTarget: the rotation the end effector is asked to reach, evaluated from its
    // current world rotation `endRot` / position `endPos`.
    [[nodiscard]] core::math::Quaternion resolveTarget(const core::math::Vector3& endPos,
                                                       const core::math::Quaternion& endRot) const {
        using core::math::Vector3;
        using core::math::Quaternion;
        if (m_mode == RotatorMode::Quaternion) return m_quat;
        Vector3 d = m_dir;
        if (m_mode == RotatorMode::LookAt) {
            const Vector3 v = m_look - endPos;
            const float len = v.length();
            d = len < 1e-4f ? Vector3(0.f, 0.f, 0.f) : Vector3(v.x / len, v.y / len, v.z / len);
        }
        // a = row k of the end rotation matrix = the end bone's local axis k in world space.
        const Vector3 a = m_axis == 0 ? endRot.xAxis() : m_axis == 1 ? endRot.yAxis() : endRot.zAxis();
        if (std::fabs(a.x - d.x) <= 1e-5f && std::fabs(a.y - d.y) <= 1e-5f && std::fabs(a.z - d.z) <= 1e-5f)
            return endRot;
        const Vector3 c = a.cross(d);
        const float s = c.length();
        float angle = std::asin(std::fmin(s, 1.f));
        if (a.dot(d) < 0.f) angle = 3.14159265358979323846f - angle;
        const Vector3 axis = s < 1e-4f ? Vector3(0.f, 0.f, 0.f) : Vector3(c.x / s, c.y / s, c.z / s);
        // Zero axis (parallel/antiparallel): quat(axis, angle) with axis 0 is (0,0,0,cos).
        const float h = angle * 0.5f, sh = std::sin(h);
        return Quaternion(axis.x * sh, axis.y * sh, axis.z * sh, std::cos(h)) * endRot;
    }

private:
    std::shared_ptr<const std::vector<IkModifier>> m_owner;   // keeps `m_def` alive
    const IkModifier* m_def = nullptr;
    FadeRecord m_fade = FadeRecord::at(0.f);
    RotatorMode m_mode = RotatorMode::Quaternion;
    core::math::Quaternion m_quat{0.f, 0.f, 0.f, 1.f};
    core::math::Vector3 m_dir{0.f, 0.f, 0.f};
    core::math::Vector3 m_look{0.f, 0.f, 0.f};
    core::math::Vector3 m_position{0.f, 0.f, 0.f};
    int m_axis = 0;
};

// Machine-side record per modifier name: lazily created.
struct ModifierRecord {
    enum Mode : int { Forbid = 0, Allow = 1, Force = 2 };
    std::shared_ptr<ModifierInstance> instance;
    int mode = Allow;
    int allowCount = 0;        // reference count raised by states' <modifier> (none in shipped data)
    float blend = 0.f;         // one-shot blend time (set_modifier_blend)
    bool hasBlend = false;
    bool active = false;
    [[nodiscard]] bool wanted() const { return mode == Force || (mode == Allow && allowCount > 0); }
};

} // namespace render

#endif
