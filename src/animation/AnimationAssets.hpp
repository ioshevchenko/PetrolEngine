#ifndef PETROLENGINE_ANIMATION_ASSETS_HPP
#define PETROLENGINE_ANIMATION_ASSETS_HPP

// Neutral, CPU-only animation asset descriptors consumed by the animation state machine. External
// modules register decoders that turn their source format into these structs;
// nothing here knows about XML, package formats or scripting.

#include "AnimationExpression.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace animation {

// Authored animation frame rate: frame-based blend/key/time values are authored at 30 fps.
inline constexpr float kAuthoredFramesPerSecond = 30.0f;

// Group flags of an animatable set: flagged bones are groups, and the last alignment bone is the
// set's root/alignment group. alignmentHash 0 / null pointer means no definition root group.
struct RootGroup {
    uint64_t alignmentHash = 0;
    std::unordered_set<uint64_t> flagged;
};

// Per-bone blend weights resolved from a definition's blend set.
struct BoneMask {
    std::unordered_map<uint64_t, float> weights;   // boneNameHash -> weight
    float defaultWeight = 0.f;
    [[nodiscard]] float weightFor(uint64_t boneHash) const {
        const auto it = weights.find(boneHash);
        return it != weights.end() ? it->second : defaultWeight;
    }
};

// One blend row: `byAlias` matches bone alias lists; otherwise matches the bone name hash.
struct BlendSetEntry {
    bool byAlias = true;
    uint64_t key = 0;
    float weight = 1.f;
};

inline BoneMask resolveBlendSet(const std::vector<BlendSetEntry>& rows,
                                const std::unordered_map<uint64_t, std::vector<uint64_t>>& boneAliases) {
    BoneMask mask;
    mask.defaultWeight = 0.f;
    for (const auto& [boneHash, aliases] : boneAliases) {
        float w = 0.f;
        for (const auto& row : rows) {
            bool hit;
            if (row.byAlias)
                hit = std::find(aliases.begin(), aliases.end(), row.key) != aliases.end();
            else
                hit = (row.key == boneHash);
            if (hit) w = row.weight;   // document order, last match wins
        }
        mask.weights[boneHash] = w;
    }
    return mask;
}

// One bone weight row of an IK modifier definition.
struct IkBoneWeight {
    uint64_t boneHash = 0;
    float rotate = 0.f;
    float translate = 0.f;
    float maxRotate = 10000.f;
    float maxTranslate = 10000.f;
    bool hasAxis = false;
    float axisX = 0.f, axisY = 0.f, axisZ = 1.f;
};

// One mirror pair of a mirror modifier definition.
struct MirrorPair {
    enum class Transform { Plain, Root, Inverse };
    uint64_t first = 0;
    uint64_t second = 0;
    Transform transform = Transform::Plain;
};

// One parsed modifier definition (IK or mirror). `serial` is assigned by the consuming runtime in
// parse order; decoders leave it 0.
struct IkModifier {
    uint64_t name = 0;
    uint64_t targetName = 0;
    std::vector<IkBoneWeight> bones;
    float blendIn = 0.f;
    float blendOut = 0.f;
    int iterations = 1;
    uint32_t serial = 0;
    bool hasPositioner = false;
    bool hasRotator = false;
    enum class Kind { Ik, Mirror };
    Kind kind = Kind::Ik;
    std::vector<MirrorPair> mirrorPairs;
};

// Decoded subset alias table entry.
struct AnimationSubsetEntry {
    uint64_t nameHash = 0;
    uint64_t pathHash = 0;
    bool excludesRootPoint = false;
    bool hasBlendSetName = false;
    uint64_t blendSetNameHash = 0;
};

struct AnimationSubsetAsset {
    std::vector<AnimationSubsetEntry> entries;
};

struct AnimationAnimationSetAsset {
    uint64_t nameHash = 0;
    std::vector<uint64_t> subsetPaths;
};

struct AnimationDefinitionAsset {
    std::vector<AnimationAnimationSetAsset> animationSets;
    // Resolved per-definition blend masks in document order (duplicates overwrite on apply).
    std::vector<std::pair<uint64_t, BoneMask>> blendSets;
    // Group flags of the last parsed animatable set; null when the definition has none.
    std::shared_ptr<const RootGroup> rootGroup;
    // Recognized IK/mirror modifiers in document order (including IK modifiers with no bones, so
    // the consumer can preserve its global parse-serial counter).
    std::vector<IkModifier> modifiers;
};

enum class StateKind : uint8_t { Single, Mix, Empty, TimeBlend, Snapshot, Template, Unknown };
enum class KeyAt : uint8_t { Enter, Exit, Trigger, Loop, FullBlend, Time };
enum class KeyTimebase : uint8_t { Seconds, Frames, Relative };

struct AnimStateKeyAsset {
    KeyAt at = KeyAt::Enter;
    KeyTimebase timebase = KeyTimebase::Seconds;
    float time = 0.f;
    std::string callback;
    std::string className;
    std::string param1, param2, param3;
    std::string trigger;
    // Extension assignment key payload: extension key/value pair (no callback).
    std::string extKey, extValue;
};

struct StateAnimAsset {
    uint64_t name = 0;
    uint64_t weight = 0;
    std::string weightExpression;
    std::shared_ptr<const AnimExpression> weightProgram;
    bool excludesRoot = false;
    bool fullBodyRoot = false;
    uint64_t blendSet = 0;
    std::optional<float> fixedTime;
    std::shared_ptr<const AnimExpression> timeProgram;
    bool contributesToLength = true;
};

struct TransitionAltAsset {
    uint64_t target = 0;
    std::string weightExpr;
    std::shared_ptr<const AnimExpression> weightProgram;
};

struct BlendFromAsset {
    std::unordered_map<uint64_t, float> exact;
    std::vector<std::pair<uint64_t, float>> groups;
};

struct StateAsset {
    std::string name;
    bool loop = false;
    uint64_t animName = 0;
    uint64_t exitState = 0;
    std::vector<std::pair<uint64_t, float>> exits;
    float speed = 1.f;
    std::shared_ptr<const AnimExpression> speedProgram;
    uint64_t segment = 0;
    std::vector<StateAnimAsset> anims;
    std::vector<AnimStateKeyAsset> keys;
    std::vector<std::pair<uint64_t, float>> paramDefaults;
    std::vector<uint64_t> blocks;
    std::unordered_map<uint64_t, std::vector<TransitionAltAsset>> transitions;
    BlendFromAsset blendFrom;
    bool isTemplate = false;
    StateKind kind = StateKind::Single;
    float defaultBlendOut = 0.f;
    float defaultBlend = 0.f;
    bool hasDefaultBlend = false;
    float fixedLength = 31536000.f;
};

// Per-parse name table state. Decoders update `declared`/`defaults` in document order as names are
// registered so expressions compile against the names visible at that moment. `existingStates`
// lets a decoder skip duplicate states exactly like the runtime insert path.
struct StateParseContext {
    std::unordered_set<uint64_t>* declared = nullptr;
    std::unordered_map<uint64_t, float>* defaults = nullptr;
    const std::unordered_set<uint64_t>* existingStates = nullptr;
};

struct ParsedStatesAsset {
    uint64_t rootNameHash = 0;
    KeyTimebase timebase = KeyTimebase::Relative;
    // Direct root declarations (machine file): <segment name parent>, <states file>, <default>.
    std::vector<std::pair<uint64_t, uint64_t>> segments;   // segment hash, parent hash (0 = none)
    std::vector<uint64_t> statesFileHashes;
    std::optional<uint64_t> defaultStateHash;
    // Ordered updates consumed by the state machine.
    std::vector<std::pair<uint64_t, float>> globals;
    std::vector<std::pair<uint64_t, uint64_t>> stateToAnimName;
    std::vector<std::pair<uint64_t, uint64_t>> redirectToState;
    std::vector<std::pair<uint64_t, uint64_t>> paramToAnim;
    std::vector<std::pair<uint64_t, StateAsset>> states;   // hash, definition; insert order only
};

// ---- Decoder seam -----------------------------------------------------------------------------

using AnimationSubsetDecoder = bool (*)(std::span<const uint8_t>, AnimationSubsetAsset&);
using AnimationDefinitionDecoder = bool (*)(std::span<const uint8_t>, AnimationDefinitionAsset&);
// `inheritedTimebase` null => derive from root attribute (fallback Relative). Non-null => fixed
// timebase inherited from the machine root.
using AnimationStatesDecoder = bool (*)(std::span<const uint8_t>, StateParseContext&,
                                        const KeyTimebase*, ParsedStatesAsset&);

struct AnimationAssetDecoderTable {
    AnimationSubsetDecoder decodeSubset = nullptr;
    AnimationDefinitionDecoder decodeDefinition = nullptr;
    AnimationStatesDecoder decodeStates = nullptr;
};

// Decoder table storage lives in PetrolEngine.Core.dll so format modules registered
// from an external DLL are visible to the shared animation runtime.
AnimationAssetDecoderTable& animationAssetDecoders();
void registerAnimationAssetDecoders(const AnimationAssetDecoderTable& table);
bool decodeAnimationSubsetBytes(std::span<const uint8_t> bytes, AnimationSubsetAsset& out);
bool decodeAnimationDefinitionBytes(std::span<const uint8_t> bytes,
                                    AnimationDefinitionAsset& out);
bool decodeAnimationStatesBytes(std::span<const uint8_t> bytes, StateParseContext& context,
                                const KeyTimebase* inheritedTimebase,
                                ParsedStatesAsset& out);

} // namespace animation

#endif
