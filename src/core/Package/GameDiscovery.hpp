#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace core::package {

    // Neutral hook for platform game-discovery backends (for example a store client module).
    // Providers own all platform-specific path formats and registry/root discovery.
    class GameDiscoveryProvider {
    public:
        virtual ~GameDiscoveryProvider() = default;

        // Optional top-level mounts.json string key carrying an explicit provider root.
        [[nodiscard]] virtual std::string_view configRootKey() const { return {}; }

        // Return candidate library roots for the supplied configured root. An empty configured
        // root asks the provider to discover its platform roots automatically.
        [[nodiscard]] virtual std::vector<std::filesystem::path> discoverLibraryRoots(
            const std::filesystem::path& configuredRoot) const = 0;

        // Resolve an installed application directory from the context's library roots.
        [[nodiscard]] virtual std::optional<std::filesystem::path> findAppDirectory(
            uint32_t appId, const std::vector<std::filesystem::path>& libraries) const = 0;
    };

    class GameDiscoveryProviderRegistry {
    public:
        static GameDiscoveryProviderRegistry& instance();

        // Registering an existing ID replaces the previous provider.
        void registerProvider(std::string id, std::shared_ptr<const GameDiscoveryProvider> provider);
        bool unregisterProvider(std::string_view id);
        [[nodiscard]] std::vector<std::shared_ptr<const GameDiscoveryProvider>> providers() const;

    private:
        GameDiscoveryProviderRegistry() = default;

        mutable std::mutex m_mutex;
        std::map<std::string, std::shared_ptr<const GameDiscoveryProvider>, std::less<>> m_providers;
    };

    class GameDiscoveryContext {
    public:
        // An empty configuredRoot uses provider platform discovery. Explicit library paths are
        // shared across registered providers; each provider also contributes its own roots.
        explicit GameDiscoveryContext(std::filesystem::path configuredRoot = {},
                                      std::vector<std::filesystem::path> libraryPaths = {});

        [[nodiscard]] bool isAppInstalled(uint32_t appId) const;
        [[nodiscard]] std::optional<std::filesystem::path> getAppDirectory(uint32_t appId) const;
        [[nodiscard]] const std::vector<std::filesystem::path>& libraryRoots() const { return m_libraries; }
        void setOverridePath(std::string mountId, std::filesystem::path path);
        [[nodiscard]] std::optional<std::filesystem::path> overridePath(std::string_view mountId) const;

    private:
        std::vector<std::shared_ptr<const GameDiscoveryProvider>> m_providers;
        std::vector<std::filesystem::path> m_libraries;
        std::map<std::string, std::filesystem::path, std::less<>> m_overrides;
    };

}
