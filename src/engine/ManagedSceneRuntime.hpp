#pragma once

#include <cstdint>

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
        // Sensor enter/exit events drained right after PhysicsWorld::step().
        void (*triggerEvent)(void*, uint32_t, uint32_t, bool) = nullptr;
        // Neutral interaction query used by external runtimes (e.g. Diesel Lua bindings).
        bool (*tryInteract)(void*, float, float, float, float, float, float, float) = nullptr;
        // Neutral Scene.Instantiate / SceneInstance.Destroy bridge returning an opaque token.
        uint64_t (*instantiateScene)(void*, const char*, int32_t) = nullptr;
        bool (*destroySceneInstance)(void*, uint64_t) = nullptr;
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

        [[nodiscard]] bool hasTriggerSink() const { return m_hooks.triggerEvent != nullptr; }
        void dispatchTriggerEvent(uint32_t triggerBody, uint32_t otherBody, bool entered) {
            if (m_hooks.triggerEvent)
                m_hooks.triggerEvent(m_hooks.context, triggerBody, otherBody, entered);
        }

        [[nodiscard]] bool hasInteractSink() const { return m_hooks.tryInteract != nullptr; }
        bool interact(float ox, float oy, float oz, float dx, float dy, float dz, float maxDistance) {
            return m_hooks.tryInteract &&
                m_hooks.tryInteract(m_hooks.context, ox, oy, oz, dx, dy, dz, maxDistance);
        }

        [[nodiscard]] bool hasSceneInstanceSink() const {
            return m_hooks.instantiateScene && m_hooks.destroySceneInstance;
        }
        uint64_t instantiateManagedScene(const char* uri, int32_t uriLength) {
            if (!m_hooks.instantiateScene || !uri || uriLength <= 0) return 0;
            return m_hooks.instantiateScene(m_hooks.context, uri, uriLength);
        }
        bool destroyManagedScene(uint64_t token) {
            if (!m_hooks.destroySceneInstance || token == 0) return false;
            return m_hooks.destroySceneInstance(m_hooks.context, token);
        }

    private:
        ManagedSceneHooks m_hooks{};
        bool m_frameTicked = false;
    };

    ManagedSceneRuntimeRegistry& managedSceneRuntime();
}
