#include "render/StateInstance.hpp"
#include "core/Math/Hash64.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace render {

// ---- MixStateInstance ----------------------------------------------------------------------------

void MixStateInstance::configure(std::vector<MixMember> members, bool loop) {
    m_members = std::move(members);
    m_loop = loop;
    m_relTime = 0.f;
    m_timedKeyTraversal = 0.0;
    m_crossedTriggers.clear();
    m_lastWeights.assign(m_members.size(), 0.f);
    m_dominant = -1;
    m_ctrl.assign(m_members.size(), CtrlRT{});
    resample();   // keep blendedDuration()/the pose valid before the first advance()
}

void MixStateInstance::advance(float dt) {
    m_crossedTriggers.clear();
    const double beforeTraversal = m_timedKeyTraversal;
    refreshWeights();   // recomputes weights/length/mixRate/dominant before advancing
    const float dur = std::max(blendedDuration(), 1e-4f);   // always > 0 (belt-and-braces vs a 0 clip)
    // rel += speed * mixRate * dt / L (mixRate scales effSpeed).
    m_timedKeyTraversal += static_cast<double>(m_speed) * mixRate() * dt / dur;
    if (m_loop)
        m_relTime = static_cast<float>(m_timedKeyTraversal - std::floor(m_timedKeyTraversal));
    else {
        m_timedKeyTraversal = std::clamp(m_timedKeyTraversal, 0.0, 1.0);
        m_relTime = static_cast<float>(m_timedKeyTraversal);
    }
    if (m_loop) {
        const long wraps = static_cast<long>(std::floor(m_timedKeyTraversal) - std::floor(beforeTraversal));
        if (wraps > 0) wrapControllers(wraps);
    }
    resample();

    if (m_timedKeyTraversal <= beforeTraversal) return;
    // Only the dominant member has triggers enabled (SelectTriggerAccessor).
    for (size_t memberIndex = 0; memberIndex < m_members.size(); ++memberIndex) {
        const MixMember& member = m_members[memberIndex];
        if (static_cast<int>(memberIndex) != m_dominant || !member.clip || member.fixedPhase) continue;
        for (size_t triggerIndex = 0; triggerIndex < member.clip->triggers.size(); ++triggerIndex) {
            const AnimationTrigger& trigger = member.clip->triggers[triggerIndex];
            const double phase = static_cast<double>(trigger.time);
            if (!(phase >= 0.0 && phase <= 1.0) || !trigger.nameHash) continue;
            if (m_loop) {
                double occurrence;
                if (phase == 1.0) {
                    // Phase one is the *next* cycle boundary, not phase zero of the initial cycle.
                    occurrence = std::max(1.0, std::ceil(beforeTraversal));
                } else {
                    occurrence = std::ceil(beforeTraversal - phase) + phase;
                    if (occurrence < beforeTraversal) occurrence += 1.0;
                }
                if (occurrence < m_timedKeyTraversal)
                    m_crossedTriggers.insert(trigger.nameHash);
            } else if (phase >= beforeTraversal && m_timedKeyTraversal > phase) {
                m_crossedTriggers.insert(trigger.nameHash);
            }
        }
    }
}

namespace {
RigidXf clipRootAt(const AnimationTrack& tr, float time, TrackSample* outSample = nullptr) {
    const TrackSample s = sampleTrack(tr, time);
    if (outSample) *outSample = s;
    return RigidXf::make(s.qx, s.qy, s.qz, s.qw, s.px, s.py, s.pz);
}
}

// Controller loop: Offset = A * Offset, time -= length,
// prevTime = 0. Applied to every member controller (Single = the one member). Assumptions: a state
// jumping several cycles in one tick wraps once per cycle (the original wraps once per tick); members with a
// fixed <anim time> phase never wrap. A controller not yet aligned (no animator step yet) is skipped.
void MixStateInstance::wrapControllers(long wraps) {
    for (size_t i = 0; i < m_members.size() && i < m_ctrl.size(); ++i) {
        const MixMember& m = m_members[i];
        CtrlRT& c = m_ctrl[i];
        if (!m.clip || m.fixedPhase || !c.aligned || m.clip->duration <= 0.f) continue;
        const RigidXf cycle = clipCycleTransform(*m.clip, m.rootHash());
        for (long n = 0; n < wraps; ++n) {
            c.offset = c.offset.after(cycle);          // row-vector A * Offset == Offset o A
            c.time -= m.clip->duration;
        }
        c.prev = 0.0;
    }
}

void MixStateInstance::animatorStep(const RigidXf& animatorRoot) {
    if (m_ctrl.size() != m_members.size()) m_ctrl.assign(m_members.size(), CtrlRT{});
    for (size_t i = 0; i < m_members.size(); ++i) {
        const MixMember& m = m_members[i];
        CtrlRT& c = m_ctrl[i];
        if (!m.clip) continue;
        if (!c.aligned) {
            // Offset = inverse(C(time)) * rootMatrix (apply C^-1, then root).
            if (const AnimationTrack* tr = findRootTrack(*m.clip, m.rootHash()))
                c.offset = animatorRoot.after(clipRootAt(*tr, static_cast<float>(c.time)).inverse());
            c.aligned = true;
        }
        const double len = m.clip->duration;
        c.prev = c.time;
        c.time = m.fixedPhase ? static_cast<double>(*m.fixedPhase) * len
                              : static_cast<double>(m_relTime) * len;
        // Flagged groups other than the root sample C(t) * Offset with the offset as it stands
        // before this step's realign (evaluate the composite, then realign).
        if (c.aligned) m_blender.setOffset(m.memberId, c.offset);
    }
}

void MixStateInstance::realignControllers(const RigidXf& animatorRoot) {
    if (m_ctrl.size() != m_members.size()) m_ctrl.assign(m_members.size(), CtrlRT{});
    for (size_t i = 0; i < m_members.size(); ++i) {
        const MixMember& m = m_members[i];
        if (!m.clip) continue;
        if (const AnimationTrack* tr = findRootTrack(*m.clip, m.rootHash())) {
            CtrlRT& c = m_ctrl[i];
            c.offset = animatorRoot.after(clipRootAt(*tr, static_cast<float>(c.time)).inverse());
            c.aligned = true;
        }
    }
}

void MixStateInstance::collectRootControllers(std::vector<RootControllerSample>& out) const {
    for (size_t i = 0; i < m_members.size() && i < m_ctrl.size(); ++i) {
        const MixMember& m = m_members[i];
        if (!m.clip) continue;
        const CtrlRT& c = m_ctrl[i];
        RootControllerSample s;
        s.mixW = i < m_lastWeights.size() ? std::max(m_lastWeights[i], 0.f) : 0.f;
        const AnimationTrack* tr = m.excludeRootPoint ? nullptr : findRootTrack(*m.clip, m.rootHash());
        if (tr && c.aligned) {
            const float gw = m.mask ? m.mask->weightFor(m.rootHash()) : 1.f;
            s.cw = s.mixW * gw;
            if (s.cw > 1e-4f) {
                const TrackSample now = sampleTrack(*tr, static_cast<float>(c.time));
                const TrackSample before = sampleTrack(*tr, static_cast<float>(std::max(c.prev, 0.0)));
                if (now.hasPos && before.hasPos) {
                    s.hasPos = true;
                    c.offset.rotate(now.px - before.px, now.py - before.py, now.pz - before.pz,
                                    s.dx, s.dy, s.dz);
                }
                if (now.hasRot) {
                    s.hasRot = true;
                    const double a[4] = {c.offset.qx, c.offset.qy, c.offset.qz, c.offset.qw};
                    const double b[4] = {now.qx, now.qy, now.qz, now.qw};
                    double o[4];
                    RigidXf::qmul(a, b, o);
                    s.qx = o[0]; s.qy = o[1]; s.qz = o[2]; s.qw = o[3];
                }
            }
        }
        out.push_back(s);
    }
}

bool MixStateInstance::triggerInWindow(uint64_t nameHash, double from, double to) const {
    // Dominant member only; single-clip window is [from, to), first match wins.
    if (m_dominant < 0 || static_cast<size_t>(m_dominant) >= m_members.size()) return false;
    const MixMember& m = m_members[static_cast<size_t>(m_dominant)];
    if (!m.clip || m.fixedPhase) return false;
    for (const AnimationTrigger& t : m.clip->triggers)
        if (t.nameHash == nameHash && t.time >= from && t.time < to) return true;
    return false;
}

void MixStateInstance::refreshWeights() {
    std::vector<float> weights(m_members.size(), 0.f);
    for (size_t i = 0; i < m_members.size(); ++i) weights[i] = std::max(0.f, weightOf(m_members[i]));
    const bool dirty = weights != m_lastWeights;
    m_lastWeights = std::move(weights);
    if (!dirty && m_dominant >= 0) return;
    float best = 0.f;
    int dominant = -1;
    for (size_t i = 0; i < m_lastWeights.size(); ++i)
        if (m_lastWeights[i] > best) { best = m_lastWeights[i]; dominant = static_cast<int>(i); }
    if (dominant >= 0) m_dominant = dominant;
}

float MixStateInstance::mixRate() const {
    double num = 0.0, den = 0.0;
    for (size_t i = 0; i < m_members.size(); ++i) {
        const float w = i < m_lastWeights.size() ? m_lastWeights[i] : 0.f;
        const MixMember& m = m_members[i];
        const bool excluded = !m.contributesToLength && m_behavior.honorStateLengthContrib;
        if (excluded || w <= 1e-5f || !m.clip || m.clip->duration <= 0.f) continue;
        num += static_cast<double>(w) / m.clip->duration;
        den += w;
    }
    if (den <= 1e-9 || num <= 0.0) return 1.f;
    return static_cast<float>(num / den * blendedDuration());
}

void MixStateInstance::setTimeFraction(float f) {
    m_relTime = std::clamp(f, 0.f, 1.f);
    m_timedKeyTraversal = m_relTime;
    for (size_t i = 0; i < m_ctrl.size() && i < m_members.size(); ++i) {
        const MixMember& m = m_members[i];
        if (!m.clip || m.fixedPhase) continue;
        m_ctrl[i].time = m_ctrl[i].prev = static_cast<double>(m_relTime) * m.clip->duration;   // seek: no delta
    }
    resample();
}

void MixStateInstance::seekToSeconds(float seconds) {
    if (!std::isfinite(seconds) || !(seconds > 0.f)) return;
    const float duration = std::max(blendedDuration(), 1e-4f);
    float phase = seconds / duration;
    if (phase >= 1.f) phase -= std::floor(phase);   // start wraps phase >= 1
    setTimeFraction(phase);
    m_crossedTriggers.clear();
}

float MixStateInstance::blendedDuration() const {
    double num = 0.0, den = 0.0;
    for (size_t i = 0; i < m_members.size(); ++i) {
        const float w = i < m_lastWeights.size() ? m_lastWeights[i] : 0.f;
        const MixMember& m = m_members[i];
        // state_length_contrib="false" members are excluded only when opted in; by default every
        // weighted member contributes.
        const bool excluded = !m.contributesToLength && m_behavior.honorStateLengthContrib;
        if (excluded || w <= 1e-5f || !m.clip || m.clip->duration <= 0.f) continue;
        num += static_cast<double>(m.clip->duration) * w;
        den += w;
    }
    if (den > 1e-9 && num > 0.0) return static_cast<float>(num / den);
    for (const auto& m : m_members)
        if (m.clip && m.clip->duration > 0.f) return m.clip->duration;
    return 1.f;
}

void MixStateInstance::resample() {
    refreshWeights();
    std::vector<AnimationBlender::MixEntry> entries;
    std::vector<float> times;
    entries.reserve(m_members.size());
    times.reserve(m_members.size());
    for (size_t i = 0; i < m_members.size(); ++i) {
        const MixMember& m = m_members[i];
        if (!m.clip) continue;
        const float len = m.clip->duration;
        entries.push_back({m.clip, m_lastWeights[i], m.clipId, m.excludeRootPoint, m.mask, m.memberId,
                           m.rootGroup});
        times.push_back(m.fixedPhase ? *m.fixedPhase * len : m_relTime * len);
    }
    m_blender.setMix(entries, times, m_loop);
}

// ---- TimeBlendStateInstance (type="timeblend") --------------------------------------------------

void TimeBlendStateInstance::configureTimeBlend(std::vector<MixMember> members, float fixedLength,
                                                std::shared_ptr<TimeBlendOverride> timeOverride) {
    m_fixedLength = fixedLength > 0.f ? fixedLength : 31536000.f;
    m_timeOverride = std::move(timeOverride);
    configure(std::move(members), false);
    apply();   // start runs apply once: no one-frame pop at time 0
}

void TimeBlendStateInstance::seekToSeconds(float seconds) {
    if (!std::isfinite(seconds) || !(seconds > 0.f)) return;
    // State::start: rel = startTime / duration (wrapped when >= 1); traversal = rel.
    // Frozen controllers' pose still comes from t/timeProgram via apply(), not from this clock.
    float phase = seconds / std::max(m_fixedLength, 1e-4f);
    if (phase >= 1.f) phase -= std::floor(phase);
    m_relTime = phase;
    m_timedKeyTraversal = static_cast<double>(phase);
}

void TimeBlendStateInstance::advance(float dt) {
    m_crossedTriggers.clear();
    // Base update: relTime += speed * dt / length (never reaches 1 with the one-year length).
    m_timedKeyTraversal = std::clamp(
        m_timedKeyTraversal + static_cast<double>(m_speed) * dt / m_fixedLength, 0.0, 1.0);
    m_relTime = static_cast<float>(m_timedKeyTraversal);
    apply();
}

void TimeBlendStateInstance::apply() {
    // Weights: refreshWeights() (inside resample) evaluates each member's weight against the pushed
    // variable table and clamps it to >= 0 with no normalisation. Times: the shared override (exact
    // -1 compare) else the member's time expression, as a fraction of the clip (held, never wrapped).
    const float override = m_timeOverride ? m_timeOverride->value.load(std::memory_order_relaxed) : -1.f;
    for (MixMember& m : m_members) {
        float t = override;
        if (t == -1.f) t = m.timeProgram ? m.timeProgram->eval(m_params, m_speed) : 0.f;
        m.fixedPhase = t;
    }
    resample();
}

CrossfadeStateInstance::CrossfadeStateInstance(std::unique_ptr<StateInstance> outgoing,
                                               std::unique_ptr<StateInstance> incoming)
    : m_outgoing(std::move(outgoing)), m_incoming(std::move(incoming)) {}

void CrossfadeStateInstance::setFactor(float f) { m_factor = std::clamp(f, 0.f, 1.f); }

MixStateInstance* CrossfadeStateInstance::asMix() {
    return m_incoming ? m_incoming->asMix() : nullptr;
}
const MixStateInstance* CrossfadeStateInstance::asMix() const {
    return m_incoming ? m_incoming->asMix() : nullptr;
}

void CrossfadeStateInstance::setParam(uint64_t nameHash, float value) {
    if (m_outgoing) m_outgoing->setParam(nameHash, value);
    if (m_incoming) m_incoming->setParam(nameHash, value);
}

void CrossfadeStateInstance::setBehaviorOptions(const AnimationBehaviorOptions& options) {
    if (m_outgoing) m_outgoing->setBehaviorOptions(options);
    if (m_incoming) m_incoming->setBehaviorOptions(options);
}

void CrossfadeStateInstance::stop() {
    if (m_outgoing) m_outgoing->stop();
    if (m_incoming) m_incoming->stop();
}

void CrossfadeStateInstance::advance(float dt) {
    if (m_outgoing) m_outgoing->advance(dt);
    if (m_incoming) m_incoming->advance(dt);
}

bool CrossfadeStateInstance::active() const {
    return (m_outgoing && m_outgoing->active()) || (m_incoming && m_incoming->active());
}

bool CrossfadeStateInstance::isClipPlaying(uint64_t pathHash) const {
    return (m_outgoing && m_outgoing->isClipPlaying(pathHash))
        || (m_incoming && m_incoming->isClipPlaying(pathHash));
}

void CrossfadeStateInstance::evaluate(PoseFrame& out) const {
    out.bones.clear();
    out.root = {};
    PoseFrame a, b;
    if (m_outgoing) m_outgoing->evaluate(a);
    if (m_incoming) m_incoming->evaluate(b);
    const float f = m_factor;

    std::unordered_map<uint64_t, BlendedBonePose> merged;
    for (const auto& p : a.bones) merged[p.boneNameHash] = p;
    for (const auto& p : b.bones) {
        auto it = merged.find(p.boneNameHash);
        if (it == merged.end()) { merged.emplace(p.boneNameHash, p); continue; }
        BlendedBonePose& m = it->second;
        if (m.hasPos && p.hasPos) {
            m.px += (p.px - m.px) * f; m.py += (p.py - m.py) * f; m.pz += (p.pz - m.pz) * f;
        } else if (p.hasPos) { m.hasPos = true; m.px = p.px; m.py = p.py; m.pz = p.pz; }
        if (m.hasRot && p.hasRot) {
            const float d = m.qx*p.qx + m.qy*p.qy + m.qz*p.qz + m.qw*p.qw;
            const float s = d < 0.f ? -1.f : 1.f;
            m.qx += (p.qx*s - m.qx) * f; m.qy += (p.qy*s - m.qy) * f;
            m.qz += (p.qz*s - m.qz) * f; m.qw += (p.qw*s - m.qw) * f;
            const float len = std::sqrt(m.qx*m.qx + m.qy*m.qy + m.qz*m.qz + m.qw*m.qw);
            if (len > 1e-8f) { m.qx/=len; m.qy/=len; m.qz/=len; m.qw/=len; }
        } else if (p.hasRot) { m.hasRot = true; m.qx = p.qx; m.qy = p.qy; m.qz = p.qz; m.qw = p.qw; }
        // A fractional-mask state fading IN ramps its base show-through with the crossfade rather
        // than snapping to full override while factor < 1: lerp(outgoing.coverage, incoming.coverage, f).
        // Live in game since the evaluateFrame migration (2026-09-06): AnimationStateMachine::
        // evaluateFrame drives every segment through this polymorphic evaluate(), so a crossfading
        // segment is a true both-child blend, not the old asMix() reach-through to the incoming mix.
        m.coverage = m.coverage + (p.coverage - m.coverage) * f;
    }
    out.bones.reserve(merged.size());
    out.rotParts.clear();
    // Per-controller rotation parts index into the child frames, not this merged one: drop them so
    // the segment falls back to its per-layer alignment for a crossfade instance.
    for (auto& [_, p] : merged) { p.rotPartBegin = p.rotPartCount = 0; out.bones.push_back(p); }

    // Root sample: one controller value, taken from the dominant side (never a blend).
    out.root = (f >= 0.5f) ? b.root : a.root;
}

} // namespace render
