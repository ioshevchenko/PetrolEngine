#include "test_main.hpp"
#include "animation/AnimationFormat.hpp"

#include <cstring>
#include <string>
#include <vector>

using namespace animation;

namespace {
bool sameClip(const AnimationClip& a, const AnimationClip& b) {
    if (a.name != b.name || a.duration != b.duration || a.loop != b.loop) return false;
    if (a.rootMotion.enabled != b.rootMotion.enabled ||
        a.rootMotion.targetName != b.rootMotion.targetName ||
        a.rootMotion.targetHash != b.rootMotion.targetHash) return false;
    if (a.tracks.size() != b.tracks.size() || a.triggers.size() != b.triggers.size()) return false;
    for (size_t i = 0; i < a.tracks.size(); ++i) {
        const Track& x = a.tracks[i];
        const Track& y = b.tracks[i];
        if (x.boneNameHash != y.boneNameHash || x.targetName != y.targetName ||
            x.interpolation != y.interpolation || x.startTime != y.startTime ||
            x.duration != y.duration || x.loop != y.loop || x.enabled != y.enabled)
            return false;
        if (x.positionKeys.size() != y.positionKeys.size() ||
            x.rotationKeys.size() != y.rotationKeys.size() ||
            x.scaleKeys.size() != y.scaleKeys.size())
            return false;
        for (size_t k = 0; k < x.positionKeys.size(); ++k) {
            const auto& p = x.positionKeys[k];
            const auto& q = y.positionKeys[k];
            if (p.time != q.time || p.x != q.x || p.y != q.y || p.z != q.z) return false;
        }
        for (size_t k = 0; k < x.rotationKeys.size(); ++k) {
            const auto& p = x.rotationKeys[k];
            const auto& q = y.rotationKeys[k];
            if (p.time != q.time || p.x != q.x || p.y != q.y || p.z != q.z || p.w != q.w)
                return false;
        }
        for (size_t k = 0; k < x.scaleKeys.size(); ++k) {
            const auto& p = x.scaleKeys[k];
            const auto& q = y.scaleKeys[k];
            if (p.time != q.time || p.x != q.x || p.y != q.y || p.z != q.z) return false;
        }
    }
    for (size_t i = 0; i < a.triggers.size(); ++i) {
        const Event& x = a.triggers[i];
        const Event& y = b.triggers[i];
        if (x.time != y.time || x.nameHash != y.nameHash || x.name != y.name ||
            x.payload.has_value() != y.payload.has_value())
            return false;
        if (x.payload && *x.payload != *y.payload) return false;
    }
    return true;
}

bool sameSkeleton(const Skeleton& a, const Skeleton& b) {
    if (a.name != b.name || a.bones.size() != b.bones.size()) return false;
    for (size_t i = 0; i < a.bones.size(); ++i) {
        if (a.bones[i].name != b.bones[i].name ||
            a.bones[i].parent != b.bones[i].parent ||
            a.bones[i].bindLocal != b.bones[i].bindLocal)
            return false;
    }
    return true;
}

AnimationFile makeFullFile() {
    AnimationFile file;
    file.skeleton = Skeleton{};
    file.skeleton->name = "very_long_skeleton_name_" + std::string(300, 's');
    file.skeleton->bones = {
        SkeletonBone{"RootBone", -1, {1,0,0,0, 0,1,0,0, 0,0,1,0, 1,2,3,1}},
        SkeletonBone{"ChildBone_" + std::string(256, 'b'), 0, {-1,0,0,0, 0,1,0,0, 0,0,1,0, 4,5,6,1}},
    };

    AnimationClip clip;
    clip.name = "clip_" + std::string(512, 'n');
    clip.duration = 3.25f;
    clip.loop = false;
    clip.rootMotion.enabled = true;
    clip.rootMotion.targetName = "RootBone_" + std::string(80, 'r');
    clip.rootMotion.targetHash = 0x123456789ABCDEF0ull;

    Track t;
    t.boneNameHash = 0xFEDCBA9876543210ull;
    t.targetName = "Target_" + std::string(200, 't');
    t.interpolation = Interpolation::Linear;
    t.startTime = 0.25f;
    t.duration = 2.5f;
    t.loop = true;
    t.enabled = false;
    t.positionKeys = {{0.f, 1.5f, -2.f, 3.f}, {3.25f, 4.f, 5.f, 6.f}};
    t.rotationKeys = {{0.f, 0.f, 0.f, 0.f, 1.f}, {3.25f, 0.f, 0.70710678f, 0.f, 0.70710678f}};
    t.scaleKeys = {{0.f, 1.f, 1.f, 1.f}, {3.25f, 2.f, 3.f, 4.f}};

    Track emptyTrack;
    emptyTrack.interpolation = Interpolation::Step;
    emptyTrack.targetName = "EmptyTrack";
    emptyTrack.boneNameHash = 42;
    clip.tracks = {t, emptyTrack};

    Event e1;
    e1.time = 0.125f;
    e1.name = "evt_" + std::string(128, 'e');
    e1.nameHash = 0xABCDEF0123456789ull;
    e1.payload = "payload_" + std::string(64, 'p');
    Event e2;
    e2.time = 0.75f;
    e2.name = "evt_empty_payload";
    e2.nameHash = 7;
    e2.payload = std::string(); // present, but empty
    Event e3;
    e3.time = 1.f;
    e3.name = "evt_no_payload";
    e3.nameHash = 8;
    clip.triggers = {e1, e2, e3};

    file.clip = std::move(clip);
    return file;
}
} // namespace

TEST_CASE(engine_animation_format_round_trips_all_fields) {
    const AnimationFile source = makeFullFile();
    const std::vector<uint8_t> bytes = writeAnimationFile(source);
    CHECK(!bytes.empty());
    const ReadResult read = readAnimationFile(bytes);
    CHECK(read.ok());
    CHECK(read.file.skeleton.has_value());
    CHECK(read.file.hasClip);
    if (read.file.skeleton) CHECK(sameSkeleton(*source.skeleton, *read.file.skeleton));
    CHECK(sameClip(source.clip, read.file.clip));

    // Deterministic writer: same input -> same bytes.
    CHECK(writeAnimationFile(source) == bytes);
}

TEST_CASE(engine_animation_format_round_trips_empty_clip) {
    AnimationClip clip;
    const std::vector<uint8_t> bytes = writeAnimationClip(clip);
    CHECK(!bytes.empty());
    const ReadResult read = readAnimationFile(bytes);
    CHECK(read.ok());
    CHECK(!read.file.skeleton.has_value());
    CHECK(sameClip(clip, read.file.clip));
}

TEST_CASE(engine_animation_format_round_trips_clip_only_without_skeleton) {
    AnimationFile file;
    file.hasClip = true;
    file.clip.name = "solo";
    file.clip.duration = 1.5f;
    Track t;
    t.targetName = "Spine";
    t.boneNameHash = 99;
    t.positionKeys = {{0.f, 1.f, 2.f, 3.f}};
    file.clip.tracks.push_back(t);
    const auto bytes = writeAnimationFile(file);
    const auto read = readAnimationFile(bytes);
    CHECK(read.ok());
    CHECK(!read.file.skeleton.has_value());
    CHECK(sameClip(file.clip, read.file.clip));
}

TEST_CASE(engine_animation_format_rejects_bad_magic) {
    auto bytes = writeAnimationClip(makeFullFile().clip);
    bytes[0] ^= 0x20;
    const auto read = readAnimationFile(bytes);
    CHECK(!read.ok());
    CHECK(read.error == FormatError::BadMagic);

    const auto tiny = readAnimationFile(std::span<const uint8_t>{});
    CHECK(!tiny.ok());
    CHECK(tiny.error == FormatError::BadMagic);
}

TEST_CASE(engine_animation_format_rejects_truncated_data) {
    const auto bytes = writeAnimationClip(makeFullFile().clip);
    for (const size_t cut : {size_t(4), size_t(20), bytes.size() / 2, bytes.size() - 1}) {
        if (cut >= bytes.size()) continue;
        const auto read = readAnimationFile(std::span<const uint8_t>(bytes.data(), cut));
        CHECK(!read.ok());
    }
    const auto noHeader = readAnimationFile(std::span<const uint8_t>(bytes.data(), 32));
    CHECK(noHeader.error == FormatError::Truncated);
    const auto shortMagic = readAnimationFile(std::span<const uint8_t>(bytes.data(), 5));
    CHECK(shortMagic.error == FormatError::Truncated);
}

TEST_CASE(engine_animation_format_rejects_unknown_version) {
    auto bytes = writeAnimationClip(makeFullFile().clip);
    const uint32_t version = 99;
    std::memcpy(bytes.data() + 8, &version, sizeof(version));
    const auto read = readAnimationFile(bytes);
    CHECK(!read.ok());
    CHECK(read.error == FormatError::UnsupportedVersion);
}

TEST_CASE(engine_animation_format_rejects_corrupt_checksum) {
    auto bytes = writeAnimationClip(makeFullFile().clip);
    bytes.back() ^= 0xFF;
    const auto read = readAnimationFile(bytes);
    CHECK(!read.ok());
    CHECK(read.error == FormatError::ChecksumMismatch);
}

TEST_CASE(engine_animation_format_rejects_invalid_string_index) {
    // Craft an otherwise valid container with a track target pointing past the string table.
    AnimationFile file;
    file.clip.tracks.push_back(Track{});
    auto bytes = writeAnimationFile(file);
    CHECK(!bytes.empty());
    // String table starts at 56: count(4), len(4), data... Find the track target index by
    // patching the clip section's first track target (after clip header: 4+4+4+4+8+4 = 28 bytes
    // into the clip section).
    const uint32_t clipOff = 0;
    uint32_t clipOffset = 0;
    std::memcpy(&clipOffset, bytes.data() + 44, 4);
    CHECK(clipOffset != 0);
    const size_t targetIndexOffset = clipOffset + 4 + 4 + 4 + 4 + 8 + 4;
    const uint32_t badIndex = 0x7FFFFFFFu;
    std::memcpy(bytes.data() + targetIndexOffset, &badIndex, sizeof(badIndex));
    // Recompute CRC over payload so the string-index check is reached.
    uint32_t crc = 0;
    // Same CRC32 algorithm as the format (zlib polynomial).
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 56; i < bytes.size(); ++i) {
        c ^= bytes[i];
        for (int b = 0; b < 8; ++b) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    crc = ~c;
    std::memcpy(bytes.data() + 24, &crc, sizeof(crc));
    const auto read = readAnimationFile(bytes);
    CHECK(!read.ok());
    CHECK(read.error == FormatError::InvalidStringIndex);
    (void)clipOff;
}
