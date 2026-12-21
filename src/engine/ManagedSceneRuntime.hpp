#pragma once

namespace core {
    // Process-wide seam between the engine frame loop and the managed scene runtime
    // (SceneInstance components + Schedule timers). The C# runtime module installs these
    // hooks once when Petrol.Api is loaded; Engine drives them regardless of the active
    // IGameRuntime so managed scene logic also works over C++ runtimes (for example Diesel).
    struct ManagedSceneHooks {
        void* context = nullptr;
        void (*fixedUpdate)(void*, float) = nullptr;
        void (*update)(void*, float) = nullptr;
        void (*lateUpdate)(void*, float) = nullptr;
        // Invoked at the end of a frame when no runtime/overlay drove any managed phase.
        void (*frameFallback)(void*, float) = nullptr;
        void (*resetSession)(void*) = nullptr;
        void (*shutdown)(void*) = nullptr;
    };

    class ManagedSceneRuntimeRegistry {
    public:
        static ManagedSceneRuntimeRegistry& instance();

        void install(const ManagedSceneHooks& hooks) { m_hooks = hooks; }
        void uninstall(void* context) {
            if (m_hooks.context == context) m_hooks = {};
        }
        [[nodiscard]] bool installed() const { return m_hooks.context != nullptr; }

        void beginFrame() { m_frameTicked = false; }

        void fixedUpdate(float dt) {
            m_frameTicked = true;
            if (m_hooks.fixedUpdate) m_hooks.fixedUpdate(m_hooks.context, dt);
        }

        void update(float dt) {
            m_frameTicked = true;
            if (m_hooks.update) m_hooks.update(m_hooks.context, dt);
        }

        void lateUpdate(float dt) {
            m_frameTicked = true;
            if (m_hooks.lateUpdate) m_hooks.lateUpdate(m_hooks.context, dt);
        }

        void finishFrame(float dt) {
            if (!m_frameTicked && m_hooks.frameFallback)
                m_hooks.frameFallback(m_hooks.context, dt);
            m_frameTicked = false;
        }

        void resetSession() {
            if (m_hooks.resetSession) m_hooks.resetSession(m_hooks.context);
        }

        void shutdown() {
            if (m_hooks.shutdown) m_hooks.shutdown(m_hooks.context);
        }

    private:
        ManagedSceneHooks m_hooks{};
        bool m_frameTicked = false;
    };

    ManagedSceneRuntimeRegistry& managedSceneRuntime();
}
