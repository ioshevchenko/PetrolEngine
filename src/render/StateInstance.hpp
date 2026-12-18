#ifndef PETROLENGINE_STATEINSTANCE_HPP
#define PETROLENGINE_STATEINSTANCE_HPP

#include <cstdint>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "AnimExpression.hpp"
#include "Animation.hpp"
#include "AnimationOptions.hpp"

namespace render {

class MixStateInstance;

// One <anim> of a type="mix"/"mixloop" state, resolved to a clip. The mix runs on a single
// normalized phase relTime in [0,1); each member samples its own clip at `fixedPhase * clip->duration`
// if set (<anim time> is a normalized 0..1 phase, NOT seconds), else `relTime *
// clip->duration`, so mixed-length members stay phase-synced. `weightExpr` (empty -> `staticWeight`)
// is re-evaluated every frame against the owning instance's param map.
struct MixMember {
    std::shared_ptr<const AnimationClip> clip;
    uint64_t clipId = 0;
    std::string weightExpr;
    float staticWeight = 1.f;
    std::optional<float> fixedPhase;
    bool contributesToLength = true;
    std::shared_ptr<const BoneMask> mask;
    bool excludeRootPoint = false;
    // Stable authored <anim> identity; clipId identifies shared cached clip data instead.
    uint64_t memberId = 0;
    // Compiled once at machine parse against the names registered so far (identifiers used
    // before registration are dropped). Null -> weightExpr is compiled lazily by
    // evalWeightExpr (no declared-name set; unit tests / hand-built members).
    std::shared_ptr<const AnimExpression> weightProgram;
    // type="timeblend" only: compiled <anim time> (fraction of the clip). Null = authored
    // default "0".
    std::shared_ptr<const AnimExpression> timeProgram;
    // Group flags / root group of the owning animation definition asset (null = legacy root_point).
    std::shared_ptr<const RootGroup> rootGroup;
    [[nodiscard]] uint64_t rootHash() const {
        return clip ? rootHashOf(rootGroup.get(), *clip) : rootHashOf(rootGroup.get());
    }
};

// The `t` override of one type="timeblend" state. It lives
// on the shared state DEFINITION, so every instance of the definition holds the same cell. -1 (exact
// compare) means "none: use the authored per-member time expressions".
struct TimeBlendOverride {
    std::atomic<float> value{-1.f};
};

// Monotonic normalized traversal used only for numeric animation-key dispatch. Unlike the public
// activeTime* queries this deliberately does not wrap at loop boundaries, so an update spanning an
// exact or multiple clip durations retains every crossed key occurrence.
struct TimedKeyTimeline {
    double traversal = 0.0;
    float durationSeconds = 1.f;
    bool looping = false;
};

// One controller as the DELTA root composite sees it: `mixW` is the raw controller weight
// (segment skip test), `cw` = mixW * groupWeight(root)
// (0 when the clip has no root track, the member excludes root_point or the mask is 0). `d*` is
// sample(time) - sample(prevTime) rotated by the controller offset (no translation); `q*` the
// offset-transformed absolute root rotation sample.
struct RootControllerSample {
    float mixW = 0.f, cw = 0.f;
    bool hasPos = false, hasRot = false;
    double dx = 0, dy = 0, dz = 0;
    double qx = 0, qy = 0, qz = 0, qw = 1;
};

// One segment's live playback. The original splits this into MixStateInstance (a weighted <anim>
// mix) and the animator-side fade of the old layer; CrossfadeStateInstance wraps two child
// instances. Plan A adds the
// hierarchy; MixStateInstance still delegates pose accumulation to the existing AnimationBlender.
class StateInstance {
public:
    virtual ~StateInstance() = default;
    virtual void advance(float dt) = 0;
    // Trigger resolver query: true iff at least one contributing clip crossed a marker
    // with this name during the most recent advance. Occurrences/members intentionally collapse.
    [[nodiscard]] virtual bool crossedTrigger(uint64_t nameHash) const = 0;
    // Trigger accessor query (kind 8 -> accessor vf+4(name, from, to)): does a
    // contributing clip carry `nameHash` at a normalised phase in [from, to)?
    [[nodiscard]] virtual bool triggerInWindow(uint64_t, double, double) const { return false; }
    virtual void evaluate(PoseFrame& out) const = 0;
    // Animator step: each controller records prevTime = time and moves to its current clip time; a
    // controller seen for the first time is aligned to `animatorRoot`:
    // Offset = inverse(C(time)) * rootMatrix.
    virtual void animatorStep(const RigidXf&) {}
    // Per-step controller realign: Offset = inverse(C(time)) * root.
    virtual void realignControllers(const RigidXf&) {}
    virtual void collectRootControllers(std::vector<RootControllerSample>&) const {}
    // Push a weight-expression input. On a CrossfadeStateInstance this reaches BOTH children so a
    // mid-crossfade param change re-weights the outgoing side too, not just the incoming one.
    virtual void setParam(uint64_t nameHash, float value) = 0;
    // Tear this instance's playback down (a crossfade stops both children). Idempotent.
    virtual void stop() = 0;
    [[nodiscard]] virtual bool active() const = 0;
    [[nodiscard]] virtual bool isClipPlaying(uint64_t pathHash) const = 0;
    [[nodiscard]] virtual float activeTimeFraction() const = 0;
    [[nodiscard]] virtual float activeTimeSeconds() const = 0;
    [[nodiscard]] virtual TimedKeyTimeline timedKeyTimeline() const = 0;
    virtual void setTimeFraction(float f) = 0;
    // State::start startTime (seconds): convert to a wrapped normalized phase by the
    // state's current duration (speed at entry is 1). Non-positive/non-finite is a no-op.
    virtual void seekToSeconds(float) {}
    [[nodiscard]] virtual float speed() const = 0;
    virtual void setSpeed(float s) = 0;
    // Injectable neutral playback options; default implementation ignores them.
    virtual void setBehaviorOptions(const AnimationBehaviorOptions&) {}
    [[nodiscard]] virtual bool activeFinished() const = 0;
    // The MixStateInstance that owns the playing (or crossfade-incoming) blender, or nullptr.
    // TimeBlend-safe: a segment accessor uses this instead of dynamic_cast so it never has to
    // replace a live crossfade with a fresh mix.
    [[nodiscard]] virtual MixStateInstance* asMix() = 0;
    [[nodiscard]] virtual const MixStateInstance* asMix() const = 0;
};

// animation::EmptyState keeps a live clock/key timeline but exposes no pose-data object.
// It must replace the outgoing MixStateInstance rather than leaving its final pose installed.
class EmptyStateInstance final : public StateInstance {
public:
    explicit EmptyStateInstance(bool loop) : m_loop(loop) {}
    void advance(float dt) override {
        m_timedKeyTraversal += static_cast<double>(dt) * m_speed;
        if (m_loop)
            m_time = static_cast<float>(m_timedKeyTraversal - std::floor(m_timedKeyTraversal));
        else
            m_time = static_cast<float>(m_timedKeyTraversal);
    }
    [[nodiscard]] bool crossedTrigger(uint64_t) const override { return false; }
    void evaluate(PoseFrame& out) const override { out.bones.clear(); out.root = {}; }
    void setParam(uint64_t, float) override {}
    void stop() override { m_active = false; }
    [[nodiscard]] bool active() const override { return m_active; }
    [[nodiscard]] bool isClipPlaying(uint64_t) const override { return false; }
    [[nodiscard]] float activeTimeFraction() const override { return m_time; }
    [[nodiscard]] float activeTimeSeconds() const override { return m_time; }
    [[nodiscard]] TimedKeyTimeline timedKeyTimeline() const override {
        return {m_timedKeyTraversal, 1.f, m_loop};
    }
    void setTimeFraction(float f) override {
        m_time = std::clamp(f, 0.f, 1.f);
        m_timedKeyTraversal = m_time;
    }
    [[nodiscard]] float speed() const override { return m_speed; }
    void setSpeed(float s) override { m_speed = s; }
    [[nodiscard]] bool activeFinished() const override { return !m_loop && m_time >= 1.f; }
    [[nodiscard]] MixStateInstance* asMix() override { return nullptr; }
    [[nodiscard]] const MixStateInstance* asMix() const override { return nullptr; }

private:
    float m_time = 0.f;
    double m_timedKeyTraversal = 0.0;
    float m_speed = 1.f;
    bool m_loop = false;
    bool m_active = true;
};

// A weighted multi-clip mix state on a normalized timebase: one phase relTime in [0,1)
// advanced by `speed * dt / blendedDuration()`, where blendedDuration is the weight-blended mean of
// the members' own clip lengths, recomputed every frame. Members are sampled at their own
// `relTime * length` and handed to an AnimationBlender purely for the per-bone weighted pose
// accumulation (positions/quaternions/masks/root split) — the blender advances no time of its own.
class MixStateInstance : public StateInstance {
public:
    // Load the member set; resets relTime to 0. Weights are evaluated on the next advance()/
    // setTimeFraction() from whatever params have been pushed via setParam().
    void configure(std::vector<MixMember> members, bool loop);
    // A weight-expression input (a set_global / set_parameter value). Does not re-sample on its own;
    // the owner calls advance(0) afterwards.
    void setParam(uint64_t nameHash, float value) override { m_params[nameHash] = value; }

    // Weight-blended mean member length: Σ(len_i·w_i)/Σ w_i over members with contributesToLength &&
    // w_i > 1e-5, from the last advance()'s weights. Falls back to the first member's positive
    // duration, then 1.f.
    [[nodiscard]] float blendedDuration() const;

    void stop() override {
        m_members.clear();
        m_lastWeights.clear();
        m_dominant = -1;
        m_ctrl.clear();
        m_relTime = 0.f;
        m_timedKeyTraversal = 0.0;
        m_blender.stop();
        m_crossedTriggers.clear();
    }

    AnimationBlender& blender() { return m_blender; }
    [[nodiscard]] const AnimationBlender& blender() const { return m_blender; }

    void advance(float dt) override;
    void setBehaviorOptions(const AnimationBehaviorOptions& options) override { m_behavior = options; }
    [[nodiscard]] const AnimationBehaviorOptions& behaviorOptions() const { return m_behavior; }
    [[nodiscard]] bool crossedTrigger(uint64_t nameHash) const override {
        return m_crossedTriggers.contains(nameHash);
    }
    [[nodiscard]] bool triggerInWindow(uint64_t nameHash, double from, double to) const override;
    void evaluate(PoseFrame& out) const override { m_blender.evaluateFrame(out); }
    void animatorStep(const RigidXf& animatorRoot) override;
    void realignControllers(const RigidXf& animatorRoot) override;
    void collectRootControllers(std::vector<RootControllerSample>& out) const override;
    // Test-only views of a member controller (DELTA root path).
    [[nodiscard]] float controllerTimeForTest(size_t i) const {
        return i < m_ctrl.size() ? static_cast<float>(m_ctrl[i].time) : 0.f;
    }
    [[nodiscard]] float controllerMixWeightForTest(size_t i) const {
        return i < m_lastWeights.size() ? std::max(m_lastWeights[i], 0.f) : 0.f;
    }
    [[nodiscard]] size_t memberCountForTest() const { return m_members.size(); }
    [[nodiscard]] const RigidXf& controllerOffsetForTest(size_t i) const { return m_ctrl.at(i).offset; }
    [[nodiscard]] bool active() const override { return !m_blender.empty(); }
    [[nodiscard]] bool isClipPlaying(uint64_t pathHash) const override { return m_blender.isPlaying(pathHash); }
    [[nodiscard]] float activeTimeFraction() const override { return m_relTime; }
    [[nodiscard]] float activeTimeSeconds() const override { return m_relTime * blendedDuration(); }
    [[nodiscard]] TimedKeyTimeline timedKeyTimeline() const override {
        return {m_timedKeyTraversal, blendedDuration(), m_loop};
    }
    void setTimeFraction(float f) override;
    void seekToSeconds(float seconds) override;
    [[nodiscard]] float speed() const override { return m_speed; }
    void setSpeed(float s) override { m_speed = s; }
    // A non-loop mix has finished once its normalized phase reaches 1.0 — drives the SM's <exit>.
    [[nodiscard]] bool activeFinished() const override {
        return !m_loop && !m_members.empty() && m_relTime >= 1.f - 1e-4f;
    }
    [[nodiscard]] MixStateInstance* asMix() override { return this; }
    [[nodiscard]] const MixStateInstance* asMix() const override { return this; }

protected:
    // Recompute member weights, push each member's current weight + sample time into the blender,
    // and cache the weights for blendedDuration().
    void resample();
    // Controller loop for every member (offset = A * offset, time -= length, prevTime = 0).
    void wrapControllers(long wraps);
    // Re-evaluate member weights into m_lastWeights; when any changed ("dirty"), recompute the
    // dominant member (first strictly-largest weight > 0; unchanged when no weight is positive).
    void refreshWeights();
    // mixRate = Σ(w/rate)/Σw = Σ(w/len)·L/Σw (with honorStateLengthContrib: !state_length_contrib
    // members skipped in both sums); 1.0 when Σw == 0. Scales the state's effective speed.
    [[nodiscard]] float mixRate() const;
    [[nodiscard]] float weightOf(const MixMember& m) const {
        if (m.weightExpr.empty()) return m.staticWeight;
        // Mix states export the current state speed as the `speed` variable.
        if (m.weightProgram) return m.weightProgram->eval(m_params, m_speed);
        return evalWeightExpr(m.weightExpr, m_params);
    }

    AnimationBlender m_blender;
    std::vector<MixMember> m_members;
    std::vector<float> m_lastWeights;                  // parallel to m_members, from last resample()
    std::unordered_map<uint64_t, float> m_params;
    std::unordered_set<uint64_t> m_crossedTriggers;
    int m_dominant = -1;                               // trigger-owning member index, -1 = none yet
    // Per-member controller state of the DELTA root path: the
    // animator-side clock (time/prevTime in seconds of the member clip) and the offset transform.
    struct CtrlRT {
        double time = 0.0, prev = 0.0;
        RigidXf offset;
        bool aligned = false;
    };
    std::vector<CtrlRT> m_ctrl;                        // parallel to m_members
    float m_relTime = 0.f;
    double m_timedKeyTraversal = 0.0;
    float m_speed = 1.f;
    bool m_loop = false;
    AnimationBehaviorOptions m_behavior;
};

// animation::TimeBlendState instance (type="timeblend"): every
// <anim> is a FROZEN controller (no clock of its own); each frame the weight is max(weightExpr, 0)
// (raw: the blender does the only normalisation) and the sample time is clipLength * t, with t the
// shared `t` override when it is not exactly -1, else the member's own <anim time> expression. The
// state clock runs over `fixedLength` (default one year), so it never finishes or loops. Built on
// MixStateInstance for the blender / controller / root-motion plumbing, but replaces its clock,
// weight-driven length, mixRate and trigger logic.
class TimeBlendStateInstance final : public MixStateInstance {
public:
    // `members` carry weightProgram/weightExpr and timeProgram; `timeOverride` is the definition's
    // shared cell (never null). Applies once, so the first sample already has the right pose.
    void configureTimeBlend(std::vector<MixMember> members, float fixedLength,
                            std::shared_ptr<TimeBlendOverride> timeOverride);
    void advance(float dt) override;
    [[nodiscard]] float activeTimeSeconds() const override { return m_relTime * m_fixedLength; }
    [[nodiscard]] TimedKeyTimeline timedKeyTimeline() const override {
        return {m_timedKeyTraversal, m_fixedLength, false};
    }
    [[nodiscard]] bool triggerInWindow(uint64_t, double, double) const override { return false; }
    // Seeking is meaningless for frozen controllers: the pose is a function of weights and `t` only.
    void setTimeFraction(float) override {}
    // TimeBlend base start still advances the state clock/traversal from startTime.
    void seekToSeconds(float seconds) override;

private:
    // apply: per member weight + time from the variable table and `t`.
    void apply();
    std::shared_ptr<TimeBlendOverride> m_timeOverride;
    float m_fixedLength = 31536000.f;
};

// A linear crossfade between two child instances. factor 0 = pure outgoing, 1 = pure incoming.
class CrossfadeStateInstance final : public StateInstance {
public:
    CrossfadeStateInstance(std::unique_ptr<StateInstance> outgoing,
                           std::unique_ptr<StateInstance> incoming);

    void setFactor(float f);
    [[nodiscard]] float factor() const { return m_factor; }
    [[nodiscard]] StateInstance& outgoing() { return *m_outgoing; }
    [[nodiscard]] StateInstance& incoming() { return *m_incoming; }
    [[nodiscard]] const StateInstance& outgoing() const { return *m_outgoing; }
    [[nodiscard]] const StateInstance& incoming() const { return *m_incoming; }
    // Hand ownership of a child out, collapsing the crossfade back to a plain instance.
    std::unique_ptr<StateInstance> takeIncoming() { return std::move(m_incoming); }
    std::unique_ptr<StateInstance> takeOutgoing() { return std::move(m_outgoing); }

    void advance(float dt) override;
    void setBehaviorOptions(const AnimationBehaviorOptions& options) override;
    [[nodiscard]] bool crossedTrigger(uint64_t nameHash) const override {
        return (m_outgoing && m_factor < 1.f - 1e-5f && m_outgoing->crossedTrigger(nameHash))
            || (m_incoming && m_factor > 1e-5f && m_incoming->crossedTrigger(nameHash));
    }
    void evaluate(PoseFrame& out) const override;
    void setParam(uint64_t nameHash, float value) override;
    void stop() override;
    [[nodiscard]] bool active() const override;
    [[nodiscard]] bool isClipPlaying(uint64_t pathHash) const override;
    [[nodiscard]] float activeTimeFraction() const override { return dominant().activeTimeFraction(); }
    [[nodiscard]] float activeTimeSeconds() const override { return dominant().activeTimeSeconds(); }
    [[nodiscard]] TimedKeyTimeline timedKeyTimeline() const override {
        return m_incoming ? m_incoming->timedKeyTimeline() : TimedKeyTimeline{};
    }
    void setTimeFraction(float f) override { dominant().setTimeFraction(f); }
    [[nodiscard]] float speed() const override { return dominant().speed(); }
    void setSpeed(float s) override { dominant().setSpeed(s); }
    [[nodiscard]] bool activeFinished() const override { return dominant().activeFinished(); }
    [[nodiscard]] MixStateInstance* asMix() override;
    [[nodiscard]] const MixStateInstance* asMix() const override;

private:
    [[nodiscard]] const StateInstance& dominant() const { return m_factor >= 0.5f ? *m_incoming : *m_outgoing; }
    [[nodiscard]] StateInstance& dominant() { return m_factor >= 0.5f ? *m_incoming : *m_outgoing; }
    std::unique_ptr<StateInstance> m_outgoing;
    std::unique_ptr<StateInstance> m_incoming;
    float m_factor = 0.f;
};

} // namespace render

#endif
