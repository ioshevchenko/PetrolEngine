#pragma once

#include "render/AnimationStateMachine.hpp"
#include "core/Math/Quaternion.hpp"
#include "core/Math/Vector3.hpp"

namespace world::animation {
    class AnimationController {
    public:
        render::AnimationStateMachine& machine() { return m_machine; }
        const render::AnimationStateMachine& machine() const { return m_machine; }
        // `unitRotation` = the unit's world rotation entering the step; the stored root delta is a WORLD
        // delta (body-frame delta rotated by it once). Default identity = body frame == world.
        // `evaluate` = false is an animation-LOD skipped frame: the state machine
        // still ticks, the animator only carries dt, the pose and the stored root delta are left
        // unchanged, and the frame counts toward the next evaluated delta's divisor.
        void update(float dt, bool evaluate = true,
                    const core::math::Quaternion& unitRotation = core::math::Quaternion::identity());
        const render::PoseFrame& pose() const { return m_pose; }
        core::math::Vector3 consumeDeltaPosition();
        core::math::Quaternion consumeDeltaRotation();
        // The root delta folded in by the most recent update(), in WORLD space (unit rotation applied).
        // Non-draining on purpose: GameObject::updateAnimation reads it every frame to drive a unit under
        // set_driving("animation"), and the original keeps the two readers independent — the unit
        // update applies the difference it just measured, while the Lua getter
        // get_animation_delta_position reads the accumulator fields separately. Draining
        // here would hand CopActionWalk a zero displacement and stall every act-walk instead.
        [[nodiscard]] const core::math::Vector3& lastTickDeltaPosition() const { return m_lastTickDeltaPos; }
        [[nodiscard]] const core::math::Quaternion& lastTickDeltaRotation() const { return m_lastTickDeltaRot; }
        // Lua get_animation_delta_position / _rotation: the stored delta divided by the number of
        // frames since the previous evaluation. The rotation is divided component-wise and NOT
        // renormalised, exactly like the original getter.
        // Equal to lastTickDelta* whenever no frame was skipped.
        [[nodiscard]] core::math::Vector3 averagedDeltaPosition() const;
        [[nodiscard]] core::math::Quaternion averagedDeltaRotation() const;
        [[nodiscard]] int deltaFrameCount() const { return m_deltaFrames; }

    private:
        render::AnimationStateMachine m_machine;
        render::PoseFrame m_pose;
        // Root-delta accumulator. Every update() adds this tick's root delta; the getter drains the
        // TOTAL displacement since its previous read. The original's count is normally one because
        // the
        // animation tick and Lua action update run once per frame. Returning a mean only diverges
        // when this port performs multiple animation ticks between reads: CopActionWalk divides the
        // drained displacement by the whole elapsed dt and therefore requires the total.
        // Position: component sum of (cur - prev) per tick.
        // Rotation: composed rotation d_n * ... * d_1 where d = inverse(prev)*cur (init identity);
        // averaging a composed rotation has no single original-confirmed form, so it is left as the
        // plain composed total (rotation callers in this port only check direction, not magnitude).
        core::math::Vector3 m_deltaPosSum{};
        core::math::Quaternion m_deltaRot = core::math::Quaternion::identity();
        // This tick's root delta alone (zeroed on a tick that produced none, including one that
        // had no root controller). See lastTickDeltaPosition().
        core::math::Vector3 m_lastTickDeltaPos{};
        core::math::Quaternion m_lastTickDeltaRot = core::math::Quaternion::identity();
        // Latched true once a full-body civilian state (<anim blend_set="all">) has played. Only then
        // does the controller retain a completed root sample across a following all_no_root loop —
        // civilian drop/tied poses. Generic Team AI never authors blend_set="all", so it stays
        // upright: an all_no_root loop with no root track leaves the root sample empty.
        bool m_retainRoot = false;
        // Frames since the previous evaluation, counting the current one (incremented on every
        // update before the LOD test), and the count stored with the last delta.
        int m_framesSinceEval = 0;
        int m_deltaFrames = 1;
    };
}
