#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <utility>

namespace core {
    using SessionId = uint64_t;

    // post() may be called by workers. Session changes and delivery belong to
    // the same main thread. A job must hand off only CPU data and native code.
    class MainThreadQueue {
    public:
        using Completion = std::function<void()>;

        SessionId openSession() {
            std::deque<Completion> discarded;
            SessionId id;
            {
                std::lock_guard lock(m_mutex);
                discarded.swap(m_pending);
                id = m_active = ++m_lastId;
            }
            return id;
        }

        void invalidateSession(SessionId id) {
            std::deque<Completion> discarded;
            {
                std::lock_guard lock(m_mutex);
                if (m_active != id) return;
                m_active = 0;
                discarded.swap(m_pending);
            }
        }

        void post(SessionId id, Completion completion) {
            std::lock_guard lock(m_mutex);
            if (id != 0 && id == m_active)
                m_pending.push_back(std::move(completion));
        }

        void pumpCompletions(SessionId id) {
            std::deque<Completion> ready;
            {
                std::lock_guard lock(m_mutex);
                if (id == 0 || id != m_active) return;
                ready.swap(m_pending);
            }
            // A callback can invalidate the session while this batch is being delivered.
            for (auto& completion : ready) {
                if (id != m_active) break;
                completion();
            }
        }

    private:
        std::mutex m_mutex;
        SessionId m_lastId = 0;
        SessionId m_active = 0;
        std::deque<Completion> m_pending;
    };
}
