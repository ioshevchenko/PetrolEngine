#pragma once

#include "Timer.hpp"
#include <algorithm>

namespace core {

    class ChildTimer : public Timer {
        float m_multiplier = 1.0f;
        bool m_paused = false;
        float m_maxStep = 0.0f;
        float m_minStep = 0.0f;

    public:
        ChildTimer() = default;

        [[nodiscard]] float multiplier() const { return m_multiplier; }
        [[nodiscard]] bool is_paused() const { return m_paused; }
        [[nodiscard]] float max_step() const { return m_maxStep; }
        [[nodiscard]] float min_step() const { return m_minStep; }

        void set_multiplier(float mult) { m_multiplier = mult; }
        void set_max_step(float step) { m_maxStep = step; }
        void set_min_step(float step) { m_minStep = step; }

        void pause() { m_paused = true; }
        void play() { m_paused = false; }

        void update(float dt) override {
            if (m_paused) {
                m_deltaTime = 0.0f;
                for (auto* child : m_children) {
                    child->update(0.0f);
                }
                return;
            }

            float scaled = dt * m_multiplier;

            if (m_maxStep > 0.0f)
                scaled = std::min(scaled, m_maxStep);
            if (m_minStep > 0.0f)
                scaled = std::max(scaled, m_minStep);

            m_deltaTime = scaled;
            m_time += scaled;

            for (auto* child : m_children) {
                child->update(scaled);
            }
        }
    };

}
