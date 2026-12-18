#ifndef PETROLENGINE_ANIMATION_HPP
#define PETROLENGINE_ANIMATION_HPP

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "Skeleton.hpp"
#include "RootMotion.hpp"
#include "animation/AnimationAssets.hpp"
#include "animation/AnimationTypes.hpp"

namespace render {

using animation::AnimationClip;
using animation::AnimationTrigger;
using animation::Event;
using animation::Track;
using AnimationTrack = animation::Track;
using animation::Interpolation;
using animation::PositionKeyframe;
using animation::RootMotionInfo;
using animation::RotationKeyframe;
using animation::ScaleKey;
using animation::TranslationKey;

// The animatable set's group flags: every `<bone root="true">` is a
// flagged group (offset-matrix transform, DELTA-capable); the LAST `alignment="true"` bone is the
// set's root/alignment group (animator root, cycle matrix). `alignmentHash` 0 = no root group, so
// every bone is a plain bone. A null RootGroup pointer (no definition known: hand-built machines,
// unit tests) means the legacy fixed `root_point`.
using animation::RootGroup;
// Hash of the legacy root_point bone name (kept for old tests / root-less hand-built clips).
uint64_t rootPointHash();
// The alignment (root) bone of `g`; null -> legacy root_point.
uint64_t rootHashOf(const RootGroup* g);
// Generic root target resolution: the definition's alignment group when present,
// otherwise the clip's authored root-motion target (RootMotionInfo), otherwise
// the legacy root_point fallback.
uint64_t rootHashOf(const RootGroup* g, const AnimationClip& clip);
// Is `boneHash` a flagged group of `g`? Null -> only root_point.
bool isFlaggedGroup(const RootGroup* g, uint64_t boneHash);

// The clip's root_point track, or nullptr (no track / no keys).
const AnimationTrack* findRootTrack(const AnimationClip& clip);
// Same for an arbitrary root bone (RootGroup::alignmentHash); 0 -> nullptr.
const AnimationTrack* findRootTrack(const AnimationClip& clip, uint64_t rootHash);
// Root track resolved for a specific clip/definition pair.
const AnimationTrack* findRootTrack(const AnimationClip& clip, const RootGroup* g);

// Per-clip cycle matrix:
// A = inverse(M(root@0)) * M(root@duration) in row-vector order, i.e. as a function
// A(x) = Mend(M0^-1(x)). Identity for a clip without a root_point track.
RigidXf clipCycleTransform(const AnimationClip& clip);
RigidXf clipCycleTransform(const AnimationClip& clip, uint64_t rootHash);
RigidXf clipCycleTransform(const AnimationClip& clip, const RootGroup* g);

// Interpolated local pose of one bone at a given time. Carries raw floats so the
// render module stays free of the engine's math types; callers (e.g. GameObject) build a
// Vector3/Quaternion from these and apply them to the bone's SceneNode node.
struct TrackSample {
    bool hasPos = false, hasRot = false, hasScale = false;
    float px = 0.f, py = 0.f, pz = 0.f;
    float qx = 0.f, qy = 0.f, qz = 0.f, qw = 1.f;
    float sx = 1.f, sy = 1.f, sz = 1.f;
};

// Sample a single track's position (lerp) and rotation (slerp) at `time`.
TrackSample sampleTrack(const AnimationTrack& track, float time);

struct AnimationPlayer {
    const AnimationClip* clip = nullptr;
    float currentTime = 0.f;
    bool playing = false;

    void play(const AnimationClip* c) { clip = c; currentTime = 0.f; playing = true; }
    void stop() { playing = false; }
    void update(float dt);

    void evaluate(float time, const std::vector<Bone>& bones,
                  std::vector<Matrix4x4>& outLocalTransforms) const;
};

// Compatibility entry point for existing callers/tests. It delegates to the
// format-neutral decode seam (src/animation), where external decoders are registered.
std::optional<AnimationClip> parseAnimation(std::span<const uint8_t> data);

// Evaluate an animation weight expression (`<anim weight="..">`, e.g. `a * (1-b)`, `state`) against a
// parameter map (name-hash -> value); an absent identifier reads as 0. An empty string evaluates to
// 0. Thin cached wrapper over AnimExpression. Lives here because
// MixStateInstance re-evaluates member weights every frame from its own param map.
float evalWeightExpr(const std::string& expr, const std::unordered_map<uint64_t, float>& params);

// Blended local pose of one bone, produced by AnimationBlender::evaluate. Raw floats so the
// render module stays free of the engine math types; the caller builds Vector3/Quaternion.
struct BlendedBonePose {
    uint64_t boneNameHash = 0;
    bool hasPos = false, hasRot = false;
    float px = 0.f, py = 0.f, pz = 0.f;
    float qx = 0.f, qy = 0.f, qz = 0.f, qw = 1.f;
    // How strongly this pose asserts the bone: the summed contributor weight before normalisation,
    // clamped to [0,1]. 1 = full assert (every binary mask, every unmasked layer). < 1 only for a
    // fractional blend_set row (upper_body Spine taper) — the segment compose blends toward the
    // lower segment by (1 - coverage).
    // max(a.wp, a.wr) not min: a mask scales both channels of a bone equally, so wp/wr differ only
    // when disjoint members supply position and rotation separately. max also matches a
    // per-bone-group (not per-channel) budget.
    float coverage = 1.f;
    // Raw (unclamped) contributor sums from the producing blender: Σw over position samples,
    // Σw over rotation samples and |Σ ±w·q| (the sign-aligned rotation sum before normalisation).
    // The segment layer stack needs them to normalise several layers JOINTLY, the way the segment
    // averages over all of its controllers at once. 0 = the producer did not report them (treated
    // as coverage).
    float posWeight = 0.f, rotWeight = 0.f, rotSumLen = 0.f;
    // Range into PoseFrame::rotParts: this bone's per-controller rotation samples in controller
    // order (the segment sign-aligns every controller individually). 0 = not reported.
    uint32_t rotPartBegin = 0, rotPartCount = 0;
};

// One controller's rotation sample for a bone: weight (layer weight x mask) and unit quaternion.
struct RotPart {
    float w = 0.f;
    float qx = 0.f, qy = 0.f, qz = 0.f, qw = 1.f;
};

// Controller root is separate from the skeleton pose. Gameplay consumes it as motion delta;
// generic skinning must not treat it as an ordinary bone transform.
struct RootMotionSample {
    bool hasPosition = false, hasRotation = false;
    float px = 0.f, py = 0.f, pz = 0.f;
    float qx = 0.f, qy = 0.f, qz = 0.f, qw = 1.f;
};

// Root motion measured by the DELTA composite of the last animator step: position
// difference (animator root before -> after) and dRot = conj(before) * after. `valid` is false when
// no controller produced a root result (animator root unchanged, zero delta).
struct RootDeltaSample {
    bool valid = false;
    double dx = 0, dy = 0, dz = 0;
    double qx = 0, qy = 0, qz = 0, qw = 1;
};

struct PoseFrame {
    std::vector<BlendedBonePose> bones;
    std::vector<RotPart> rotParts;   // indexed by BlendedBonePose::rotPartBegin/rotPartCount
    RootMotionSample root;
    RootDeltaSample rootDelta;
};

// Per-bone blend weights resolved from an animation definition asset <blend_set>. A layer tagged with a
// blend set contributes each sampled bone track scaled by weightFor(boneHash): 1 = full, 0 =
// suppressed (leave that bone to lower layers / the base pose), fractional = partial blend
// (`upper_body` attenuates Spine2/Spine1/Spine). Bones that belong to the animatable_set but match
// no row are inserted explicitly with weight 0. Tracks outside the animatable_set have no
// SceneModelAnimator group at all and are suppressed by `defaultWeight` 0.
using animation::BlendSetEntry;
using animation::BoneMask;
using animation::resolveBlendSet;

// Blend `lower` toward `upper` by t in [0,1]: position component-lerp, rotation sign-aligned
// nlerp+normalise. A channel present on only one side is taken as-is. Result coverage =
// max(lower.coverage, upper.coverage); hasPos/hasRot = OR of inputs. Used by the segment
// compose for a fractional-mask (coverage < 1) upper segment over the base.
BlendedBonePose blendBonePose(const BlendedBonePose& lower, const BlendedBonePose& upper, float t);

// Weighted multi-clip animation blender for mixloop states: several member clips
// combined by weight. setMix() snaps the layer set (MixStateInstance owns the timebase and drives
// it); evaluate() blends the active layers' sampled local poses per bone (positions averaged by
// weight, quaternions sign-aligned + weight-summed + renormalized). The owner (GameObject) applies the
// result onto its bone SceneNode nodes.
class AnimationBlender {
public:
    // One member of a weighted multi-clip mix (type="mix"/"mixloop" state: every <anim
    // weight=X> whose parameter X is currently non-zero plays SIMULTANEOUSLY, blended by that raw
    // weight — not just the single highest one). `weight` is the raw parameter value; evaluate()
    // already normalizes per-bone by total accumulated weight, so callers don't need to pre-normalize.
    struct MixEntry {
        std::shared_ptr<const AnimationClip> clip;
        float weight = 0.f;
        uint64_t clipId = 0;
        bool excludeRootPoint = false;
        // Optional per-bone blend mask from the clip's <blend_set> (nullptr = full-body, weight 1
        // everywhere). Shared, immutable — resolved once per blend-set name.
        std::shared_ptr<const BoneMask> mask;
        // Authored state-member identity. clipId names cached animation data and is not unique.
        uint64_t memberId = 0;
        // Group flags of the owning definition (null = legacy root_point).
        std::shared_ptr<const RootGroup> rootGroup;
    };
    // Controller offset matrix for the layer of `memberId` (flagged non-root groups sample
    // C(t) * Offset in both composite samplers). No-op when no such layer exists.
    void setOffset(uint64_t memberId, const RigidXf& offset);
    // Snap the blender to an explicit weighted set: one layer per entry at EXACTLY entry.weight (no
    // crossfade ramp) with its playhead pinned to times[i] seconds; any current layer whose memberId
    // is not in `entries` is dropped immediately. `loop` tags every layer (evaluate()/isPlaying() read
    // it). This is MixStateInstance's path — it runs a normalized timebase, computes each member's
    // weight and sample time itself, and needs the very next evaluate() to reflect them.
    void setMix(const std::vector<MixEntry>& entries, const std::vector<float>& times, bool loop);
    void stop() { m_layers.clear(); }
    [[nodiscard]] bool empty() const { return m_layers.empty(); }
    // Is the clip named `clipId` the active pose AND not yet finished? Mirrors the engine's
    // anim_is_playing: a keyed lookup that goes false the instant a
    // non-looping clip's playhead passes its end; looping clips stay playing. This is what
    // Unit:anim_is_playing forwards to — NOT the name-blind empty()/"is anything animating".
    [[nodiscard]] bool isPlaying(uint64_t clipId) const;
    // True once the active (faded-in) layer is a NON-looping clip that has reached its end.
    // Drives the state machine's `<exit>` transition: a `type="once"` state runs its clip, then
    // hands over to the state named by `<exit>`. Looping layers never report finished.
    [[nodiscard]] bool activeFinished() const;

    // Playback-rate multiplier of the active (target weight > 0.5, same "active" convention as
    // activeFinished()/isPlaying()) layer; 1.f if there is none. Backs
    // get_speed(segment_state)/set_speed(segment_state, speed) (reload/redirect playback speed).
    // Was previously
    // nonexistent: AnimationBlender had no speed concept at all, so WorldBinding.cpp's set_speed/
    // get_speed were literal no-ops (accept-and-drop / hardcoded 1.f).
    [[nodiscard]] float speed() const;
    void setSpeed(float speed);
    // Fraction of the active layer's clip elapsed, in [0,1) (0 with no active layer or a
    // zero-duration clip). Backs segment_relative_time (copmovement.lua:988's upper-body redirect
    // resync).
    [[nodiscard]] float activeTimeFraction() const;
    // Elapsed seconds of the active layer's timeline (0 with no active layer). Backs
    // segment_real_time (copactionwalk.lua:1521 etc.'s anim-time save/load), distinct from
    // activeTimeFraction()'s normalized value.
    [[nodiscard]] float activeTimeSeconds() const;
    // Seek every layer to the same normalized point in its own clip. Backs
    // set_animation_time_all_segments(fraction), which synchronizes concurrent
    // base/upper-body layers during turn blending.
    void setTimeFraction(float fraction);

    // Fill `out` with the weight-blended local pose of every animated bone.
    void evaluate(std::vector<BlendedBonePose>& out) const;
    // Same evaluation with root_point split out as controller motion.
    void evaluateFrame(PoseFrame& out) const;

private:
    struct Layer {
        std::shared_ptr<const AnimationClip> clip;
        float time = 0.f;
        bool loop = true;
        float weight = 0.f;       // current blend weight
        float targetWeight = 0.f; // 1 = active, 0 = fading out
        uint64_t clipId = 0;      // .animation path hash of this clip (0 = unnamed)
        float speed = 1.f;        // playback-rate multiplier applied to dt in update()
        bool excludeRootPoint = false;
        std::shared_ptr<const BoneMask> mask;   // per-bone blend weights, nullptr = full body
        uint64_t memberId = 0;                  // authored state-member identity
        std::shared_ptr<const RootGroup> rootGroup;
        bool hasOffset = false;
        RigidXf offset;
    };
    std::vector<Layer> m_layers;
};

} // namespace render

#endif
