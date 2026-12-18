#ifndef PETROLENGINE_ANIMATION_LOADER_HPP
#define PETROLENGINE_ANIMATION_LOADER_HPP

#include "AnimationTypes.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>

namespace core::package { class IPackageSource; }

namespace animation {

enum class DecodeStatus {
    Ok = 0,
    NotRecognized,
    Corrupt,
    UnsupportedVersion,
};

struct DecodeResult {
    DecodeStatus status = DecodeStatus::NotRecognized;
    AnimationClip clip;
    std::string error;

    [[nodiscard]] bool ok() const { return status == DecodeStatus::Ok; }
};

// Importer seam: core owns the engine format; external modules can register
// process-wide decoders for other binary formats.
// Decoders are tried in descending priority order and must return NotRecognized
// when the bytes do not belong to their format.
using AnimationDecoder = DecodeResult (*)(std::span<const uint8_t>);
using ExternalAnimationDecoder = AnimationDecoder;

// Registers (or replaces) a decoder under `id`. Higher priority is tried first.
void registerAnimationDecoder(std::string_view id, AnimationDecoder decoder, int priority = 0);

// Removes the decoder registered under `id`. Returns true when one was removed.
bool unregisterAnimationDecoder(std::string_view id);

// Decodes a self-identifying animation byte stream: engine format first, then
// registered external decoders in priority order.
DecodeResult decodeAnimationBytes(std::span<const uint8_t> bytes);

enum class LoadStatus {
    Ok = 0,
    NotFound,
    Corrupt,
    UnsupportedVersion,
    UnknownFormat,
};

const char* loadStatusString(LoadStatus status);

struct LoadResult {
    LoadStatus status = LoadStatus::NotFound;
    std::shared_ptr<const AnimationClip> clip;
    std::string error;

    [[nodiscard]] bool ok() const { return status == LoadStatus::Ok && clip != nullptr; }
};

// Asset-layer animation loader. Reads through IPackageSource/PackageManager by
// (path hash, extension hash), decodes with the core/importer seam and caches
// only successful loads so failures stay retryable (matching existing clip
// caching).
class AnimationLoader {
public:
    LoadResult load(core::package::IPackageSource& source, uint64_t pathHash, uint64_t extensionHash);
    LoadResult loadFromPackageManager(uint64_t pathHash, uint64_t extensionHash);

    // Decodes already-read bytes without touching the cache.
    static LoadResult decodeBytes(std::span<const uint8_t> bytes);

    void clearCache();
    [[nodiscard]] size_t cacheSize() const { return m_cache.size(); }

private:
    struct CacheKey {
        uint64_t pathHash = 0;
        uint64_t extensionHash = 0;
        bool operator==(const CacheKey&) const = default;
    };
    struct CacheKeyHash {
        size_t operator()(const CacheKey& key) const noexcept {
            return std::hash<uint64_t>{}(key.pathHash ^ (key.extensionHash * 0x9E3779B97F4A7C15ull));
        }
    };
    std::unordered_map<CacheKey, std::shared_ptr<const AnimationClip>, CacheKeyHash> m_cache;
};

} // namespace animation

#endif
