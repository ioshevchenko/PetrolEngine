#ifndef PETROLENGINE_GAMEOBJECTLIFECYCLE_HPP
#define PETROLENGINE_GAMEOBJECTLIFECYCLE_HPP

class GameObject;

namespace world {
    // Teardown notifications emitted by core world. Runtime modules can observe them
    // through GameObjectLifecycleRegistry without core knowing about the runtime.
    enum class GameObjectLifecycleEvent {
        // Scene::deleteUnit: after markDead()/prepareForLogicalDeletion(), before the
        // unit is removed from UnitManager.
        LogicalDeletion,
        // GameObject::~GameObject: first thing in the destructor, before the object
        // drops its own registry/bookkeeping state.
        Destruction,
    };

    using GameObjectLifecycleHook = void (*)(void* context, GameObject* unit,
                                             GameObjectLifecycleEvent event);

    // Process-wide, runtime-installed teardown seam for GameObject. Install/uninstall
    // is owned by the runtime module (which passes its own context token); notices
    // are no-ops when no runtime is attached. Storage is intentionally immortal so
    // GameObjects can still notify during engine/static shutdown.
    class GameObjectLifecycleRegistry {
    public:
        static GameObjectLifecycleRegistry& instance();

        void install(GameObjectLifecycleHook hook, void* context = nullptr) {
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

        void notify(GameObject* unit, GameObjectLifecycleEvent event) const {
            if (m_hook) m_hook(m_context, unit, event);
        }

    private:
        GameObjectLifecycleHook m_hook = nullptr;
        void* m_context = nullptr;
    };

    inline GameObjectLifecycleRegistry& gameObjectLifecycle() {
        return GameObjectLifecycleRegistry::instance();
    }
}

#endif
