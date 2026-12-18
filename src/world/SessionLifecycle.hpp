#ifndef PETROLENGINE_SESSIONLIFECYCLE_HPP
#define PETROLENGINE_SESSIONLIFECYCLE_HPP

namespace world {
    using SessionResetHook = void (*)(void* context);

    // Process-wide, runtime-installed hook for session teardown (after core unloads its units,
    // before overlays reset). Install/uninstall is owned by the runtime module (which passes its
    // own context token); notices are no-ops when no runtime is attached. Storage is intentionally
    // immortal so teardown can still notify during engine/static shutdown.
    class SessionLifecycleRegistry {
    public:
        static SessionLifecycleRegistry& instance();

        void install(SessionResetHook hook, void* context = nullptr) {
            m_hook = hook;
            m_context = context;
        }

        // Clears the hook only if it belongs to `context`, so teardown of an older
        // runtime instance cannot detach a hook installed by a newer one.
        void uninstall(void* context) {
            if (m_context == context) {
                m_hook = nullptr;
                m_context = nullptr;
            }
        }

        [[nodiscard]] bool installed() const { return m_hook != nullptr; }

        void notifyReset() const {
            if (m_hook) m_hook(m_context);
        }

    private:
        SessionResetHook m_hook = nullptr;
        void* m_context = nullptr;
    };

    inline SessionLifecycleRegistry& sessionLifecycle() {
        return SessionLifecycleRegistry::instance();
    }
}

#endif
