#pragma once

#include "../AutoCreatedSingleton.hpp"
#include "Timer.hpp"
#include "ChildTimer.hpp"

#include <string>
#include <unordered_map>
#include <memory>
#include <chrono>
#include <vector>

namespace core {

    enum class TimerUpdatePolicy {
        Unscaled,
        Ramped,
    };

    class TimerManager : public AutoCreatedSingleton<TimerManager> {
        // Neutral default clocks: realtime advances with the raw frame delta, scaled with
        // ramp_multiplier applied. Named game clocks/timers are installed through the generic
        // registration API below.
        Timer m_realtime;
        ChildTimer m_scaled;

        struct RegisteredTimer {
            std::unique_ptr<Timer> timer;
            TimerUpdatePolicy policy = TimerUpdatePolicy::Ramped;
        };
        std::vector<RegisteredTimer> m_registeredTimers;
        std::unordered_map<std::string, Timer*> m_namedTimers;

        std::unordered_map<std::string, std::unique_ptr<ChildTimer>> m_customTimers;

        std::chrono::high_resolution_clock::time_point m_startTime;
        float m_rampMultiplier = 1.0f;

    public:
        TimerManager();

        // Neutral clocks.
        Timer& realtime() { return m_realtime; }
        ChildTimer& scaled() { return m_scaled; }

        // Compatibility accessors retained for existing runtime call sites.
        Timer& wall() { return m_realtime; }
        ChildTimer& game() { return m_scaled; }

        // Register a named timer owned and updated by this manager. Returns the existing timer
        // when the name is already registered.
        Timer& register_timer(const std::string& name, std::unique_ptr<Timer> timer,
                              TimerUpdatePolicy policy = TimerUpdatePolicy::Ramped);

        // Register a lookup alias to a timer updated by someone else (e.g. a core clock).
        void register_timer_alias(const std::string& name, Timer& timer);

        bool has_registered_timer(const std::string& name) const;

        // Get timer by name.
        Timer* timer(const std::string& name);

        // Create a custom child timer.
        ChildTimer* make_timer(const std::string& name);

        // Jump all timers by a delta.
        void jump(float dt);

        // Ramp multiplier.
        [[nodiscard]] float ramp_multiplier() const { return m_rampMultiplier; }
        void set_ramp_multiplier(float mult) { m_rampMultiplier = mult; }

        // Called each frame from Engine::update.
        void update(float dt);
    };

}
