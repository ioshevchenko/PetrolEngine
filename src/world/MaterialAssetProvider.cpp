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
                entry.priority = priority;
                sortProviders(reg.providers);
                return;
            }
        }
        reg.providers.push_back({std::string(id), provider, priority, reg.nextSequence++});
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

    std::optional<SceneAssetMaterial> resolveMaterialAsset(
            std::string_view path, std::string_view extension) {
        if (path.empty() || extension.empty()) return std::nullopt;
        std::vector<MaterialAssetProvider> snapshot;
        {
            auto& reg = materialProviderRegistry();
            std::lock_guard lock(reg.mutex);
            snapshot.reserve(reg.providers.size());
            for (const auto& entry : reg.providers) snapshot.push_back(entry.provider);
        }
        for (const auto provider : snapshot) {
            if (auto result = provider(path, extension)) return result;
        }
        return std::nullopt;
    }
} // namespace core
