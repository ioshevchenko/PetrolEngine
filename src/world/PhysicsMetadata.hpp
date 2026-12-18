#ifndef PETROLENGINE_PHYSICSMETADATA_HPP
#define PETROLENGINE_PHYSICSMETADATA_HPP

#include <cstdint>

#include "core/Math/Hash64.hpp"

class GameObject;

namespace core {
    struct SceneAssetCollider;
    struct SceneAssetConstraint;
}

namespace world {
    // Neutral seam between core physics body/constraint runtime records and the active
    // game runtime's format-specific metadata (collision classes, ray-type sets, mover
    // flags, collision-script state, joint limit parameters, ...). Core stores only the
    // neutral lifecycle/position record on GameObject; a runtime installs one provider
    // that owns the extra metadata keyed by unit/body identity and answers the core
    // queries it needs for ray filtering, attach-bone driving and joint creation.
    struct PhysicsMetadataHooks {
        // Copy format-specific collider metadata onto the body record created for this unit.
        void (*applyCollider)(void* context, const GameObject& unit, uint32_t bodyId,
                              const core::SceneAssetCollider& collider) = nullptr;
        // Does this body collide with the character mover ("mover" ray type / sweep)?
        bool (*bodyCollidesWithMover)(void* context, const GameObject& unit,
                                      uint32_t bodyId) = nullptr;
        // Does this body answer a query of the given ray-type hash?
        bool (*bodyAnswersRayType)(void* context, const GameObject& unit, uint32_t bodyId,
                                   uint64_t rayType) = nullptr;
        // True when this body follows/poses its attach node directly (e.g. a ragdoll limb).
        bool (*bodyDrivesAttachNode)(void* context, const GameObject& unit,
                                     uint32_t bodyId) = nullptr;

        // Register a constraint definition carried by an asset descriptor.
        void (*addConstraint)(void* context, const GameObject& unit,
                              const core::SceneAssetConstraint& constraint) = nullptr;
        // Create/enable the runtime physics joint for a registered constraint. `runtimeId`
        // is the unit's existing joint id (or INVALID_CONSTRAINT); the hook updates it.
        bool (*enableConstraint)(void* context, GameObject& unit, uint64_t nameHash,
                                 uint32_t& runtimeId) = nullptr;
        // Drop a removed constraint definition.
        void (*forgetConstraint)(void* context, const GameObject& unit,
                                 uint64_t nameHash) = nullptr;
        // Release all pointer-keyed body/constraint metadata for a deleted unit.
        void (*clearUnit)(void* context, const GameObject& unit) = nullptr;
        void* context = nullptr;
    };

    class PhysicsMetadataRegistry {
    public:
        static PhysicsMetadataRegistry& instance();

        void install(const PhysicsMetadataHooks& hooks, void* context) {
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

        void applyCollider(const GameObject& unit, uint32_t bodyId,
                           const core::SceneAssetCollider& collider) const {
            if (m_installed && m_hooks.applyCollider)
                m_hooks.applyCollider(m_hooks.context, unit, bodyId, collider);
        }

        bool collidesWithMover(const GameObject& unit, uint32_t bodyId,
                               bool fallback = true) const {
            if (m_installed && m_hooks.bodyCollidesWithMover)
                return m_hooks.bodyCollidesWithMover(m_hooks.context, unit, bodyId);
            return fallback;
        }

        bool answersRayType(const GameObject& unit, uint32_t bodyId, uint64_t rayType) const {
            if (m_installed && m_hooks.bodyAnswersRayType)
                return m_hooks.bodyAnswersRayType(m_hooks.context, unit, bodyId, rayType);
            static const uint64_t kBody = core::math::Hash64::hashString("body", 0);
            return rayType == kBody;
        }

        bool drivesAttachNode(const GameObject& unit, uint32_t bodyId) const {
            if (m_installed && m_hooks.bodyDrivesAttachNode)
                return m_hooks.bodyDrivesAttachNode(m_hooks.context, unit, bodyId);
            return false;
        }

        void addConstraint(const GameObject& unit,
                           const core::SceneAssetConstraint& constraint) const {
            if (m_installed && m_hooks.addConstraint)
                m_hooks.addConstraint(m_hooks.context, unit, constraint);
        }

        bool enableConstraint(GameObject& unit, uint64_t nameHash, uint32_t& runtimeId) const {
            if (!m_installed || !m_hooks.enableConstraint) return false;
            return m_hooks.enableConstraint(m_hooks.context, unit, nameHash, runtimeId);
        }

        void forgetConstraint(const GameObject& unit, uint64_t nameHash) const {
            if (m_installed && m_hooks.forgetConstraint)
                m_hooks.forgetConstraint(m_hooks.context, unit, nameHash);
        }

        void clearUnit(const GameObject& unit) const {
            if (m_installed && m_hooks.clearUnit)
                m_hooks.clearUnit(m_hooks.context, unit);
        }

    private:
        PhysicsMetadataHooks m_hooks{};
        bool m_installed = false;
    };

    inline PhysicsMetadataRegistry& physicsMetadata() {
        return PhysicsMetadataRegistry::instance();
    }
} // namespace world

#endif
