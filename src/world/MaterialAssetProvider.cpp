#include "world/MaterialAssetProvider.hpp"

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

namespace core {
    namespace {
        struct MaterialProviderEntry {
            std::string id;
            MaterialAssetProvider provider = nullptr;
            MaterialAssetContextProvider contextProvider = nullptr;
            int priority = 0;
            uint64_t sequence = 0;
        };

        struct MaterialProviderRegistry {
            std::mutex mutex;
            std::vector<MaterialProviderEntry> providers;
            uint64_t nextSequence = 0;
        };

        MaterialProviderRegistry& materialProviderRegistry() {
            // Immortal storage avoids static destruction-order issues with providers.
            static auto* registry = new MaterialProviderRegistry();
            return *registry;
        }

        void sortProviders(std::vector<MaterialProviderEntry>& providers) {
            std::stable_sort(providers.begin(), providers.end(),
                             [](const MaterialProviderEntry& a, const MaterialProviderEntry& b) {
                                 if (a.priority != b.priority) return a.priority > b.priority;
                                 return a.sequence < b.sequence;
                             });
        }
    } // namespace

    void registerMaterialAssetProvider(std::string_view id, MaterialAssetProvider provider,
                                       int priority) {
        if (id.empty()) return;
        if (!provider) {
            (void)unregisterMaterialAssetProvider(id);
            return;
        }
        auto& reg = materialProviderRegistry();
        std::lock_guard lock(reg.mutex);
        for (auto& entry : reg.providers) {
            if (entry.id == id) {
                entry.provider = provider;
                entry.contextProvider = nullptr;
                entry.priority = priority;
                sortProviders(reg.providers);
                return;
            }
        }
        reg.providers.push_back({std::string(id), provider, nullptr, priority, reg.nextSequence++});
        sortProviders(reg.providers);
    }

    void registerMaterialAssetProvider(std::string_view id, MaterialAssetContextProvider provider,
                                       int priority) {
        if (id.empty()) return;
        if (!provider) {
            (void)unregisterMaterialAssetProvider(id);
            return;
        }
        auto& reg = materialProviderRegistry();
        std::lock_guard lock(reg.mutex);
        for (auto& entry : reg.providers) {
            if (entry.id == id) {
                entry.provider = nullptr;
                entry.contextProvider = provider;
                entry.priority = priority;
                sortProviders(reg.providers);
                return;
            }
        }
        reg.providers.push_back({std::string(id), nullptr, provider, priority, reg.nextSequence++});
        sortProviders(reg.providers);
    }

    bool unregisterMaterialAssetProvider(std::string_view id) {
        auto& reg = materialProviderRegistry();
        std::lock_guard lock(reg.mutex);
        const auto it = std::find_if(reg.providers.begin(), reg.providers.end(),
                                     [id](const MaterialProviderEntry& entry) {
                                         return entry.id == id;
                                     });
        if (it == reg.providers.end()) return false;
        reg.providers.erase(it);
        return true;
    }

    std::optional<ResolvedMaterialAsset> resolveMaterialAssetWithSource(
            std::string_view path, std::string_view extension,
            const core::package::ResourceResolveContext& context) {
        if (path.empty() || extension.empty()) return std::nullopt;
        std::vector<MaterialProviderEntry> snapshot;
        {
            auto& reg = materialProviderRegistry();
            std::lock_guard lock(reg.mutex);
            snapshot = reg.providers;
        }
        for (const auto& entry : snapshot) {
            if (entry.contextProvider) {
                if (auto result = entry.contextProvider(path, extension, context)) return result;
            } else if (entry.provider) {
                if (auto result = entry.provider(path, extension))
                    return ResolvedMaterialAsset{std::move(*result), {}};
            }
        }
        return std::nullopt;
    }

    std::optional<SceneAssetMaterial> resolveMaterialAsset(
            std::string_view path, std::string_view extension,
            const core::package::ResourceResolveContext& context) {
        auto resolved = resolveMaterialAssetWithSource(path, extension, context);
        if (!resolved) return std::nullopt;
        return std::move(resolved->asset);
    }
} // namespace core
