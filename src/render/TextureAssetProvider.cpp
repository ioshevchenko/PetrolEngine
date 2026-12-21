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
            TextureAssetContextProvider contextProvider = nullptr;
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
                entry.contextProvider = nullptr;
                entry.priority = priority;
                sortProviders(reg.providers);
                bumpGeneration(reg);
                return;
            }
        }
        reg.providers.push_back({std::string(id), provider, nullptr, priority, reg.nextSequence++});
        sortProviders(reg.providers);
        bumpGeneration(reg);
    }

    void registerTextureAssetProvider(std::string_view id, TextureAssetContextProvider provider,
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
                entry.provider = nullptr;
                entry.contextProvider = provider;
                entry.priority = priority;
                sortProviders(reg.providers);
                bumpGeneration(reg);
                return;
            }
        }
        reg.providers.push_back({std::string(id), nullptr, provider, priority, reg.nextSequence++});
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

    std::optional<ResolvedTextureAsset> resolveTextureAssetWithSource(
        std::string_view path, std::string_view extension,
        const core::package::ResourceResolveContext& context) {
        if (path.empty() || extension.empty()) return std::nullopt;
        std::vector<TextureProviderEntry> snapshot;
        uint64_t generation = 0;
        {
            auto& reg = textureProviderRegistry();
            std::lock_guard lock(reg.mutex);
            snapshot = reg.providers;
            generation = reg.generation.load(std::memory_order_acquire);
        }
        for (const auto& entry : snapshot) {
            if (entry.contextProvider) {
                if (auto result = entry.contextProvider(path, extension, context)) {
                    result->asset.generation = generation;
                    return result;
                }
            } else if (entry.provider) {
                if (auto result = entry.provider(path, extension)) {
                    result->generation = generation;
                    return ResolvedTextureAsset{std::move(*result), {}};
                }
            }
        }
        return std::nullopt;
    }

    std::optional<TextureAsset> resolveTextureAsset(
        std::string_view path, std::string_view extension,
        const core::package::ResourceResolveContext& context) {
        auto resolved = resolveTextureAssetWithSource(path, extension, context);
        if (!resolved) return std::nullopt;
        return std::move(resolved->asset);
    }
} // namespace render
