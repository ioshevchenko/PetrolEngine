#ifndef PETROLENGINE_OBJECTMEMBERSHIP_HPP
#define PETROLENGINE_OBJECTMEMBERSHIP_HPP

#include <cstdint>

class GameObject;

namespace core {
    class Scene;
}

namespace world {
    // Neutral object-membership/category seam. Core world stores no game-specific
    // membership state or policy vocabulary; an active game runtime installs one
    // provider that answers category queries and receives lifecycle/update notices.
    //
    // The hook table is intentionally function-pointer based (like the GameObject
    // lifecycle seam) so the core does not depend on any runtime module type.
    struct ObjectMembershipHooks {
        // Does `unit` belong to at least one category bit selected by `mask`?
        bool (*matches)(void* context, const GameObject* unit, uint64_t mask) = nullptr;
        // Opaque category index for diagnostics (-1 = unclassified).
        int32_t (*categoryOf)(void* context, const GameObject* unit) = nullptr;
        // Apply an asset descriptor's initial category index before registration.
        void (*applyInitialCategory)(void* context, GameObject* unit, int32_t category) = nullptr;
        // UnitManager membership lifecycle.
        void (*unitAdded)(void* context, GameObject* unit) = nullptr;
        void (*unitRemoved)(void* context, GameObject* unit) = nullptr;
        // The unit's enable/live state changed; refresh ordered membership.
        void (*unitStateChanged)(void* context, GameObject* unit) = nullptr;
        void (*unitsCleared)(void* context) = nullptr;
        // GameObject destruction (last owner dropped); release pointer-keyed state.
        void (*unitDestroyed)(void* context, GameObject* unit) = nullptr;
        // Per-frame policy evaluation, called at the end of Scene::update with the
        // scene's shared simulation clock.
        void (*sceneUpdated)(void* context, core::Scene& scene, float nowSeconds) = nullptr;
        void* context = nullptr;
    };

    class ObjectMembershipRegistry {
    public:
        static ObjectMembershipRegistry& instance();

        void install(const ObjectMembershipHooks& hooks, void* context) {
            m_hooks = hooks;
            m_hooks.context = context;
            m_installed = true;
        }

        void uninstall(void* context) {
            if (m_installed && m_hooks.context == context) {
                m_installed = false;
                m_hooks = {};
            }
        }

        [[nodiscard]] bool installed() const { return m_installed; }

        bool matches(const GameObject* unit, uint64_t mask) const {
            if (!m_installed || !m_hooks.matches || !unit) return false;
            return m_hooks.matches(m_hooks.context, unit, mask);
        }

        int32_t categoryOf(const GameObject* unit) const {
            if (!m_installed || !m_hooks.categoryOf || !unit) return -1;
            return m_hooks.categoryOf(m_hooks.context, unit);
        }

        void applyInitialCategory(GameObject* unit, int32_t category) const {
            if (m_installed && m_hooks.applyInitialCategory && unit)
                m_hooks.applyInitialCategory(m_hooks.context, unit, category);
        }

        void notifyUnitAdded(GameObject* unit) const {
            if (m_installed && m_hooks.unitAdded && unit)
                m_hooks.unitAdded(m_hooks.context, unit);
        }

        void notifyUnitRemoved(GameObject* unit) const {
            if (m_installed && m_hooks.unitRemoved && unit)
                m_hooks.unitRemoved(m_hooks.context, unit);
        }

        void notifyUnitStateChanged(GameObject* unit) const {
            if (m_installed && m_hooks.unitStateChanged && unit)
                m_hooks.unitStateChanged(m_hooks.context, unit);
        }

        void notifyUnitsCleared() const {
            if (m_installed && m_hooks.unitsCleared)
                m_hooks.unitsCleared(m_hooks.context);
        }

        void notifyUnitDestroyed(GameObject* unit) const {
            if (m_installed && m_hooks.unitDestroyed && unit)
                m_hooks.unitDestroyed(m_hooks.context, unit);
        }

        void notifySceneUpdated(core::Scene& scene, float nowSeconds) const {
            if (m_installed && m_hooks.sceneUpdated)
                m_hooks.sceneUpdated(m_hooks.context, scene, nowSeconds);
        }

    private:
        ObjectMembershipHooks m_hooks{};
        bool m_installed = false;
    };

    inline ObjectMembershipRegistry& objectMembership() {
        return ObjectMembershipRegistry::instance();
    }
} // namespace world

#endif
