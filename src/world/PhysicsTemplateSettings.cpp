#include "world/PhysicsTemplateSettings.hpp"

namespace core {
    PhysicsSettingsProvider& physicsSettingsProvider() {
        static PhysicsSettingsProvider provider;
        return provider;
    }

    void setPhysicsSettingsProvider(PhysicsSettingsProvider provider) {
        physicsSettingsProvider() = std::move(provider);
    }

    const PhysicsSettings& physicsSettings() {
        static const PhysicsSettings empty;
        auto& provider = physicsSettingsProvider();
        return provider ? provider() : empty;
    }
} // namespace core
