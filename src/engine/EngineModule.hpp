#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "GameMode.hpp"
#include "IGameRuntime.hpp"
#include "ModuleHost.hpp"
#include "core/Package/GameDiscovery.hpp"

namespace core {
    class LaunchArguments;
    namespace package { class GameMountRegistry; }
}

namespace render { class DiligentRenderer; }

namespace core {
    struct RuntimeModuleResolution {
        std::filesystem::path assetsDir;
        std::filesystem::path mountAssetsDir;
        bool hideCursor = false;
        PackageSourceFactory makePackageSource;
        GameRuntimeFactory makeRuntime;
    };

    struct RuntimeModuleContext {
        const GameModeManifest& mode;
        const LaunchArguments& args;
        const std::string& basePath;
    };

    // Neutral module wiring registry. Both statically linked modules and dynamic
    // C++ modules (IEngineModule, see ModuleCpp.hpp) register launch arguments,
    // game mounts, runtime resolvers, startup hooks, discovery providers and
    // overlay renderers through the ordinary C++ methods below.
    class EngineModuleRegistry {
    public:
        EngineModuleRegistry();
        explicit EngineModuleRegistry(ModuleHostOptions dynamicModuleOptions);
        ~EngineModuleRegistry();

        using LaunchArgumentRegistrar = std::function<void(LaunchArguments&)>;
        using MountProvider = std::function<void(package::GameMountRegistry&, uint64_t languageHash)>;
        using RuntimeResolver = std::function<RuntimeModuleResolution(const RuntimeModuleContext&)>;
        using StartupHook = std::function<void()>;
        using OverlayRenderer = std::function<void(render::DiligentRenderer&)>;
        using PlatformLanguageProvider = std::function<std::string()>;
        using ModeSelectedHook = std::function<void(const GameModeManifest&)>;

        void registerLaunchArguments(LaunchArgumentRegistrar registrar);
        void registerMountProvider(MountProvider provider);
        void registerRuntime(std::string runtimeId, RuntimeResolver resolver);
        void registerStartupHook(StartupHook hook);
        void registerRuntimeOverlayRenderer(OverlayRenderer renderer);
        void registerPlatformLanguageProvider(PlatformLanguageProvider provider);
        void registerModeSelectedHook(ModeSelectedHook hook);
        bool registerGameDiscoveryProvider(
                std::string providerId,
                std::shared_ptr<const package::GameDiscoveryProvider> provider);

        // Applies registered launch-argument providers to `args`.
        void registerLaunchArguments(LaunchArguments& args) const;

        // First non-empty language returned by an active platform provider, or empty.
        [[nodiscard]] std::string platformLanguage() const;

        // Notifies active modules that a game mode manifest was selected.
        void notifyModeSelected(const GameModeManifest& mode);

        // Registers mount providers into `registry`.
        void registerMounts(package::GameMountRegistry& registry, uint64_t languageHash) const;

        void runStartupHooks();

        // Static C++ resolvers take precedence; otherwise active dynamic-module
        // resolvers for the mode's runtime id are consulted in registration order.
        [[nodiscard]] bool hasRuntime(std::string_view runtimeId) const;

        [[nodiscard]] std::optional<RuntimeModuleResolution> resolveRuntime(
                const RuntimeModuleContext& context) const;

        void drawRuntimeOverlays(render::DiligentRenderer& renderer) const;

        // Dynamic native module lifecycle (petrol.module.json / *.module.json).
        void configureDynamicModules(const std::filesystem::path& basePath,
                                     const std::vector<std::filesystem::path>& explicitDirectories = {});

        [[nodiscard]] std::vector<ModuleError> loadDynamicModules();
        [[nodiscard]] std::vector<ModuleError> pumpDynamicModules(double now);
        [[nodiscard]] std::vector<ModuleError> shutdownDynamicModules();

        [[nodiscard]] ModuleHost& dynamicModuleHost() noexcept { return m_dynamicModules; }
        [[nodiscard]] const ModuleHost& dynamicModuleHost() const noexcept { return m_dynamicModules; }

    private:
        friend class ModuleHost;
        // Drops all contributions owned by `moduleId` while its DLL is still loaded.
        void removeModuleContributions(std::string_view moduleId) const;

        struct OwnedLaunchArgumentRegistrar {
            LaunchArgumentRegistrar registrar;
            std::string ownerModule;
        };
        struct OwnedMountProvider {
            MountProvider provider;
            std::string ownerModule;
        };
        struct OwnedRuntimeResolver {
            std::string runtimeId;
            RuntimeResolver resolver;
            std::string ownerModule;
        };
        struct OwnedStartupHook {
            StartupHook hook;
            std::string ownerModule;
        };
        struct OwnedOverlayRenderer {
            OverlayRenderer renderer;
            std::string ownerModule;
        };
        struct OwnedPlatformLanguageProvider {
            PlatformLanguageProvider provider;
            std::string ownerModule;
        };
        struct OwnedModeSelectedHook {
            ModeSelectedHook hook;
            std::string ownerModule;
        };
        struct OwnedDiscoveryProvider {
            std::string registryKey;
            std::shared_ptr<const package::GameDiscoveryProvider> provider;
            std::string ownerModule;
            mutable bool registered = false;
        };

        [[nodiscard]] static std::string currentOwnerModule();
        [[nodiscard]] bool isOwnerActive(std::string_view ownerModule) const;
        void pruneInactive() const;
        static void unregisterDiscoveryProvider(const OwnedDiscoveryProvider& entry);
        void registerActiveDiscoveryProviders();

        mutable std::vector<OwnedLaunchArgumentRegistrar> m_launchArgRegistrars;
        mutable std::vector<OwnedMountProvider> m_mountProviders;
        mutable std::vector<OwnedRuntimeResolver> m_runtimeResolvers;
        mutable std::vector<OwnedStartupHook> m_startupHooks;
        mutable std::vector<OwnedOverlayRenderer> m_overlayRenderers;
        mutable std::vector<OwnedPlatformLanguageProvider> m_platformLanguageProviders;
        mutable std::vector<OwnedModeSelectedHook> m_modeSelectedHooks;
        mutable std::vector<OwnedDiscoveryProvider> m_discoveryProviders;
        ModuleHost m_dynamicModules;
    };
} // namespace core
