#include "AnimationLoader.hpp"
#include "AnimationFormat.hpp"

#include "core/Manager/PackageManager.hpp"
#include "core/Package/IPackageSource.hpp"

#include <algorithm>
#include <mutex>
#include <utility>
#include <vector>

namespace animation {

namespace {

struct DecoderEntry {
    std::string id;
    AnimationDecoder decoder;
    int priority;
    uint64_t sequence;
};

struct DecoderRegistry {
    std::mutex mutex;
    std::vector<DecoderEntry> decoders;
    uint64_t nextSequence = 0;
};

DecoderRegistry& registry() {
    static DecoderRegistry instance;
    return instance;
}

void sortDecoders(std::vector<DecoderEntry>& decoders) {
    std::stable_sort(decoders.begin(), decoders.end(),
                     [](const DecoderEntry& a, const DecoderEntry& b) {
                         if (a.priority != b.priority) return a.priority > b.priority;
                         return a.sequence < b.sequence;
                     });
}

LoadStatus mapDecodeStatus(DecodeStatus status) {
    switch (status) {
        case DecodeStatus::Ok: return LoadStatus::Ok;
        case DecodeStatus::Corrupt: return LoadStatus::Corrupt;
        case DecodeStatus::UnsupportedVersion: return LoadStatus::UnsupportedVersion;
        case DecodeStatus::NotRecognized: return LoadStatus::UnknownFormat;
    }
    return LoadStatus::Corrupt;
}
} // namespace

void registerAnimationDecoder(std::string_view id, AnimationDecoder decoder, int priority) {
    if (!decoder) {
        unregisterAnimationDecoder(id);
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

bool unregisterAnimationDecoder(std::string_view id) {
    auto& reg = registry();
    std::lock_guard lock(reg.mutex);
    const auto it = std::find_if(reg.decoders.begin(), reg.decoders.end(),
                                 [id](const DecoderEntry& entry) { return entry.id == id; });
    if (it == reg.decoders.end()) return false;
    reg.decoders.erase(it);
    return true;
}

DecodeResult decodeAnimationBytes(std::span<const uint8_t> bytes) {
    if (bytes.empty()) {
        DecodeResult result;
        result.status = DecodeStatus::Corrupt;
        result.error = "empty animation data";
        return result;
    }

    if (isEngineFormatMagic(bytes)) {
        ReadResult file = readAnimationFile(bytes);
        DecodeResult result;
        if (!file.ok()) {
            result.status = file.error == FormatError::UnsupportedVersion
                                ? DecodeStatus::UnsupportedVersion
                                : DecodeStatus::Corrupt;
            result.error = std::string(formatErrorString(file.error)) +
                           (file.message.empty() ? std::string() : ": " + file.message);
            return result;
        }
        if (!file.file.hasClip) {
            result.status = DecodeStatus::Corrupt;
            result.error = "engine animation file contains no clip";
            return result;
        }
        result.status = DecodeStatus::Ok;
        result.clip = std::move(file.file.clip);
        return result;
    }

    std::vector<AnimationDecoder> snapshot;
    {
        auto& reg = registry();
        std::lock_guard lock(reg.mutex);
        snapshot.reserve(reg.decoders.size());
        for (const auto& entry : reg.decoders)
            snapshot.push_back(entry.decoder);
    }
    for (const auto decoder : snapshot) {
        DecodeResult decoded = decoder(bytes);
        if (decoded.status != DecodeStatus::NotRecognized) return decoded;
    }

    DecodeResult result;
    result.status = DecodeStatus::NotRecognized;
    result.error = "unrecognized animation format";
    return result;
}

const char* loadStatusString(LoadStatus status) {
    switch (status) {
        case LoadStatus::Ok: return "ok";
        case LoadStatus::NotFound: return "not found";
        case LoadStatus::Corrupt: return "corrupt";
        case LoadStatus::UnsupportedVersion: return "unsupported version";
        case LoadStatus::UnknownFormat: return "unknown format";
    }
    return "unknown";
}

LoadResult AnimationLoader::decodeBytes(std::span<const uint8_t> bytes) {
    DecodeResult decoded = decodeAnimationBytes(bytes);
    LoadResult result;
    result.status = mapDecodeStatus(decoded.status);
    result.error = std::move(decoded.error);
    if (decoded.ok())
        result.clip = std::make_shared<const AnimationClip>(std::move(decoded.clip));
    return result;
}

LoadResult AnimationLoader::load(core::package::IPackageSource& source,
                                 uint64_t pathHash, uint64_t extensionHash) {
    const CacheKey key{pathHash, extensionHash};
    if (const auto it = m_cache.find(key); it != m_cache.end()) {
        LoadResult result;
        result.status = LoadStatus::Ok;
        result.clip = it->second;
        return result;
    }

    std::optional<core::package::AssetData> bytes = source.read(pathHash, extensionHash);
    if (!bytes) {
        LoadResult result;
        result.status = LoadStatus::NotFound;
        result.error = "animation resource not found";
        return result;
    }
    if (bytes->empty()) {
        LoadResult result;
        result.status = LoadStatus::Corrupt;
        result.error = "animation resource is empty";
        return result;
    }

    LoadResult result = decodeBytes(bytes->bytes());
    if (result.ok()) m_cache.emplace(key, result.clip);
    return result;
}

LoadResult AnimationLoader::loadFromPackageManager(uint64_t pathHash, uint64_t extensionHash) {
    auto* manager = core::manager::PackageManager::instance();
    if (!manager) {
        LoadResult result;
        result.status = LoadStatus::NotFound;
        result.error = "package manager is not initialized";
        return result;
    }
    const CacheKey key{pathHash, extensionHash};
    if (const auto it = m_cache.find(key); it != m_cache.end()) {
        LoadResult result;
        result.status = LoadStatus::Ok;
        result.clip = it->second;
        return result;
    }
    auto bytes = manager->read(pathHash, extensionHash);
    if (!bytes) {
        LoadResult result;
        result.status = LoadStatus::NotFound;
        result.error = "animation resource not found";
        return result;
    }
    if (bytes->empty()) {
        LoadResult result;
        result.status = LoadStatus::Corrupt;
        result.error = "animation resource is empty";
        return result;
    }
    LoadResult result = decodeBytes(bytes->bytes());
    if (result.ok()) m_cache.emplace(key, result.clip);
    return result;
}

void AnimationLoader::clearCache() { m_cache.clear(); }

} // namespace animation
