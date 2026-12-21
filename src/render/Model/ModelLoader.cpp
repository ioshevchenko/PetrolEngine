#include "ModelLoader.hpp"

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

namespace render::model {

namespace {

struct DecoderEntry {
    std::string id;
    ModelDecoder decoder;
    int priority;
    uint64_t sequence;
};

struct DecoderRegistry {
    std::mutex mutex;
    std::vector<DecoderEntry> decoders;
    uint64_t nextSequence = 0;
};

struct ProviderEntry {
    std::string id;
    ModelAssetProvider provider = nullptr;
    ModelAssetContextProvider contextProvider = nullptr;
    int priority = 0;
    uint64_t sequence = 0;
};

struct ProviderRegistry {
    std::mutex mutex;
    std::vector<ProviderEntry> providers;
    uint64_t nextSequence = 0;
};

DecoderRegistry& registry() {
    static DecoderRegistry instance;
    return instance;
}

ProviderRegistry& providerRegistry() {
    static ProviderRegistry instance;
    return instance;
}

void sortProviders(std::vector<ProviderEntry>& providers) {
    std::stable_sort(providers.begin(), providers.end(),
                     [](const ProviderEntry& a, const ProviderEntry& b) {
                         if (a.priority != b.priority) return a.priority > b.priority;
                         return a.sequence < b.sequence;
                     });
}

void sortDecoders(std::vector<DecoderEntry>& decoders) {
    std::stable_sort(decoders.begin(), decoders.end(),
                     [](const DecoderEntry& a, const DecoderEntry& b) {
                         if (a.priority != b.priority) return a.priority > b.priority;
                         return a.sequence < b.sequence;
                     });
}

} // namespace

void registerModelDecoder(std::string_view id, ModelDecoder decoder, int priority) {
    if (!decoder) {
        unregisterModelDecoder(id);
        return;
    }
    auto& reg = registry();
    std::lock_guard lock(reg.mutex);
    for (auto& entry : reg.decoders) {
        if (entry.id == id) {
            entry.decoder = decoder;
            entry.priority = priority;
            sortDecoders(reg.decoders);
            return;
        }
    }
    reg.decoders.push_back({std::string(id), decoder, priority, reg.nextSequence++});
    sortDecoders(reg.decoders);
}

bool unregisterModelDecoder(std::string_view id) {
    auto& reg = registry();
    std::lock_guard lock(reg.mutex);
    const auto it = std::find_if(reg.decoders.begin(), reg.decoders.end(),
                                 [id](const DecoderEntry& entry) { return entry.id == id; });
    if (it == reg.decoders.end()) return false;
    reg.decoders.erase(it);
    return true;
}

std::optional<ModelAsset> decodeModelBytes(std::span<const uint8_t> bytes) {
    std::vector<ModelDecoder> snapshot;
    {
        auto& reg = registry();
        std::lock_guard lock(reg.mutex);
        snapshot.reserve(reg.decoders.size());
        for (const auto& entry : reg.decoders)
            snapshot.push_back(entry.decoder);
    }
    for (const auto decoder : snapshot) {
        if (auto result = decoder(bytes))
            return result;
    }
    return std::nullopt;
}

void registerModelAssetProvider(std::string_view id, ModelAssetProvider provider, int priority) {
    if (id.empty()) return;
    if (!provider) {
        unregisterModelAssetProvider(id);
        return;
    }
    auto& reg = providerRegistry();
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

void registerModelAssetProvider(std::string_view id, ModelAssetContextProvider provider, int priority) {
    if (id.empty()) return;
    if (!provider) {
        unregisterModelAssetProvider(id);
        return;
    }
    auto& reg = providerRegistry();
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

bool unregisterModelAssetProvider(std::string_view id) {
    auto& reg = providerRegistry();
    std::lock_guard lock(reg.mutex);
    const auto it = std::find_if(reg.providers.begin(), reg.providers.end(),
                                 [id](const ProviderEntry& entry) { return entry.id == id; });
    if (it == reg.providers.end()) return false;
    reg.providers.erase(it);
    return true;
}

std::optional<ResolvedModelAsset> resolveModelAssetWithSource(
    std::string_view path, std::string_view extension,
    const core::package::ResourceResolveContext& context) {
    if (path.empty() || extension.empty()) return std::nullopt;
    std::vector<ProviderEntry> snapshot;
    {
        auto& reg = providerRegistry();
        std::lock_guard lock(reg.mutex);
        snapshot = reg.providers;
    }
    for (const auto& entry : snapshot) {
        if (entry.contextProvider) {
            if (auto result = entry.contextProvider(path, extension, context)) return result;
        } else if (entry.provider) {
            if (auto result = entry.provider(path, extension))
                return ResolvedModelAsset{std::move(*result), {}};
        }
    }
    return std::nullopt;
}

std::optional<ModelAsset> resolveModelAsset(std::string_view path, std::string_view extension,
                                            const core::package::ResourceResolveContext& context) {
    auto resolved = resolveModelAssetWithSource(path, extension, context);
    if (!resolved) return std::nullopt;
    return std::move(resolved->asset);
}

} // namespace render::model
