#include "TimerManager.hpp"

namespace core {

    TimerManager::TimerManager()
        : m_startTime(std::chrono::high_resolution_clock::now()) {
    }

    Timer& TimerManager::register_timer(const std::string& name, std::unique_ptr<Timer> timer,
                                        TimerUpdatePolicy policy) {
        auto it = m_namedTimers.find(name);
        if (it != m_namedTimers.end())
            return *it->second;

        auto* ptr = timer.get();
        m_namedTimers.emplace(name, ptr);
        m_registeredTimers.push_back(RegisteredTimer{std::move(timer), policy});
        return *ptr;
    }

    void TimerManager::register_timer_alias(const std::string& name, Timer& timer) {
        m_namedTimers.insert_or_assign(name, &timer);
    }

    bool TimerManager::has_registered_timer(const std::string& name) const {
        return m_namedTimers.find(name) != m_namedTimers.end();
    }

    Timer* TimerManager::timer(const std::string& name) {
        auto it = m_namedTimers.find(name);
        if (it != m_namedTimers.end())
            return it->second;

        auto customIt = m_customTimers.find(name);
        if (customIt != m_customTimers.end())
            return customIt->second.get();

        return nullptr;
    }

    ChildTimer* TimerManager::make_timer(const std::string& name) {
        auto it = m_customTimers.find(name);
        if (it != m_customTimers.end())
            return it->second.get();

        auto timer = std::make_unique<ChildTimer>();
        auto* ptr = timer.get();
        m_customTimers[name] = std::move(timer);
        return ptr;
    }

    void TimerManager::jump(float dt) {
        m_realtime.update(dt);
        m_scaled.update(dt);
        for (auto& entry : m_registeredTimers) {
            entry.timer->update(dt);
        }
        for (auto& [name, timer] : m_customTimers) {
            timer->update(dt);
        }
    }

    void TimerManager::update(float dt) {
        float ramped = dt * m_rampMultiplier;

        // Realtime clock always ticks with real dt (unscaled).
        m_realtime.update(dt);
        // Scaled clock ticks with ramped dt.
        m_scaled.update(ramped);

        for (auto& entry : m_registeredTimers) {
            entry.timer->update(entry.policy == TimerUpdatePolicy::Unscaled ? dt : ramped);
        }

        for (auto& [name, timer] : m_customTimers) {
            timer->update(ramped);
        }
    }

}
