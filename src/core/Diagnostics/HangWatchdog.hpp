#ifndef PETROLENGINE_HANGWATCHDOG_HPP
#define PETROLENGINE_HANGWATCHDOG_HPP

#include <atomic>
#include <functional>
#include <mutex>
#include <thread>

namespace core::diag {

    // Frame-progress watchdog: the main thread calls tick() once per frame, a background
    // thread notices when the ticks stop and reports where the main thread is stuck.
    //
    // Motivation: a hard freeze (the game stops responding entirely) produces no log line
    // by definition — whatever loops or blocks never gets far enough to print. The only way
    // to place it is to sample the stalled thread from outside, which is what this does:
    // a symbolized native stack, plus a Lua traceback via the script probe when the stall
    // is inside the interpreter rather than in native code.
    class HangWatchdog {
    public:
        static HangWatchdog& instance();

        // stallMs: how long without a tick() counts as a hang. Re-reports on that same
        // period while the stall lasts, so a slow-but-moving load looks different from a
        // true deadlock (identical stacks vs. advancing ones).
        void start(unsigned stallMs = 5000);
        void stop();

        // Main thread, once per frame.
        void tick();

        // Arms a probe fired by the watchdog when a stall is detected. Scripting installs a
        // Lua debug hook here: the hook runs on the STALLED thread and prints its traceback,
        // which the native stack cannot recover from inside the interpreter loop.
        void setScriptProbe(std::function<void()> probe);

    private:
        HangWatchdog() = default;
        ~HangWatchdog();
        HangWatchdog(const HangWatchdog&) = delete;
        HangWatchdog& operator=(const HangWatchdog&) = delete;

        void run(unsigned stallMs);
        void reportStall(unsigned long long stalledMs);

        std::thread m_thread;
        std::atomic<bool> m_running{false};
        std::atomic<unsigned long long> m_lastTickMs{0};
        std::atomic<bool> m_stallReported{false};
        std::atomic<int> m_reportCount{0};
        void* m_mainThread = nullptr; // duplicated handle of the ticking thread
        std::mutex m_probeMutex;
        std::function<void()> m_scriptProbe;
    };
}

#endif
