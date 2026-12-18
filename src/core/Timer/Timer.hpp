#pragma once

#include <vector>

namespace core {

    class Timer {
    protected:
        double m_time = 0.0;
        float m_deltaTime = 0.0f;
        std::vector<Timer*> m_children;

    public:
        Timer() = default;
        virtual ~Timer() = default;

        [[nodiscard]] double time() const { return m_time; }
        [[nodiscard]] float delta_time() const { return m_deltaTime; }

        virtual void reset() {
            m_time = 0.0;
            for (auto* child : m_children) {
                child->reset();
            }
        }

        virtual void update(float dt) {
            m_deltaTime = dt;
            m_time += dt;
            for (auto* child : m_children) {
                child->update(dt);
            }
        }

        void add_child(Timer* child) {
            m_children.push_back(child);
        }
    };

}
