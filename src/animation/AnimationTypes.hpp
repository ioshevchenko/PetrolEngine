#ifndef PETROLENGINE_ANIMATION_TYPES_HPP
#define PETROLENGINE_ANIMATION_TYPES_HPP

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace animation {

// Neutral, CPU-side animation data. Nothing in this header knows about package
// formats, XML or rendering backends. Targets are identified by their
// authored node/bone name; the hash fields are optional cached lookup keys kept
// for the runtime's hash-based pose blending and for legacy callers.

enum class Interpolation : uint8_t {
    Step = 0,
    Linear = 1,
    CubicHermite = 2,
};

struct TranslationKey {
    float time = 0.f;
    float x = 0.f, y = 0.f, z = 0.f;
};
using PositionKeyframe = TranslationKey;

struct RotationKey {
    float time = 0.f;
    float x = 0.f, y = 0.f, z = 0.f, w = 1.f;
};
using RotationKeyframe = RotationKey;

struct ScaleKey {
    float time = 0.f;
    float x = 1.f, y = 1.f, z = 1.f;
};

struct Track {
    // Cached hash of the target name. Kept first (and named boneNameHash) so
    // existing aggregate initializers and runtime pose masks stay source
    // compatible.
    uint64_t boneNameHash = 0;
    std::vector<TranslationKey> positionKeys;
    std::vector<RotationKey> rotationKeys;

    // Neutral additions.
    std::vector<ScaleKey> scaleKeys;
    std::string targetName;
    Interpolation interpolation = Interpolation::CubicHermite;

    // Optional metadata carried by model-embedded object tracks.
    float startTime = 0.f;
    float duration = 0.f;
    bool loop = false;
    bool enabled = true;
};

struct Event {
    // Normalized clip phase in [0,1].
    float time = 0.f;
    uint64_t nameHash = 0;
    std::string name;
    std::optional<std::string> payload;
};
using AnimationTrigger = Event;

struct RootMotionInfo {
    bool enabled = false;
    std::string targetName;
    uint64_t targetHash = 0;
};

struct AnimationClip {
    float duration = 0.f;
    std::vector<Track> tracks;
    std::vector<Event> triggers;

    // Neutral additions.
    std::string name;
    bool loop = true;
    RootMotionInfo rootMotion;
};

struct SkeletonBone {
    std::string name;
    int32_t parent = -1;
    std::array<float, 16> bindLocal = {
        1.f, 0.f, 0.f, 0.f,
        0.f, 1.f, 0.f, 0.f,
        0.f, 0.f, 1.f, 0.f,
        0.f, 0.f, 0.f, 1.f,
    };
};

struct Skeleton {
    std::string name;
    std::vector<SkeletonBone> bones;
};

// One animation file carries one clip and, optionally, the skeleton it was
// authored for. The engine format stores this document.
struct AnimationFile {
    std::optional<Skeleton> skeleton;
    AnimationClip clip;
    bool hasClip = true;
};

} // namespace animation

#endif
