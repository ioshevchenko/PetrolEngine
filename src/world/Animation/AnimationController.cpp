#include "world/Animation/AnimationController.hpp"
#include <algorithm>
#include <cmath>

namespace world::animation {
    void AnimationController::update(float dt, bool evaluate, const core::math::Quaternion& unitRotation) {
        ++m_framesSinceEval;
        m_machine.update(dt, evaluate);
        if (!evaluate) return;
        // Data-driven civilian full-body root policy: latch once a state authored blend_set="all".
        if (m_machine.currentStateAuthorsFullBodyRoot()) m_retainRoot = true;
        render::PoseFrame frame;
        m_machine.evaluateFrame(frame);
        // Only a latched civilian full-body controller keeps the completed root sample alive through
        // an all_no_root loop; a generic controller lets the empty root ride, staying upright.
        if (!frame.root.hasPosition && m_retainRoot && m_pose.root.hasPosition) {
            frame.root.px = m_pose.root.px; frame.root.py = m_pose.root.py; frame.root.pz = m_pose.root.pz;
            frame.root.hasPosition = true;
        }
        if (!frame.root.hasRotation && m_retainRoot && m_pose.root.hasRotation) {
            frame.root.qx = m_pose.root.qx; frame.root.qy = m_pose.root.qy;
            frame.root.qz = m_pose.root.qz; frame.root.qw = m_pose.root.qw;
            frame.root.hasRotation = true;
        }
        m_pose = std::move(frame);

        // Root delta: measured by the machine's DELTA composite as the change of the animator root
        // across this animator step — position difference and dRot = conj(before) * after. The offset
        // matrix keeps the clip continuous across loop wraps, so no plausibility guards exist here.
        // The measured delta is stored only when dt > 0, so a zero-dt tick leaves the last delta
        // readable.
        const bool storeDelta = dt > 0.f;
        if (!storeDelta) return;
        m_lastTickDeltaPos = {};
        m_lastTickDeltaRot = core::math::Quaternion::identity();
        m_deltaFrames = m_framesSinceEval;
        m_framesSinceEval = 0;
        const render::RootDeltaSample& d = m_pose.rootDelta;
        if (!d.valid) return;
        // The machine reports the delta in the body frame; the unit consumes a WORLD delta (cached
        // position + d, and the Lua getter returns the same value), so the unit rotation entering
        // the step is applied exactly once, here.
        m_lastTickDeltaPos = unitRotation.rotate(core::math::Vector3(
            static_cast<float>(d.dx), static_cast<float>(d.dy), static_cast<float>(d.dz)));
        m_deltaPosSum = m_deltaPosSum + m_lastTickDeltaPos;
        m_lastTickDeltaRot = core::math::Quaternion(static_cast<float>(d.qx), static_cast<float>(d.qy),
                                                    static_cast<float>(d.qz), static_cast<float>(d.qw));
        m_deltaRot = m_lastTickDeltaRot * m_deltaRot;   // compose: newest delta on the left
    }

    core::math::Vector3 AnimationController::averagedDeltaPosition() const {
        if (m_deltaFrames <= 0) return m_lastTickDeltaPos;
        const float inv = 1.f / static_cast<float>(m_deltaFrames);
        return {m_lastTickDeltaPos.x * inv, m_lastTickDeltaPos.y * inv, m_lastTickDeltaPos.z * inv};
    }

    core::math::Quaternion AnimationController::averagedDeltaRotation() const {
        if (m_deltaFrames <= 0) return m_lastTickDeltaRot;
        const float inv = 1.f / static_cast<float>(m_deltaFrames);
        return {m_lastTickDeltaRot.x * inv, m_lastTickDeltaRot.y * inv,
                m_lastTickDeltaRot.z * inv, m_lastTickDeltaRot.w * inv};
    }

    core::math::Vector3 AnimationController::consumeDeltaPosition() {
        const core::math::Vector3 sum = m_deltaPosSum;
        m_deltaPosSum = {};
        return sum;
    }

    core::math::Quaternion AnimationController::consumeDeltaRotation() {
        // Composed total rotation since the last read (identity when nothing rotated), then reset.
        const core::math::Quaternion total = m_deltaRot.normalized();
        m_deltaRot = core::math::Quaternion::identity();
        return total;
    }
}
