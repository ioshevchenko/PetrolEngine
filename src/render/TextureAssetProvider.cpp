#include "render/TextureAssetProvider.hpp"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace render {
    namespace {
        struct TextureProviderEntry {
            std::string id;
            TextureAssetProvider provider = nullptr;
            int priority = 0;
            uint64_t sequence = 0;
        };

        struct TextureProviderRegistry {
            std::mutex mutex;
            std::vector<TextureProviderEntry> providers;
            uint64_t nextSequence = 0;
            std::atomic<uint64_t> generation{1};
        };

        void bumpGeneration(TextureProviderRegistry& registry) {
            registry.generation.fetch_add(1, std::memory_order_acq_rel);
        }

        TextureProviderRegistry& textureProviderRegistry() {
            // Immortal storage avoids static destruction-order issues with providers.
            static auto* registry = new TextureProviderRegistry();
            return *registry;
        }

        void sortProviders(std::vector<TextureProviderEntry>& providers) {
            std::stable_sort(providers.begin(), providers.end(),
                             [](const TextureProviderEntry& a, const TextureProviderEntry& b) {
                                 if (a.priority != b.priority) return a.priority > b.priority;
                                 return a.sequence < b.sequence;
                             });
        }
    } // namespace

    void registerTextureAssetProvider(std::string_view id, TextureAssetProvider provider,
                                      int priority) {
        if (id.empty()) return;
        if (!provider) {
            (void)unregisterTextureAssetProvider(id);
            return;
        }
        auto& reg = textureProviderRegistry();
        std::lock_guard lock(reg.mutex);
        for (auto& entry : reg.providers) {
            if (entry.id == id) {
                entry.provider = provider;
                entry.priority = priority;
                sortProviders(reg.providers);
                bumpGeneration(reg);
                return;
            }
        }
        reg.providers.push_back({std::string(id), provider, priority, reg.nextSequence++});
        sortProviders(reg.providers);
        bumpGeneration(reg);
    }

    bool unregisterTextureAssetProvider(std::string_view id) {
        auto& reg = textureProviderRegistry();
        std::lock_guard lock(reg.mutex);
        const auto it = std::find_if(reg.providers.begin(), reg.providers.end(),
                                     [id](const TextureProviderEntry& entry) {
                                         return entry.id == id;
                                     });
        if (it == reg.providers.end()) return false;
        reg.providers.erase(it);
        bumpGeneration(reg);
        return true;
    }

    void notifyTextureAssetProviderChanged() {
        auto& reg = textureProviderRegistry();
        bumpGeneration(reg);
    }

    uint64_t textureAssetProviderGeneration() {
        return textureProviderRegistry().generation.load(std::memory_order_acquire);
    }

    std::optional<TextureAsset> resolveTextureAsset(
            std::string_view path, std::string_view extension) {
        if (path.empty() || extension.empty()) return std::nullopt;
        std::vector<TextureAssetProvider> snapshot;
        uint64_t generation = 0;
        {
            auto& reg = textureProviderRegistry();
            std::lock_guard lock(reg.mutex);
            snapshot.reserve(reg.providers.size());
            for (const auto& entry : reg.providers) snapshot.push_back(entry.provider);
            generation = reg.generation.load(std::memory_order_acquire);
        }
        for (const auto provider : snapshot) {
            if (auto result = provider(path, extension)) {
                result->generation = generation;
                return result;
            }
        }
        return std::nullopt;
    }
} // namespace render
