#include "GameDiscovery.hpp"

#include <algorithm>
#include <utility>

namespace core::package {
    namespace {
        namespace fs = std::filesystem;

        void addLibrary(std::vector<fs::path>& libraries, fs::path path) {
            if (path.empty()) return;
            path = path.lexically_normal();
            if (std::ranges::find(libraries, path) == libraries.end())
                libraries.push_back(std::move(path));
        }
    }

    GameDiscoveryProviderRegistry& GameDiscoveryProviderRegistry::instance() {
        static GameDiscoveryProviderRegistry registry;
        return registry;
    }

    void GameDiscoveryProviderRegistry::registerProvider(
        std::string id, std::shared_ptr<const GameDiscoveryProvider> provider) {
        if (id.empty() || !provider) return;
        std::lock_guard lock(m_mutex);
        m_providers.insert_or_assign(std::move(id), std::move(provider));
    }

    bool GameDiscoveryProviderRegistry::unregisterProvider(std::string_view id) {
        std::lock_guard lock(m_mutex);
        const auto found = m_providers.find(id);
        if (found == m_providers.end()) return false;
        m_providers.erase(found);
        return true;
    }

    std::vector<std::shared_ptr<const GameDiscoveryProvider>>
    GameDiscoveryProviderRegistry::providers() const {
        std::lock_guard lock(m_mutex);
        std::vector<std::shared_ptr<const GameDiscoveryProvider>> result;
        result.reserve(m_providers.size());
        for (const auto& [id, provider] : m_providers) result.push_back(provider);
        return result;
    }

    GameDiscoveryContext::GameDiscoveryContext(fs::path configuredRoot, std::vector<fs::path> libraryPaths) {
        for (auto& path : libraryPaths) addLibrary(m_libraries, std::move(path));
        m_providers = GameDiscoveryProviderRegistry::instance().providers();
        for (const auto& provider : m_providers) {
            try {
                for (auto& path : provider->discoverLibraryRoots(configuredRoot))
                    addLibrary(m_libraries, std::move(path));
            } catch (const fs::filesystem_error&) {
                // One provider failure does not hide libraries from the rest of the context.
            }
        }
    }

    bool GameDiscoveryContext::isAppInstalled(uint32_t appId) const {
        return getAppDirectory(appId).has_value();
    }

    std::optional<fs::path> GameDiscoveryContext::getAppDirectory(uint32_t appId) const {
        if (!appId) return std::nullopt;
        for (const auto& provider : m_providers) {
            if (auto directory = provider->findAppDirectory(appId, m_libraries))
                return directory;
        }
        return std::nullopt;
    }

    void GameDiscoveryContext::setOverridePath(std::string mountId, fs::path path) {
        if (path.empty()) m_overrides.erase(mountId);
        else m_overrides.insert_or_assign(std::move(mountId), std::move(path));
    }

    std::optional<fs::path> GameDiscoveryContext::overridePath(std::string_view mountId) const {
        const auto found = m_overrides.find(mountId);
        if (found == m_overrides.end()) return std::nullopt;
        return found->second;
    }
}
