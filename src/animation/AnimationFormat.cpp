#include "AnimationFormat.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <unordered_map>

namespace animation {

namespace {

constexpr uint32_t kHeaderSize = 56;
constexpr uint32_t kNoString = 0xFFFFFFFFu;
constexpr uint32_t kFlagHasSkeleton = 1u << 0;
constexpr uint32_t kFlagHasClip = 1u << 1;
constexpr uint32_t kClipFlagLoop = 1u << 0;
constexpr uint32_t kClipFlagRootMotion = 1u << 1;
constexpr uint32_t kTrackFlagEnabled = 1u << 0;
constexpr uint32_t kTrackFlagLoop = 1u << 1;

constexpr uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t size) {
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

struct Writer {
    std::vector<uint8_t> out;

    void u8(uint8_t v) { out.push_back(v); }
    void u32(uint32_t v) {
        out.push_back(static_cast<uint8_t>(v & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    }
    void i32(int32_t v) { u32(static_cast<uint32_t>(v)); }
    void u64(uint64_t v) {
        u32(static_cast<uint32_t>(v & 0xFFFFFFFFu));
        u32(static_cast<uint32_t>((v >> 32) & 0xFFFFFFFFu));
    }
    void f32(float v) {
        uint32_t bits = 0;
        std::memcpy(&bits, &v, sizeof(bits));
        u32(bits);
    }
};

struct Reader {
    std::span<const uint8_t> data;
    size_t pos = 0;

    [[nodiscard]] size_t remaining() const { return data.size() - pos; }
    [[nodiscard]] bool need(size_t n) const { return n <= remaining(); }

    bool u8(uint8_t& v) {
        if (!need(1)) return false;
        v = data[pos++];
        return true;
    }
    bool u32(uint32_t& v) {
        if (!need(4)) return false;
        v = static_cast<uint32_t>(data[pos]) |
            (static_cast<uint32_t>(data[pos + 1]) << 8) |
            (static_cast<uint32_t>(data[pos + 2]) << 16) |
            (static_cast<uint32_t>(data[pos + 3]) << 24);
        pos += 4;
        return true;
    }
    bool i32(int32_t& v) {
        uint32_t raw = 0;
        if (!u32(raw)) return false;
        v = static_cast<int32_t>(raw);
        return true;
    }
    bool u64(uint64_t& v) {
        uint32_t lo = 0, hi = 0;
        if (!u32(lo) || !u32(hi)) return false;
        v = static_cast<uint64_t>(lo) | (static_cast<uint64_t>(hi) << 32);
        return true;
    }
    bool f32(float& v) {
        uint32_t bits = 0;
        if (!u32(bits)) return false;
        std::memcpy(&v, &bits, sizeof(v));
        return true;
    }
    bool bytes(void* dst, size_t n) {
        if (!need(n)) return false;
        std::memcpy(dst, data.data() + pos, n);
        pos += n;
        return true;
    }
};

struct StringTableBuilder {
    std::vector<std::string> strings;
    std::unordered_map<std::string, uint32_t> index;

    uint32_t add(const std::string& s) {
        const auto it = index.find(s);
        if (it != index.end()) return it->second;
        if (strings.size() >= kNoString) return kNoString;
        const uint32_t i = static_cast<uint32_t>(strings.size());
        strings.push_back(s);
        index.emplace(s, i);
        return i;
    }
};

bool readStringIndex(const Reader& r, uint32_t index, const std::vector<std::string>& table,
                     std::string& out, FormatError& error) {
    if (index == kNoString) {
        out.clear();
        return true;
    }
    if (index >= table.size()) {
        error = FormatError::InvalidStringIndex;
        return false;
    }
    out = table[index];
    return true;
}

ReadResult makeError(FormatError error, const char* message) {
    ReadResult result;
    result.error = error;
    result.message = message ? message : "";
    return result;
}

} // namespace

const char* formatErrorString(FormatError error) {
    switch (error) {
        case FormatError::Ok: return "ok";
        case FormatError::BadMagic: return "bad magic";
        case FormatError::Truncated: return "truncated";
        case FormatError::UnsupportedVersion: return "unsupported version";
        case FormatError::ChecksumMismatch: return "checksum mismatch";
        case FormatError::Bounds: return "out-of-bounds section";
        case FormatError::InvalidData: return "invalid data";
        case FormatError::InvalidStringIndex: return "invalid string index";
        case FormatError::TooLarge: return "data too large";
    }
    return "unknown error";
}

bool isEngineFormatMagic(std::span<const uint8_t> bytes) {
    if (bytes.empty()) return false;
    const size_t n = std::min<size_t>(bytes.size(), sizeof(kEngineFormatMagic));
    return std::memcmp(bytes.data(), kEngineFormatMagic, n) == 0;
}

std::vector<uint8_t> writeAnimationFile(const AnimationFile& file) {
    StringTableBuilder strings;

    // Build sections first so the string table contains every referenced string.
    Writer skeletonSection;
    if (file.skeleton) {
        const Skeleton& sk = *file.skeleton;
        if (sk.bones.size() > std::numeric_limits<uint32_t>::max()) return {};
        skeletonSection.u32(strings.add(sk.name));
        skeletonSection.u32(static_cast<uint32_t>(sk.bones.size()));
        for (const auto& bone : sk.bones) {
            skeletonSection.u32(strings.add(bone.name));
            skeletonSection.i32(bone.parent);
            for (float v : bone.bindLocal) skeletonSection.f32(v);
        }
    }

    Writer clipSection;
    if (file.hasClip) {
        const AnimationClip& clip = file.clip;
        if (clip.tracks.size() > std::numeric_limits<uint32_t>::max() ||
            clip.triggers.size() > std::numeric_limits<uint32_t>::max()) return {};

        uint32_t clipFlags = 0;
        if (clip.loop) clipFlags |= kClipFlagLoop;
        if (clip.rootMotion.enabled) clipFlags |= kClipFlagRootMotion;
        clipSection.u32(strings.add(clip.name));
        clipSection.f32(clip.duration);
        clipSection.u32(clipFlags);
        clipSection.u32(strings.add(clip.rootMotion.targetName));
        clipSection.u64(clip.rootMotion.targetHash);
        clipSection.u32(static_cast<uint32_t>(clip.tracks.size()));

        for (const Track& track : clip.tracks) {
            if (track.positionKeys.size() > std::numeric_limits<uint32_t>::max() ||
                track.rotationKeys.size() > std::numeric_limits<uint32_t>::max() ||
                track.scaleKeys.size() > std::numeric_limits<uint32_t>::max()) return {};
            clipSection.u32(strings.add(track.targetName));
            clipSection.u64(track.boneNameHash);
            clipSection.u32(static_cast<uint32_t>(track.interpolation));
            uint32_t trackFlags = 0;
            if (track.enabled) trackFlags |= kTrackFlagEnabled;
            if (track.loop) trackFlags |= kTrackFlagLoop;
            clipSection.u32(trackFlags);
            clipSection.f32(track.startTime);
            clipSection.f32(track.duration);

            clipSection.u32(static_cast<uint32_t>(track.positionKeys.size()));
            for (const auto& k : track.positionKeys) {
                clipSection.f32(k.time);
                clipSection.f32(k.x);
                clipSection.f32(k.y);
                clipSection.f32(k.z);
            }
            clipSection.u32(static_cast<uint32_t>(track.rotationKeys.size()));
            for (const auto& k : track.rotationKeys) {
                clipSection.f32(k.time);
                clipSection.f32(k.x);
                clipSection.f32(k.y);
                clipSection.f32(k.z);
                clipSection.f32(k.w);
            }
            clipSection.u32(static_cast<uint32_t>(track.scaleKeys.size()));
            for (const auto& k : track.scaleKeys) {
                clipSection.f32(k.time);
                clipSection.f32(k.x);
                clipSection.f32(k.y);
                clipSection.f32(k.z);
            }
        }

        clipSection.u32(static_cast<uint32_t>(clip.triggers.size()));
        for (const Event& event : clip.triggers) {
            clipSection.f32(event.time);
            clipSection.u32(strings.add(event.name));
            clipSection.u64(event.nameHash);
            if (event.payload) clipSection.u32(strings.add(*event.payload));
            else clipSection.u32(kNoString);
        }
    }

    // Serialize the string table.
    std::vector<uint8_t> stringSection;
    {
        Writer sw;
        if (strings.strings.size() > std::numeric_limits<uint32_t>::max()) return {};
        sw.u32(static_cast<uint32_t>(strings.strings.size()));
        for (const std::string& s : strings.strings) {
            if (s.size() > std::numeric_limits<uint32_t>::max()) return {};
            sw.u32(static_cast<uint32_t>(s.size()));
            sw.out.insert(sw.out.end(), reinterpret_cast<const uint8_t*>(s.data()),
                          reinterpret_cast<const uint8_t*>(s.data()) + s.size());
        }
        stringSection = std::move(sw.out);
    }

    const size_t total = static_cast<size_t>(kHeaderSize) + stringSection.size() +
        skeletonSection.out.size() + clipSection.out.size();
    if (total > std::numeric_limits<uint32_t>::max()) return {};

    const uint32_t stringOff = kHeaderSize;
    const uint32_t stringSize = static_cast<uint32_t>(stringSection.size());
    uint32_t cursor = stringOff + stringSize;
    const uint32_t skeletonOff = file.skeleton ? cursor : 0u;
    const uint32_t skeletonSize = static_cast<uint32_t>(skeletonSection.out.size());
    cursor += skeletonSize;
    const uint32_t clipOff = file.hasClip ? cursor : 0u;
    const uint32_t clipSize = static_cast<uint32_t>(clipSection.out.size());
    cursor += clipSize;

    uint32_t flags = 0;
    if (file.skeleton) flags |= kFlagHasSkeleton;
    if (file.hasClip) flags |= kFlagHasClip;

    Writer out;
    out.out.resize(kHeaderSize, 0);
    out.out.insert(out.out.end(), stringSection.begin(), stringSection.end());
    out.out.insert(out.out.end(), skeletonSection.out.begin(), skeletonSection.out.end());
    out.out.insert(out.out.end(), clipSection.out.begin(), clipSection.out.end());

    const uint32_t crc = crc32Update(0, out.out.data() + kHeaderSize, out.out.size() - kHeaderSize);

    Writer header;
    header.out.insert(header.out.end(), std::begin(kEngineFormatMagic), std::end(kEngineFormatMagic));
    header.u32(kEngineFormatVersion);
    header.u32(kHeaderSize);
    header.u32(static_cast<uint32_t>(out.out.size()));
    header.u32(flags);
    header.u32(crc);
    header.u32(stringOff);
    header.u32(stringSize);
    header.u32(skeletonOff);
    header.u32(skeletonSize);
    header.u32(clipOff);
    header.u32(clipSize);
    header.u32(0); // reserved

    std::memcpy(out.out.data(), header.out.data(), kHeaderSize);
    return out.out;
}

std::vector<uint8_t> writeAnimationClip(const AnimationClip& clip) {
    AnimationFile file;
    file.clip = clip;
    file.hasClip = true;
    return writeAnimationFile(file);
}

ReadResult readAnimationFile(std::span<const uint8_t> bytes) {
    if (bytes.size() < sizeof(kEngineFormatMagic)) {
        if (isEngineFormatMagic(bytes)) return makeError(FormatError::Truncated, "truncated header");
        return makeError(FormatError::BadMagic, "file too short for magic");
    }
    if (std::memcmp(bytes.data(), kEngineFormatMagic, sizeof(kEngineFormatMagic)) != 0)
        return makeError(FormatError::BadMagic, "magic mismatch");
    if (bytes.size() < kHeaderSize)
        return makeError(FormatError::Truncated, "truncated header");

    Reader header{bytes.subspan(0, kHeaderSize)};
    header.pos = sizeof(kEngineFormatMagic);
    uint32_t version = 0, headerSize = 0, totalSize = 0, flags = 0, crc = 0;
    uint32_t stringOff = 0, stringSize = 0, skeletonOff = 0, skeletonSize = 0;
    uint32_t clipOff = 0, clipSize = 0, reserved = 0;
    if (!header.u32(version) || !header.u32(headerSize) || !header.u32(totalSize) ||
        !header.u32(flags) || !header.u32(crc) ||
        !header.u32(stringOff) || !header.u32(stringSize) ||
        !header.u32(skeletonOff) || !header.u32(skeletonSize) ||
        !header.u32(clipOff) || !header.u32(clipSize) || !header.u32(reserved)) {
        return makeError(FormatError::Truncated, "truncated header");
    }

    if (version != kEngineFormatVersion)
        return makeError(FormatError::UnsupportedVersion, "unsupported engine animation version");
    if (headerSize != kHeaderSize || reserved != 0)
        return makeError(FormatError::InvalidData, "invalid header fields");
    if (flags & ~(kFlagHasSkeleton | kFlagHasClip))
        return makeError(FormatError::InvalidData, "unknown header flags");
    if (totalSize != bytes.size()) {
        if (totalSize > bytes.size())
            return makeError(FormatError::Truncated, "file shorter than declared size");
        return makeError(FormatError::InvalidData, "file longer than declared size");
    }
    if (bytes.size() < kHeaderSize)
        return makeError(FormatError::Truncated, "truncated header");

    const uint32_t actualCrc = crc32Update(0, bytes.data() + kHeaderSize, bytes.size() - kHeaderSize);
    if (actualCrc != crc)
        return makeError(FormatError::ChecksumMismatch, "payload checksum mismatch");

    const bool hasSkeleton = (flags & kFlagHasSkeleton) != 0;
    const bool hasClip = (flags & kFlagHasClip) != 0;
    if (!hasClip)
        return makeError(FormatError::InvalidData, "animation file has no clip");

    // Strict canonical section layout: header | string table | skeleton | clip.
    if (stringOff != kHeaderSize)
        return makeError(FormatError::Bounds, "string table does not start after header");
    const uint64_t stringEnd = static_cast<uint64_t>(stringOff) + stringSize;
    if (stringEnd > bytes.size())
        return makeError(FormatError::Bounds, "string table exceeds file");
    uint64_t cursor = stringEnd;
    if (hasSkeleton) {
        if (skeletonOff != cursor)
            return makeError(FormatError::Bounds, "skeleton section offset mismatch");
        const uint64_t end = static_cast<uint64_t>(skeletonOff) + skeletonSize;
        if (end > bytes.size())
            return makeError(FormatError::Bounds, "skeleton section exceeds file");
        cursor = end;
    } else if (skeletonOff != 0 || skeletonSize != 0) {
        return makeError(FormatError::InvalidData, "skeleton fields set without flag");
    }
    if (!hasClip) {
        if (clipOff != 0 || clipSize != 0)
            return makeError(FormatError::InvalidData, "clip fields set without flag");
    } else {
        if (clipOff != cursor)
            return makeError(FormatError::Bounds, "clip section offset mismatch");
        const uint64_t end = static_cast<uint64_t>(clipOff) + clipSize;
        if (end != bytes.size())
            return makeError(FormatError::Bounds, "clip section does not end at file end");
    }

    // Parse string table.
    std::vector<std::string> stringTable;
    {
        Reader r{bytes.subspan(stringOff, stringSize)};
        uint32_t count = 0;
        if (!r.u32(count)) return makeError(FormatError::Bounds, "truncated string table");
        if (static_cast<uint64_t>(count) > r.remaining() / 4 + 1)
            return makeError(FormatError::Bounds, "string count exceeds section");
        stringTable.reserve(count);
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t len = 0;
            if (!r.u32(len)) return makeError(FormatError::Bounds, "truncated string length");
            if (!r.need(len)) return makeError(FormatError::Bounds, "truncated string data");
            std::string s(reinterpret_cast<const char*>(r.data.data() + r.pos), len);
            r.pos += len;
            stringTable.push_back(std::move(s));
        }
        if (r.pos != r.data.size())
            return makeError(FormatError::InvalidData, "trailing bytes in string table");
    }

    ReadResult result;
    result.file.hasClip = true;

    if (hasSkeleton) {
        Reader r{bytes.subspan(skeletonOff, skeletonSize)};
        uint32_t nameIndex = 0, boneCount = 0;
        if (!r.u32(nameIndex) || !r.u32(boneCount))
            return makeError(FormatError::Bounds, "truncated skeleton header");
        FormatError err = FormatError::Ok;
        Skeleton skeleton;
        if (!readStringIndex(r, nameIndex, stringTable, skeleton.name, err))
            return makeError(err, "invalid skeleton name index");
        constexpr uint64_t minBoneBytes = 4 + 4 + 16 * 4;
        if (static_cast<uint64_t>(boneCount) > r.remaining() / minBoneBytes)
            return makeError(FormatError::Bounds, "bone count exceeds skeleton section");
        skeleton.bones.reserve(boneCount);
        for (uint32_t i = 0; i < boneCount; ++i) {
            SkeletonBone bone;
            uint32_t boneNameIndex = 0;
            if (!r.u32(boneNameIndex) || !r.i32(bone.parent))
                return makeError(FormatError::Bounds, "truncated skeleton bone");
            if (!readStringIndex(r, boneNameIndex, stringTable, bone.name, err))
                return makeError(err, "invalid bone name index");
            for (float& v : bone.bindLocal)
                if (!r.f32(v)) return makeError(FormatError::Bounds, "truncated bind pose");
            if (bone.parent < -1 || bone.parent >= static_cast<int32_t>(boneCount) ||
                bone.parent == static_cast<int32_t>(i))
                return makeError(FormatError::InvalidData, "invalid bone parent");
            skeleton.bones.push_back(std::move(bone));
        }
        if (r.pos != r.data.size())
            return makeError(FormatError::InvalidData, "trailing bytes in skeleton section");
        result.file.skeleton = std::move(skeleton);
    }

    {
        Reader r{bytes.subspan(clipOff, clipSize)};
        AnimationClip clip;
        uint32_t nameIndex = 0, clipFlags = 0, rootNameIndex = 0;
        uint64_t rootHash = 0;
        if (!r.u32(nameIndex) || !r.f32(clip.duration) || !r.u32(clipFlags) ||
            !r.u32(rootNameIndex) || !r.u64(rootHash))
            return makeError(FormatError::Bounds, "truncated clip header");
        FormatError err = FormatError::Ok;
        if (!readStringIndex(r, nameIndex, stringTable, clip.name, err))
            return makeError(err, "invalid clip name index");
        if (clipFlags & ~(kClipFlagLoop | kClipFlagRootMotion))
            return makeError(FormatError::InvalidData, "unknown clip flags");
        clip.loop = (clipFlags & kClipFlagLoop) != 0;
        clip.rootMotion.enabled = (clipFlags & kClipFlagRootMotion) != 0;
        if (!readStringIndex(r, rootNameIndex, stringTable, clip.rootMotion.targetName, err))
            return makeError(err, "invalid root motion target index");
        clip.rootMotion.targetHash = rootHash;

        uint32_t trackCount = 0;
        if (!r.u32(trackCount))
            return makeError(FormatError::Bounds, "truncated track count");
        // Minimum track header = name(4) + hash(8) + interp(4) + flags(4) + start/end(8) + 3 counts(12)
        constexpr uint64_t minTrackBytes = 4 + 8 + 4 + 4 + 4 + 4 + 12;
        if (static_cast<uint64_t>(trackCount) > r.remaining() / minTrackBytes)
            return makeError(FormatError::Bounds, "track count exceeds clip section");
        clip.tracks.reserve(trackCount);
        for (uint32_t ti = 0; ti < trackCount; ++ti) {
            Track track;
            uint32_t targetIndex = 0, interpolation = 0, trackFlags = 0;
            if (!r.u32(targetIndex) || !r.u64(track.boneNameHash) || !r.u32(interpolation) ||
                !r.u32(trackFlags) || !r.f32(track.startTime) || !r.f32(track.duration))
                return makeError(FormatError::Bounds, "truncated track header");
            if (!readStringIndex(r, targetIndex, stringTable, track.targetName, err))
                return makeError(err, "invalid track target index");
            if (interpolation > static_cast<uint32_t>(Interpolation::CubicHermite))
                return makeError(FormatError::InvalidData, "unknown interpolation");
            track.interpolation = static_cast<Interpolation>(interpolation);
            if (trackFlags & ~(kTrackFlagEnabled | kTrackFlagLoop))
                return makeError(FormatError::InvalidData, "unknown track flags");
            track.enabled = (trackFlags & kTrackFlagEnabled) != 0;
            track.loop = (trackFlags & kTrackFlagLoop) != 0;

            uint32_t count = 0;
            if (!r.u32(count) || static_cast<uint64_t>(count) > r.remaining() / 16)
                return makeError(FormatError::Bounds, "translation key count exceeds section");
            track.positionKeys.reserve(count);
            for (uint32_t k = 0; k < count; ++k) {
                TranslationKey key;
                if (!r.f32(key.time) || !r.f32(key.x) || !r.f32(key.y) || !r.f32(key.z))
                    return makeError(FormatError::Bounds, "truncated translation key");
                track.positionKeys.push_back(key);
            }

            if (!r.u32(count) || static_cast<uint64_t>(count) > r.remaining() / 20)
                return makeError(FormatError::Bounds, "rotation key count exceeds section");
            track.rotationKeys.reserve(count);
            for (uint32_t k = 0; k < count; ++k) {
                RotationKey key;
                if (!r.f32(key.time) || !r.f32(key.x) || !r.f32(key.y) ||
                    !r.f32(key.z) || !r.f32(key.w))
                    return makeError(FormatError::Bounds, "truncated rotation key");
                track.rotationKeys.push_back(key);
            }

            if (!r.u32(count) || static_cast<uint64_t>(count) > r.remaining() / 16)
                return makeError(FormatError::Bounds, "scale key count exceeds section");
            track.scaleKeys.reserve(count);
            for (uint32_t k = 0; k < count; ++k) {
                ScaleKey key;
                if (!r.f32(key.time) || !r.f32(key.x) || !r.f32(key.y) || !r.f32(key.z))
                    return makeError(FormatError::Bounds, "truncated scale key");
                track.scaleKeys.push_back(key);
            }
            clip.tracks.push_back(std::move(track));
        }

        uint32_t eventCount = 0;
        if (!r.u32(eventCount) ||
            static_cast<uint64_t>(eventCount) > r.remaining() / 20)
            return makeError(FormatError::Bounds, "event count exceeds section");
        clip.triggers.reserve(eventCount);
        for (uint32_t ei = 0; ei < eventCount; ++ei) {
            Event event;
            uint32_t eventNameIndex = 0, payloadIndex = 0;
            if (!r.f32(event.time) || !r.u32(eventNameIndex) || !r.u64(event.nameHash) ||
                !r.u32(payloadIndex))
                return makeError(FormatError::Bounds, "truncated event");
            if (!readStringIndex(r, eventNameIndex, stringTable, event.name, err))
                return makeError(err, "invalid event name index");
            std::string payload;
            const bool hasPayload = payloadIndex != kNoString;
            if (!readStringIndex(r, payloadIndex, stringTable, payload, err))
                return makeError(err, "invalid event payload index");
            if (hasPayload) event.payload = std::move(payload);
            clip.triggers.push_back(std::move(event));
        }
        if (r.pos != r.data.size())
            return makeError(FormatError::InvalidData, "trailing bytes in clip section");
        result.file.clip = std::move(clip);
    }

    return result;
}

} // namespace animation
