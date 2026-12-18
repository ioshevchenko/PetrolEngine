// Out-of-line process-wide registry instances live in the shared engine library so
// every module/executable resolves the same object instead of a header-local copy.

#include "world/GameObjectLifecycle.hpp"
#include "world/ObjectMembership.hpp"
#include "world/PhysicsMetadata.hpp"
#include "world/SceneAssetLoader.hpp"
#include "world/SessionLifecycle.hpp"

namespace core {
    SceneAssetLoaderRegistry& SceneAssetLoaderRegistry::instance() {
        static SceneAssetLoaderRegistry registry;
        return registry;
    }
} // namespace core

namespace world {
    PhysicsMetadataRegistry& PhysicsMetadataRegistry::instance() {
        // Immortal storage: GameObjects can still report destruction during shutdown.
        static auto* registry = new PhysicsMetadataRegistry();
        return *registry;
    }

    SessionLifecycleRegistry& SessionLifecycleRegistry::instance() {
        static auto* registry = new SessionLifecycleRegistry();
        return *registry;
    }

    ObjectMembershipRegistry& ObjectMembershipRegistry::instance() {
        // Immortal storage: GameObjects can still report destruction during shutdown.
        static auto* registry = new ObjectMembershipRegistry();
        return *registry;
    }

    GameObjectLifecycleRegistry& GameObjectLifecycleRegistry::instance() {
        static auto* registry = new GameObjectLifecycleRegistry();
        return *registry;
    }
} // namespace world
