#include "EngineModule.hpp"

#include "core/LaunchArguments.hpp"
#include "core/Package/GameDiscovery.hpp"
#include "core/Package/GameMountRegistry.hpp"
#include "render/Shader/ShaderDesc.hpp"

#include <algorithm>
#include <string_view>
#include <utility>

namespace core {

EngineModuleRegistry::EngineModuleRegistry() {
    m_dynamicModules.setEngineModuleRegistry(this);
}

EngineModuleRegistry::EngineModuleRegistry(ModuleHostOptions dynamicModuleOptions)
        : m_dynamicModules(std::move(dynamicModuleOptions)) {
    m_dynamicModules.setEngineModuleRegistry(this);
}

EngineModuleRegistry::~EngineModuleRegistry() {
    if (m_dynamicModules.initializedCount() != 0) {
        (void)m_dynamicModules.shutdownAll();
    }
    pruneInactive();
}

std::string EngineModuleRegistry::currentOwnerModule() {
    return std::string(ModuleHost::currentInitializingModuleId());
}

bool EngineModuleRegistry::isOwnerActive(std::string_view ownerModule) const {
    return ownerModule.empty() || m_dynamicModules.isInitialized(ownerModule);
}

void EngineModuleRegistry::unregisterDiscoveryProvider(const OwnedDiscoveryProvider& entry) {
    if (entry.registered && !entry.registryKey.empty()) {
        package::GameDiscoveryProviderRegistry::instance().unregisterProvider(entry.registryKey);
        entry.registered = false;
    }
}

void EngineModuleRegistry::removeModuleContributions(std::string_view moduleId) const {
    if (moduleId.empty()) return;
    render::shader::removeShaderDescResolversForOwner(moduleId);
    auto owned = [moduleId](const auto& entry) { return entry.ownerModule == moduleId; };
    std::erase_if(m_launchArgRegistrars, owned);
    std::erase_if(m_mountProviders, owned);
    std::erase_if(m_runtimeResolvers, owned);
    std::erase_if(m_startupHooks, owned);
    std::erase_if(m_overlayRenderers, owned);
    std::erase_if(m_platformLanguageProviders, owned);
    std::erase_if(m_modeSelectedHooks, owned);
    for (const auto& entry : m_discoveryProviders) {
        if (entry.ownerModule == moduleId) unregisterDiscoveryProvider(entry);
    }
    std::erase_if(m_discoveryProviders, owned);
}

void EngineModuleRegistry::pruneInactive() const {
    auto inactive = [this](std::string_view owner) { return !isOwnerActive(owner); };
    std::erase_if(m_launchArgRegistrars, [&](const OwnedLaunchArgumentRegistrar& entry) {
        return inactive(entry.ownerModule);
    });
    std::erase_if(m_mountProviders, [&](const OwnedMountProvider& entry) {
        return inactive(entry.ownerModule);
    });
    std::erase_if(m_runtimeResolvers, [&](const OwnedRuntimeResolver& entry) {
        return inactive(entry.ownerModule);
    });
    std::erase_if(m_startupHooks, [&](const OwnedStartupHook& entry) {
        return inactive(entry.ownerModule);
    });
    std::erase_if(m_overlayRenderers, [&](const OwnedOverlayRenderer& entry) {
        return inactive(entry.ownerModule);
    });
    std::erase_if(m_platformLanguageProviders, [&](const OwnedPlatformLanguageProvider& entry) {
        return inactive(entry.ownerModule);
    });
    std::erase_if(m_modeSelectedHooks, [&](const OwnedModeSelectedHook& entry) {
        return inactive(entry.ownerModule);
    });
    for (const auto& entry : m_discoveryProviders) {
        if (inactive(entry.ownerModule)) unregisterDiscoveryProvider(entry);
    }
    std::erase_if(m_discoveryProviders, [&](const OwnedDiscoveryProvider& entry) {
        return inactive(entry.ownerModule);
    });
}

void EngineModuleRegistry::registerActiveDiscoveryProviders() {
    for (auto& entry : m_discoveryProviders) {
        if (!entry.provider || entry.registryKey.empty() || entry.registered) continue;
        if (!isOwnerActive(entry.ownerModule)) continue;
        package::GameDiscoveryProviderRegistry::instance().registerProvider(
                entry.registryKey, entry.provider);
        entry.registered = true;
    }
}

void EngineModuleRegistry::registerLaunchArguments(LaunchArgumentRegistrar registrar) {
    if (registrar)
        m_launchArgRegistrars.push_back({std::move(registrar), currentOwnerModule()});
}

void EngineModuleRegistry::registerMountProvider(MountProvider provider) {
    if (provider)
        m_mountProviders.push_back({std::move(provider), currentOwnerModule()});
}

void EngineModuleRegistry::registerRuntime(std::string runtimeId, RuntimeResolver resolver) {
    if (!runtimeId.empty() && resolver) {
        m_runtimeResolvers.push_back(
                {std::move(runtimeId), std::move(resolver), currentOwnerModule()});
    }
}

void EngineModuleRegistry::registerStartupHook(StartupHook hook) {
    if (hook) m_startupHooks.push_back({std::move(hook), currentOwnerModule()});
}

void EngineModuleRegistry::registerRuntimeOverlayRenderer(OverlayRenderer renderer) {
    if (renderer)
        m_overlayRenderers.push_back({std::move(renderer), currentOwnerModule()});
}

void EngineModuleRegistry::registerPlatformLanguageProvider(PlatformLanguageProvider provider) {
    if (provider)
        m_platformLanguageProviders.push_back({std::move(provider), currentOwnerModule()});
}

void EngineModuleRegistry::registerModeSelectedHook(ModeSelectedHook hook) {
    if (hook)
        m_modeSelectedHooks.push_back({std::move(hook), currentOwnerModule()});
}

bool EngineModuleRegistry::registerGameDiscoveryProvider(
        std::string providerId,
        std::shared_ptr<const package::GameDiscoveryProvider> provider) {
    if (providerId.empty() || !provider) return false;
    const auto owner = currentOwnerModule();
    const std::string key = owner.empty()
            ? providerId
            : "module:" + owner + ":" + providerId;

    for (auto& existing : m_discoveryProviders) {
        if (existing.registryKey == key) {
            unregisterDiscoveryProvider(existing);
        }
    }
    std::erase_if(m_discoveryProviders, [&](const OwnedDiscoveryProvider& existing) {
        return existing.registryKey == key;
    });
    m_discoveryProviders.push_back({key, std::move(provider), owner, false});
    if (ModuleHost::currentInitializingModuleId().empty())
        registerActiveDiscoveryProviders();
    return true;
}

void EngineModuleRegistry::registerLaunchArguments(LaunchArguments& args) const {
    pruneInactive();
    for (const auto& entry : m_launchArgRegistrars) {
        if (entry.registrar) entry.registrar(args);
    }
}

std::string EngineModuleRegistry::platformLanguage() const {
    pruneInactive();
    for (const auto& entry : m_platformLanguageProviders) {
        if (!entry.provider) continue;
        try {
            std::string language = entry.provider();
            if (!language.empty()) return language;
        } catch (...) {
        }
    }
    return {};
}

void EngineModuleRegistry::notifyModeSelected(const GameModeManifest& mode) {
    pruneInactive();
    for (const auto& entry : m_modeSelectedHooks) {
        if (entry.hook) entry.hook(mode);
    }
}

void EngineModuleRegistry::registerMounts(
        package::GameMountRegistry& registry, uint64_t languageHash) const {
    pruneInactive();
    for (const auto& entry : m_mountProviders) {
        if (entry.provider) entry.provider(registry, languageHash);
    }
}

void EngineModuleRegistry::runStartupHooks() {
    pruneInactive();
    for (const auto& entry : m_startupHooks) {
        if (entry.hook) entry.hook();
    }
}

bool EngineModuleRegistry::hasRuntime(std::string_view runtimeId) const {
    pruneInactive();
    for (const auto& entry : m_runtimeResolvers) {
        if (entry.ownerModule.empty() && entry.runtimeId == runtimeId) return true;
    }
    for (const auto& entry : m_runtimeResolvers) {
        if (!entry.ownerModule.empty() && entry.runtimeId == runtimeId) return true;
    }
    return false;
}

std::optional<RuntimeModuleResolution> EngineModuleRegistry::resolveRuntime(
        const RuntimeModuleContext& context) const {
    pruneInactive();
    // Static C++ resolvers win over dynamic module providers.
    for (const auto& entry : m_runtimeResolvers) {
        if (!entry.ownerModule.empty() || entry.runtimeId != context.mode.runtime) continue;
        try {
            return entry.resolver(context);
        } catch (...) {
            return std::nullopt;
        }
    }
    for (const auto& entry : m_runtimeResolvers) {
        if (entry.ownerModule.empty() || entry.runtimeId != context.mode.runtime) continue;
        try {
            auto resolution = entry.resolver(context);
            if (resolution.makePackageSource && resolution.makeRuntime) return resolution;
        } catch (...) {
        }
        return std::nullopt;
    }
    return std::nullopt;
}

void EngineModuleRegistry::drawRuntimeOverlays(render::DiligentRenderer& renderer) const {
    pruneInactive();
    for (const auto& entry : m_overlayRenderers) {
        if (entry.renderer) entry.renderer(renderer);
    }
}

void EngineModuleRegistry::configureDynamicModules(
        const std::filesystem::path& basePath,
        const std::vector<std::filesystem::path>& explicitDirectories) {
    auto directories = ModuleHost::standardSearchDirectories(basePath);
    for (const auto& directory : explicitDirectories) {
        if (!directory.empty()) directories.push_back(directory);
    }
    m_dynamicModules.setSearchDirectories(std::move(directories));
}

std::vector<ModuleError> EngineModuleRegistry::loadDynamicModules() {
    auto errors = m_dynamicModules.loadBestEffort();
    pruneInactive();
    registerActiveDiscoveryProviders();
    return errors;
}

std::vector<ModuleError> EngineModuleRegistry::pumpDynamicModules(double now) {
    return m_dynamicModules.pump(now);
}

std::vector<ModuleError> EngineModuleRegistry::shutdownDynamicModules() {
    auto errors = m_dynamicModules.shutdownAll();
    pruneInactive();
    return errors;
}

} // namespace core
