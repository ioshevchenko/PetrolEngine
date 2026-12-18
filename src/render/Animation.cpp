#include "Animation.hpp"
#include "AnimExpression.hpp"
#include "animation/AnimationLoader.hpp"
#include "core/Math/Hash64.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>

namespace render {

void AnimationPlayer::update(float dt) {
    if (!playing || !clip) return;
    currentTime += dt;
    if (currentTime >= clip->duration)
        currentTime = std::fmod(currentTime, clip->duration);
}

static float lerpFloat(float a, float b, float t) {
    return a + (b - a) * t;
}

static void slerpQuat(const float* a, const float* b, float t, float* out) {
    float dot = a[0]*b[0] + a[1]*b[1] + a[2]*b[2] + a[3]*b[3];
    float sign = dot < 0.f ? -1.f : 1.f;
    dot = std::fabs(dot);

    float scaleA, scaleB;
    if (dot > 0.9995f) {
        scaleA = 1.f - t;
        scaleB = t * sign;
    } else {
        float theta = std::acos(dot);
        float sinTheta = std::sin(theta);
        scaleA = std::sin((1.f - t) * theta) / sinTheta;
        scaleB = std::sin(t * theta) / sinTheta * sign;
    }
    out[0] = a[0]*scaleA + b[0]*scaleB;
    out[1] = a[1]*scaleA + b[1]*scaleB;
    out[2] = a[2]*scaleA + b[2]*scaleB;
    out[3] = a[3]*scaleA + b[3]*scaleB;
}

static int findKeyframeIndex(const auto& keys, float time) {
    if (keys.size() <= 1) return 0;
    for (int i = 0; i < static_cast<int>(keys.size()) - 1; i++)
        if (time < keys[i + 1].time) return i;
    return static_cast<int>(keys.size()) - 2;
}

static void quatToMatrix(const float* q, float* m) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    float x2 = x+x, y2 = y+y, z2 = z+z;
    float xx = x*x2, xy = x*y2, xz = x*z2;
    float yy = y*y2, yz = y*z2, zz = z*z2;
    float wx = w*x2, wy = w*y2, wz = w*z2;

    m[0] = 1-(yy+zz); m[1] = xy+wz;     m[2] = xz-wy;     m[3] = 0;
    m[4] = xy-wz;     m[5] = 1-(xx+zz);  m[6] = yz+wx;     m[7] = 0;
    m[8] = xz+wy;     m[9] = yz-wx;      m[10]= 1-(xx+yy);  m[11]= 0;
    m[12]= 0;          m[13]= 0;           m[14]= 0;           m[15]= 1;
}

// Cubic-Hermite (Catmull-Rom) basis, matching the engine's curve evaluators
// ( the original engine position / the original engine rotation). p0,p1 = segment ends; prev,next =
// neighbours giving the Catmull-Rom tangents m0=0.5(p1-prev), m1=0.5(next-p0).
static void hermiteBasis(float t, float& hp0, float& hp1, float& hm0, float& hm1) {
    const float t2 = t * t, t3 = t2 * t;
    hp0 = 2.f * t3 - 3.f * t2 + 1.f;   // weight for p0
    hp1 = -2.f * t3 + 3.f * t2;        // weight for p1
    hm0 = t3 - 2.f * t2 + t;           // weight for tangent at p0
    hm1 = t3 - t2;                     // weight for tangent at p1
}

static float catmullRom(float prev, float p0, float p1, float next,
                        float hp0, float hp1, float hm0, float hm1) {
    const float m0 = 0.5f * (p1 - prev);
    const float m1 = 0.5f * (next - p0);
    return p0 * hp0 + p1 * hp1 + m0 * hm0 + m1 * hm1;
}

TrackSample sampleTrack(const AnimationTrack& track, float time) {
    TrackSample s;
    const Interpolation mode = track.interpolation;
    if (!track.positionKeys.empty()) {
        const auto& K = track.positionKeys;
        const int n = static_cast<int>(K.size());
        s.hasPos = true;
        if (n == 1) { s.px = K[0].x; s.py = K[0].y; s.pz = K[0].z; }
        else {
            const int i0 = findKeyframeIndex(K, time);
            const int i1 = std::min(i0 + 1, n - 1);
            const float seg = K[i1].time - K[i0].time;
            const float t = seg > 0.f ? std::clamp((time - K[i0].time) / seg, 0.f, 1.f) : 0.f;
            if (mode == Interpolation::Step) {
                s.px = K[i0].x; s.py = K[i0].y; s.pz = K[i0].z;
            } else if (mode == Interpolation::Linear) {
                s.px = lerpFloat(K[i0].x, K[i1].x, t);
                s.py = lerpFloat(K[i0].y, K[i1].y, t);
                s.pz = lerpFloat(K[i0].z, K[i1].z, t);
            } else {
                const int ip = std::max(i0 - 1, 0);
                const int in = std::min(i0 + 2, n - 1);
                float hp0, hp1, hm0, hm1; hermiteBasis(t, hp0, hp1, hm0, hm1);
                s.px = catmullRom(K[ip].x, K[i0].x, K[i1].x, K[in].x, hp0, hp1, hm0, hm1);
                s.py = catmullRom(K[ip].y, K[i0].y, K[i1].y, K[in].y, hp0, hp1, hm0, hm1);
                s.pz = catmullRom(K[ip].z, K[i0].z, K[i1].z, K[in].z, hp0, hp1, hm0, hm1);
            }
        }
    }
    if (!track.rotationKeys.empty()) {
        const auto& K = track.rotationKeys;
        const int n = static_cast<int>(K.size());
        s.hasRot = true;
        if (n == 1) { s.qx = K[0].x; s.qy = K[0].y; s.qz = K[0].z; s.qw = K[0].w; }
        else {
            const int i0 = findKeyframeIndex(K, time);
            const int i1 = std::min(i0 + 1, n - 1);
            const float seg = K[i1].time - K[i0].time;
            const float t = seg > 0.f ? std::clamp((time - K[i0].time) / seg, 0.f, 1.f) : 0.f;
            if (mode == Interpolation::Step) {
                s.qx = K[i0].x; s.qy = K[i0].y; s.qz = K[i0].z; s.qw = K[i0].w;
            } else if (mode == Interpolation::Linear) {
                float q0[4] = {K[i0].x, K[i0].y, K[i0].z, K[i0].w};
                float q1[4] = {K[i1].x, K[i1].y, K[i1].z, K[i1].w};
                float q[4];
                slerpQuat(q0, q1, t, q);
                s.qx = q[0]; s.qy = q[1]; s.qz = q[2]; s.qw = q[3];
            } else {
                const int ip = std::max(i0 - 1, 0);
                const int in = std::min(i0 + 2, n - 1);
                // 4 control quats; align each to its predecessor's hemisphere (shortest path),
                // then cubic-Hermite per component and normalise ( the original engine).
                float P[4] = {K[ip].x, K[ip].y, K[ip].z, K[ip].w};
                float A[4] = {K[i0].x, K[i0].y, K[i0].z, K[i0].w};
                float B[4] = {K[i1].x, K[i1].y, K[i1].z, K[i1].w};
                float N[4] = {K[in].x, K[in].y, K[in].z, K[in].w};
                auto dot = [](const float* a, const float* b) {
                    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2] + a[3]*b[3];
                };
                auto neg = [](float* q) { q[0]=-q[0]; q[1]=-q[1]; q[2]=-q[2]; q[3]=-q[3]; };
                if (dot(P, A) < 0.f) neg(A);
                if (dot(A, B) < 0.f) neg(B);
                if (dot(B, N) < 0.f) neg(N);
                float hp0, hp1, hm0, hm1; hermiteBasis(t, hp0, hp1, hm0, hm1);
                float q[4];
                for (int k = 0; k < 4; k++)
                    q[k] = catmullRom(P[k], A[k], B[k], N[k], hp0, hp1, hm0, hm1);
                float len = std::sqrt(q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3]);
                if (len > 0.f) { for (float& c : q) c /= len; } else { q[0]=q[1]=q[2]=0.f; q[3]=1.f; }
                s.qx = q[0]; s.qy = q[1]; s.qz = q[2]; s.qw = q[3];
            }
        }
    }
    if (!track.scaleKeys.empty()) {
        const auto& K = track.scaleKeys;
        const int n = static_cast<int>(K.size());
        s.hasScale = true;
        if (n == 1) { s.sx = K[0].x; s.sy = K[0].y; s.sz = K[0].z; }
        else {
            const int i0 = findKeyframeIndex(K, time);
            const int i1 = std::min(i0 + 1, n - 1);
            const float seg = K[i1].time - K[i0].time;
            const float t = seg > 0.f ? std::clamp((time - K[i0].time) / seg, 0.f, 1.f) : 0.f;
            if (mode == Interpolation::Step) {
                s.sx = K[i0].x; s.sy = K[i0].y; s.sz = K[i0].z;
            } else {
                s.sx = lerpFloat(K[i0].x, K[i1].x, t);
                s.sy = lerpFloat(K[i0].y, K[i1].y, t);
                s.sz = lerpFloat(K[i0].z, K[i1].z, t);
            }
        }
    }
    return s;
}

void AnimationPlayer::evaluate(float time, const std::vector<Bone>& bones,
                               std::vector<Matrix4x4>& outLocalTransforms) const {
    outLocalTransforms.resize(bones.size());
    for (size_t i = 0; i < bones.size(); i++) {
        outLocalTransforms[i] = Matrix4x4::identity();
        std::memcpy(outLocalTransforms[i].m, bones[i].localTransform, sizeof(float) * 16);
    }

    if (!clip) return;

    for (auto& track : clip->tracks) {
        int boneIdx = -1;
        for (size_t i = 0; i < bones.size(); i++)
            if (bones[i].nameHash == track.boneNameHash) { boneIdx = static_cast<int>(i); break; }
        if (boneIdx < 0) continue;

        float px = 0, py = 0, pz = 0;
        float qx = 0, qy = 0, qz = 0, qw = 1.f;

        if (!track.positionKeys.empty()) {
            int ki = findKeyframeIndex(track.positionKeys, time);
            auto& k0 = track.positionKeys[ki];
            auto& k1 = track.positionKeys[std::min(ki+1, static_cast<int>(track.positionKeys.size())-1)];
            float segLen = k1.time - k0.time;
            float t = segLen > 0.f ? std::clamp((time - k0.time) / segLen, 0.f, 1.f) : 0.f;
            px = lerpFloat(k0.x, k1.x, t);
            py = lerpFloat(k0.y, k1.y, t);
            pz = lerpFloat(k0.z, k1.z, t);
        }
        if (!track.rotationKeys.empty()) {
            int ki = findKeyframeIndex(track.rotationKeys, time);
            auto& k0 = track.rotationKeys[ki];
            auto& k1 = track.rotationKeys[std::min(ki+1, static_cast<int>(track.rotationKeys.size())-1)];
            float segLen = k1.time - k0.time;
            float t = segLen > 0.f ? std::clamp((time - k0.time) / segLen, 0.f, 1.f) : 0.f;
            float q0[4] = {k0.x, k0.y, k0.z, k0.w};
            float q1[4] = {k1.x, k1.y, k1.z, k1.w};
            float qRes[4];
            slerpQuat(q0, q1, t, qRes);
            qx = qRes[0]; qy = qRes[1]; qz = qRes[2]; qw = qRes[3];
        }

        float rotMat[16];
        float q[4] = {qx, qy, qz, qw};
        quatToMatrix(q, rotMat);

        Matrix4x4 localAnim{};
        for (int j = 0; j < 16; j++) localAnim.m[j] = rotMat[j];
        localAnim.m[12] = px;
        localAnim.m[13] = py;
        localAnim.m[14] = pz;
        localAnim.m[15] = 1.f;

        outLocalTransforms[boneIdx] = localAnim;
    }
}

// Compatibility wrapper over the core animation decode seam. External modules
// register decoders for their binary formats through the decoder registry.
std::optional<AnimationClip> parseAnimation(std::span<const uint8_t> data) {
    animation::DecodeResult decoded = animation::decodeAnimationBytes(data);
    if (!decoded.ok()) return std::nullopt;
    return decoded.clip;
}


uint64_t rootPointHash() {
    static const uint64_t kRootPoint = core::math::Hash64::hashString("root_point", 0);
    return kRootPoint;
}

uint64_t rootHashOf(const RootGroup* g) { return g ? g->alignmentHash : rootPointHash(); }

uint64_t rootHashOf(const RootGroup* g, const AnimationClip& clip) {
    if (g) return g->alignmentHash;
    if (clip.rootMotion.targetHash) return clip.rootMotion.targetHash;
    if (!clip.rootMotion.targetName.empty())
        return core::math::Hash64::hashString(clip.rootMotion.targetName, 0);
    return rootPointHash();
}

bool isFlaggedGroup(const RootGroup* g, uint64_t boneHash) {
    if (!boneHash) return false;
    return g ? g->flagged.contains(boneHash) : boneHash == rootPointHash();
}

const AnimationTrack* findRootTrack(const AnimationClip& clip, uint64_t rootHash) {
    if (!rootHash) return nullptr;
    for (const auto& tr : clip.tracks)
        if (tr.boneNameHash == rootHash && (!tr.positionKeys.empty() || !tr.rotationKeys.empty()))
            return &tr;
    return nullptr;
}

const AnimationTrack* findRootTrack(const AnimationClip& clip) {
    return findRootTrack(clip, rootPointHash());
}

const AnimationTrack* findRootTrack(const AnimationClip& clip, const RootGroup* g) {
    return findRootTrack(clip, rootHashOf(g, clip));
}

RigidXf clipCycleTransform(const AnimationClip& clip) {
    return clipCycleTransform(clip, rootPointHash());
}

RigidXf clipCycleTransform(const AnimationClip& clip, const RootGroup* g) {
    return clipCycleTransform(clip, rootHashOf(g, clip));
}

RigidXf clipCycleTransform(const AnimationClip& clip, uint64_t rootHash) {
    const AnimationTrack* tr = findRootTrack(clip, rootHash);
    if (!tr) return RigidXf::identity();
    const TrackSample s0 = sampleTrack(*tr, 0.f);
    const TrackSample s1 = sampleTrack(*tr, clip.duration);
    const RigidXf c0 = RigidXf::make(s0.qx, s0.qy, s0.qz, s0.qw, s0.px, s0.py, s0.pz);
    const RigidXf c1 = RigidXf::make(s1.qx, s1.qy, s1.qz, s1.qw, s1.px, s1.py, s1.pz);
    return c1.after(c0.inverse());
}

// ---- AnimationBlender ------------------------------------------------------

bool AnimationBlender::activeFinished() const {
    for (const auto& L : m_layers) {
        if (L.targetWeight <= 0.5f) continue;          // fading out вЂ” not the active pose
        if (L.loop || !L.clip || L.clip->duration <= 0.f) return false;
        return L.time >= L.clip->duration - 1e-4f;
    }
    return false;
}

void AnimationBlender::setMix(const std::vector<MixEntry>& entries,
                             const std::vector<float>& times, bool loop) {
    // A layer represents one authored state member. clipId names cached data, while memberId keeps
    // aliases that share both a clip and a mask from overwriting each other.
    const auto sameLayer = [](const MixEntry& e, const Layer& L) {
        return e.memberId == L.memberId;
    };
    // Drop any layer whose authored member is no longer part of the mix.
    m_layers.erase(std::remove_if(m_layers.begin(), m_layers.end(), [&](const Layer& L) {
        for (const auto& e : entries) if (sameLayer(e, L)) return false;
        return true;
    }), m_layers.end());
    for (size_t i = 0; i < entries.size(); ++i) {
        const MixEntry& e = entries[i];
        if (!e.clip) continue;
        const float t = i < times.size() ? times[i] : 0.f;
        Layer* layer = nullptr;
        for (auto& L : m_layers) if (sameLayer(e, L)) { layer = &L; break; }
        if (!layer) { m_layers.push_back(Layer{e.clip}); layer = &m_layers.back(); }
        layer->time = t;
        layer->loop = loop;
        layer->weight = e.weight;         // snap: no crossfade ramp for a normalized-time mix
        layer->targetWeight = e.weight;
        layer->clipId = e.clipId;
        layer->speed = 1.f;               // the instance scales dt itself; layers advance nothing here
        layer->excludeRootPoint = e.excludeRootPoint;
        layer->mask = e.mask;
        layer->memberId = e.memberId;
        layer->rootGroup = e.rootGroup;
    }
}

void AnimationBlender::setOffset(uint64_t memberId, const RigidXf& offset) {
    for (auto& L : m_layers)
        if (L.memberId == memberId) { L.offset = offset; L.hasOffset = true; }
}

bool AnimationBlender::isPlaying(uint64_t clipId) const {
    if (!clipId) return false;
    for (const auto& L : m_layers) {
        if (L.clipId != clipId || L.targetWeight <= 0.5f) continue; // not the active pose
        // The engine gates the whole test on length > 0 (`node.length > 0.0`) and
        // otherwise reports NOT playing вЂ” a zero/unparsed-length clip must not read as a clip that
        // never ends. Only then does loop -> always playing, else forward playhead before the end.
        if (!L.clip || L.clip->duration <= 0.f) return false;
        if (L.loop) return true;
        return L.time < L.clip->duration - 1e-4f;
    }
    return false;
}

float AnimationBlender::speed() const {
    for (const auto& L : m_layers)
        if (L.targetWeight > 0.5f) return L.speed;
    return 1.f;
}

void AnimationBlender::setSpeed(float speed) {
    for (auto& L : m_layers)
        if (L.targetWeight > 0.5f) { L.speed = speed; return; }
}

float AnimationBlender::activeTimeFraction() const {
    for (const auto& L : m_layers) {
        if (L.targetWeight <= 0.5f) continue;
        if (!L.clip || L.clip->duration <= 0.f) return 0.f;
        return L.time / L.clip->duration;
    }
    return 0.f;
}

float AnimationBlender::activeTimeSeconds() const {
    for (const auto& L : m_layers)
        if (L.targetWeight > 0.5f) return L.time;
    return 0.f;
}

void AnimationBlender::setTimeFraction(float fraction) {
    for (auto& L : m_layers)
        if (L.clip) L.time = L.clip->duration * fraction;
}

void AnimationBlender::evaluate(std::vector<BlendedBonePose>& out) const {
    PoseFrame frame;
    evaluateFrame(frame);
    out = std::move(frame.bones);
    // Legacy callers still receive root_point as a trailing bone.
    if (frame.root.hasPosition || frame.root.hasRotation) {
        static const uint64_t kRootPoint = core::math::Hash64::hashString("root_point", 0);
        out.push_back({kRootPoint, frame.root.hasPosition, frame.root.hasRotation,
                       frame.root.px, frame.root.py, frame.root.pz,
                       frame.root.qx, frame.root.qy, frame.root.qz, frame.root.qw});
    }
}

void AnimationBlender::evaluateFrame(PoseFrame& out) const {
    out.bones.clear();
    out.rotParts.clear();
    out.root = {};
    // Per-bone weighted accumulation. Positions: weighted mean. Rotations: sign-aligned to the
    // running sum, weight-summed, then renormalized (nlerp вЂ” fine for small idle deltas).
    struct Acc {
        double px = 0, py = 0, pz = 0, wp = 0;
        double qx = 0, qy = 0, qz = 0, qw = 0, wr = 0;
        std::vector<RotPart> parts;
    };
    std::unordered_map<uint64_t, Acc> acc;
    // The root (alignment/root-motion target) is split out as controller motion; one machine =
    // one definition, so the first layer's clip/group names it.
    uint64_t rootHash = rootPointHash();
    if (!m_layers.empty()) {
        const Layer& first = m_layers.front();
        rootHash = first.clip ? rootHashOf(first.rootGroup.get(), *first.clip)
                              : rootHashOf(first.rootGroup.get());
    }
    for (const auto& L : m_layers) {
        if (L.weight <= 1e-4f || !L.clip) continue;
        for (const auto& tr : L.clip->tracks) {
            if (L.excludeRootPoint && tr.boneNameHash == rootHash) continue;
            // Per-bone blend mask (upper_body etc.): scale this layer's contribution to this bone.
            // No mask = full body. A zero weight leaves the bone entirely to the lower layers.
            const float w = L.mask ? L.weight * L.mask->weightFor(tr.boneNameHash) : L.weight;
            if (w <= 1e-4f) continue;
            TrackSample s = sampleTrack(tr, L.time);
            // A flagged group other than the root samples C(t) * Offset (both samplers);
            // the root itself is advanced by the animator's root composite instead.
            if (L.hasOffset && tr.boneNameHash != rootHash && isFlaggedGroup(L.rootGroup.get(), tr.boneNameHash)) {
                if (s.hasPos) {
                    double x, y, z;
                    L.offset.rotate(s.px, s.py, s.pz, x, y, z);
                    s.px = float(x + L.offset.px); s.py = float(y + L.offset.py); s.pz = float(z + L.offset.pz);
                }
                if (s.hasRot) {
                    const double oq[4] = {L.offset.qx, L.offset.qy, L.offset.qz, L.offset.qw};
                    const double sq[4] = {s.qx, s.qy, s.qz, s.qw};
                    double o[4];
                    RigidXf::qmul(oq, sq, o);
                    s.qx = float(o[0]); s.qy = float(o[1]); s.qz = float(o[2]); s.qw = float(o[3]);
                }
            }
            Acc& a = acc[tr.boneNameHash];
            if (s.hasPos) { a.px += w * s.px; a.py += w * s.py; a.pz += w * s.pz; a.wp += w; }
            if (s.hasRot) {
                float qx = s.qx, qy = s.qy, qz = s.qz, qw = s.qw;
                // Sign alignment is against the running sum.
                if (a.qx * qx + a.qy * qy + a.qz * qz + a.qw * qw < 0.0) { qx = -qx; qy = -qy; qz = -qz; qw = -qw; }
                a.qx += w * qx; a.qy += w * qy; a.qz += w * qz; a.qw += w * qw; a.wr += w;
                a.parts.push_back({w, s.qx, s.qy, s.qz, s.qw});
            }
        }
    }
    out.bones.reserve(acc.size());
    for (const auto& [hash, a] : acc) {
        BlendedBonePose p;
        p.boneNameHash = hash;
        if (a.wp > 0) { p.hasPos = true; p.px = float(a.px / a.wp); p.py = float(a.py / a.wp); p.pz = float(a.pz / a.wp); }
        if (a.wr > 0) {
            const double len = std::sqrt(a.qx * a.qx + a.qy * a.qy + a.qz * a.qz + a.qw * a.qw);
            if (len > 1e-9) { p.hasRot = true; p.qx = float(a.qx / len); p.qy = float(a.qy / len); p.qz = float(a.qz / len); p.qw = float(a.qw / len); }
            p.rotSumLen = float(len);
        }
        p.coverage = std::clamp(float(std::max(a.wp, a.wr)), 0.f, 1.f);
        p.posWeight = float(a.wp);
        p.rotWeight = float(a.wr);
        if (hash == rootHash) {
            out.root.hasPosition = p.hasPos;
            out.root.hasRotation = p.hasRot;
            out.root.px = p.px; out.root.py = p.py; out.root.pz = p.pz;
            out.root.qx = p.qx; out.root.qy = p.qy; out.root.qz = p.qz; out.root.qw = p.qw;
        } else {
            p.rotPartBegin = static_cast<uint32_t>(out.rotParts.size());
            p.rotPartCount = static_cast<uint32_t>(a.parts.size());
            out.rotParts.insert(out.rotParts.end(), a.parts.begin(), a.parts.end());
            out.bones.push_back(p);
        }
    }
}

float evalWeightExpr(const std::string& expr, const std::unordered_map<uint64_t, float>& params) {
    if (expr.empty()) return 0.f;
    // Compiled once per distinct string (expressions compile at parse time). std::unordered_map nodes are
    // reference-stable, so the lock only covers lookup/insert. No declared-name set is available
    // here, so every non-function identifier is a variable that reads 0 when absent from `params`.
    static std::mutex s_mutex;
    static std::unordered_map<std::string, AnimExpression> s_cache;
    const AnimExpression* prog;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        auto it = s_cache.find(expr);
        if (it == s_cache.end()) it = s_cache.emplace(expr, AnimExpression::compile(expr)).first;
        prog = &it->second;
    }
    return prog->eval(params);
}

BlendedBonePose blendBonePose(const BlendedBonePose& lower, const BlendedBonePose& upper, float t) {
    BlendedBonePose r;
    r.boneNameHash = upper.boneNameHash;
    r.hasPos = lower.hasPos || upper.hasPos;
    r.hasRot = lower.hasRot || upper.hasRot;
    r.coverage = std::max(lower.coverage, upper.coverage);

    if (lower.hasPos && upper.hasPos) {
        r.px = lower.px + (upper.px - lower.px) * t;
        r.py = lower.py + (upper.py - lower.py) * t;
        r.pz = lower.pz + (upper.pz - lower.pz) * t;
    } else {
        const BlendedBonePose& s = upper.hasPos ? upper : lower;
        r.px = s.px; r.py = s.py; r.pz = s.pz;
    }

    if (lower.hasRot && upper.hasRot) {
        float ux = upper.qx, uy = upper.qy, uz = upper.qz, uw = upper.qw;
        if (lower.qx * ux + lower.qy * uy + lower.qz * uz + lower.qw * uw < 0.f) {
            ux = -ux; uy = -uy; uz = -uz; uw = -uw;
        }
        float x = lower.qx + (ux - lower.qx) * t;
        float y = lower.qy + (uy - lower.qy) * t;
        float z = lower.qz + (uz - lower.qz) * t;
        float w = lower.qw + (uw - lower.qw) * t;
        const float len = std::sqrt(x*x + y*y + z*z + w*w);
        if (len > 1e-9f) { r.qx = x/len; r.qy = y/len; r.qz = z/len; r.qw = w/len; }
        else { r.qx = upper.qx; r.qy = upper.qy; r.qz = upper.qz; r.qw = upper.qw; }
    } else {
        const BlendedBonePose& s = upper.hasRot ? upper : lower;
        r.qx = s.qx; r.qy = s.qy; r.qz = s.qz; r.qw = s.qw;
    }
    return r;
}

} // namespace render
