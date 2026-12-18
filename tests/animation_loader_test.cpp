#include "test_main.hpp"
#include "animation/AnimationFormat.hpp"
#include "animation/AnimationLoader.hpp"
#include "core/Manager/PackageManager.hpp"
#include "core/Package/IPackageSource.hpp"

#include <cstring>
#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

using namespace animation;

namespace {
struct FakeSource final : core::package::IPackageSource {
    struct Key {
        uint64_t path = 0, ext = 0;
        bool operator==(const Key&) const = default;
    };
    struct KeyHash {
        size_t operator()(const Key& k) const noexcept {
            return std::hash<uint64_t>{}(k.path ^ (k.ext * 0x9E3779B97F4A7C15ull));
        }
    };

    std::unordered_map<Key, std::vector<uint8_t>, KeyHash> files;
    int reads = 0;

    core::package::PackageFormat format() const override { return core::package::PackageFormat::Directory; }
    bool exists(uint64_t path, uint64_t ext) const override { return files.contains({path, ext}); }
    bool has(uint64_t path, uint64_t ext) const override { return exists(path, ext); }
    std::optional<core::package::AssetData> read(uint64_t path, uint64_t ext) override {
        ++reads;
        const auto it = files.find({path, ext});
        if (it == files.end()) return std::nullopt;
        auto owner = std::make_shared<std::vector<uint8_t>>(it->second);
        return core::package::AssetData(std::span<const uint8_t>(*owner), owner);
    }
    std::vector<core::package::AssetRef> findByExtension(uint64_t) const override { return {}; }
    void load(uint64_t) override {}
    void unload(uint64_t) override {}
    bool loaded(uint64_t) const override { return false; }
    bool package_exists(uint64_t) const override { return false; }
};

std::vector<uint8_t> sampleClipBytes() {
    AnimationClip clip;
    clip.name = "cache_clip";
    clip.duration = 2.f;
    Track track;
    track.targetName = "Bone";
    track.boneNameHash = 123;
    track.positionKeys = {{0.f, 1.f, 2.f, 3.f}, {2.f, 4.f, 5.f, 6.f}};
    clip.tracks.push_back(track);
    return writeAnimationClip(clip);
}
} // namespace

TEST_CASE(animation_loader_reads_and_caches_successful_clip) {
    const uint64_t path = 0x1001;
    const uint64_t ext = 0x2001;
    FakeSource source;
    source.files[{path, ext}] = sampleClipBytes();

    AnimationLoader loader;
    const LoadResult first = loader.load(source, path, ext);
    CHECK(first.ok());
    CHECK(first.clip && first.clip->name == "cache_clip");
    CHECK(first.clip && first.clip->tracks.size() == 1);
    CHECK(first.clip && first.clip->tracks[0].targetName == "Bone");
    CHECK(source.reads == 1);
    CHECK(loader.cacheSize() == 1);

    const LoadResult second = loader.load(source, path, ext);
    CHECK(second.ok());
    CHECK(second.clip == first.clip);
    CHECK(source.reads == 1); // served from cache

    loader.clearCache();
    CHECK(loader.cacheSize() == 0);
    const LoadResult third = loader.load(source, path, ext);
    CHECK(third.ok());
    CHECK(source.reads == 2);
}

TEST_CASE(animation_loader_missing_corrupt_version_and_unknown_format_errors) {
    const uint64_t path = 0x3001;
    const uint64_t ext = 0x4001;
    FakeSource source;
    AnimationLoader loader;

    const LoadResult missing = loader.load(source, path, ext);
    CHECK(!missing.ok());
    CHECK(missing.status == LoadStatus::NotFound);

    // Corrupt file must fail and must NOT be cached (retryable).
    source.files[{path, ext}] = {1, 2, 3, 4};
    const LoadResult corrupt = loader.load(source, path, ext);
    CHECK(!corrupt.ok());
    CHECK(corrupt.status == LoadStatus::UnknownFormat);
    CHECK(loader.cacheSize() == 0);
    const int readsAfterCorrupt = source.reads;
    const LoadResult retried = loader.load(source, path, ext);
    CHECK(!retried.ok());
    CHECK(source.reads == readsAfterCorrupt + 1);

    // Broken engine container checksum -> Corrupt.
    auto badChecksum = sampleClipBytes();
    badChecksum.back() ^= 0x55;
    source.files[{path, ext}] = badChecksum;
    const LoadResult checksum = loader.load(source, path, ext);
    CHECK(!checksum.ok());
    CHECK(checksum.status == LoadStatus::Corrupt);
    CHECK(loader.cacheSize() == 0);

    // Unknown version -> UnsupportedVersion.
    auto unknownVersion = sampleClipBytes();
    const uint32_t version = kEngineFormatVersion + 7;
    std::memcpy(unknownVersion.data() + 8, &version, sizeof(version));
    source.files[{path, ext}] = unknownVersion;
    const LoadResult versionResult = loader.load(source, path, ext);
    CHECK(!versionResult.ok());
    CHECK(versionResult.status == LoadStatus::UnsupportedVersion);
    CHECK(loader.cacheSize() == 0);
}

TEST_CASE(animation_loader_reads_through_package_manager) {
    const uint64_t path = 0x5001;
    const uint64_t ext = 0x6001;
    auto source = std::make_unique<FakeSource>();
    source->files[{path, ext}] = sampleClipBytes();
    FakeSource* rawSource = source.get();
    core::manager::PackageManager packages(std::move(source));

    AnimationLoader loader;
    const LoadResult result = loader.loadFromPackageManager(path, ext);
    CHECK(result.ok());
    CHECK(result.clip && result.clip->duration == 2.f);
    CHECK(rawSource->reads == 1);
    const LoadResult cached = loader.loadFromPackageManager(path, ext);
    CHECK(cached.ok());
    CHECK(rawSource->reads == 1);
}

TEST_CASE(animation_decoder_seam_routes_engine_format_and_external_hooks) {
    const auto engineBytes = sampleClipBytes();
    const auto decoded = decodeAnimationBytes(engineBytes);
    CHECK(decoded.ok());
    CHECK(decoded.clip.name == "cache_clip");

    const uint8_t unknownBytes[] = {9, 8, 7, 6};
    const auto unknown = decodeAnimationBytes(unknownBytes);
    CHECK(unknown.status == DecodeStatus::NotRecognized);

    // Register a test hook (removed afterwards).
    unregisterAnimationDecoder("test_animation_hook");
    registerAnimationDecoder("test_animation_hook",
        [](std::span<const uint8_t> data) -> DecodeResult {
            DecodeResult r;
            if (data.size() == 3 && data[0] == 'X' && data[1] == 'Y' && data[2] == 'Z') {
                r.status = DecodeStatus::Ok;
                r.clip.name = "external";
                return r;
            }
            r.status = DecodeStatus::NotRecognized;
            return r;
        });
    const uint8_t extBytes[3] = {'X', 'Y', 'Z'};
    const auto hooked = decodeAnimationBytes(extBytes);
    CHECK(hooked.ok());
    CHECK(hooked.clip.name == "external");
    CHECK(unregisterAnimationDecoder("test_animation_hook"));
}
