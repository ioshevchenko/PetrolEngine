#ifndef PETROLENGINE_IKSOLVE_HPP
#define PETROLENGINE_IKSOLVE_HPP

// IK modifier rotation-only solve. Works directly on the unit's SceneNode bone tree: rotating bone i
// and writing its LOCAL rotation back is equivalent to "rotate bone i and every later chain bone
// about bone i's world position", because the later chain bones are its descendants.
//
// Also: the position solve + positioned rotation for defs with `<position>` and the Mirror
// modifier. Out of scope: lock/animation positioner and rotator types (unused in shipped data).

#include <algorithm>
#include <cmath>
#include <functional>
#include <vector>

#include "SceneNode.hpp"
#include "render/Modifier.hpp"

namespace world::ik {

// Root-first chain ending at the end effector. `bones[i]` is the authored <bone> record of
// `nodes[i]`, or nullptr for a bone the definition does not list (weight 0: it only carries its
// children along).
struct Chain {
    std::vector<SceneNode*> nodes;
    std::vector<const render::IkBoneWeight*> bones;
    [[nodiscard]] bool empty() const { return nodes.empty(); }
    [[nodiscard]] SceneNode* end() const { return nodes.empty() ? nullptr : nodes.back(); }
};

using Resolver = std::function<SceneNode*(uint64_t nameHash)>;

// The chain runs from the TOPMOST listed bone that is an ancestor-or-self of the <target> object
// down to the target. (Assumption: the original chain membership derivation was not read; for the
// rotation solve only the part at and below the first weighted bone can matter.)
inline Chain buildChain(const render::IkModifier& def, const Resolver& resolve) {
    Chain chain;
    SceneNode* const target = resolve ? resolve(def.targetName) : nullptr;
    if (!target) return chain;
    std::vector<SceneNode*> upward;   // end first
    for (SceneNode* n = target; n; n = n->getParent()) upward.push_back(n);
    const auto listed = [&](const SceneNode* n) -> const render::IkBoneWeight* {
        const uint64_t h = n->getName().raw_hash();
        for (const auto& b : def.bones) if (b.boneHash == h) return &b;
        return nullptr;
    };
    size_t top = upward.size();
    for (size_t i = 0; i < upward.size(); ++i) if (listed(upward[i])) top = i;
    if (top == upward.size()) return chain;
    for (size_t i = top + 1; i-- > 0;) {
        chain.nodes.push_back(upward[i]);
        chain.bones.push_back(listed(upward[i]));
    }
    return chain;
}

// Chain for a def with a positioner: from the target up to the model's top object
// (the walk stops at the first object the resolver does not map back to itself), root first.
// Authored bones outside that chain are dropped; the write-back rule makes the whole chain a no-op
// unless some chain bone has translate or rotate > 0.
inline Chain buildPositionChain(const render::IkModifier& def, const Resolver& resolve) {
    Chain chain;
    SceneNode* const target = resolve ? resolve(def.targetName) : nullptr;
    if (!target) return chain;
    std::vector<SceneNode*> upward;   // end first
    for (SceneNode* n = target; n; n = n->getParent()) {
        if (resolve(n->getName().raw_hash()) != n) break;
        upward.push_back(n);
    }
    bool weighted = false;
    for (size_t i = upward.size(); i-- > 0;) {
        const uint64_t h = upward[i]->getName().raw_hash();
        const render::IkBoneWeight* rec = nullptr;
        for (const auto& b : def.bones) if (b.boneHash == h) { rec = &b; break; }
        if (rec && (rec->translate > 0.f || rec->rotate > 0.f)) weighted = true;
        chain.nodes.push_back(upward[i]);
        chain.bones.push_back(rec);
    }
    if (!weighted) { chain.nodes.clear(); chain.bones.clear(); }
    return chain;
}

namespace detail {

using core::math::Quaternion;
using core::math::Vector3;

inline Quaternion axisAngle(const Vector3& axis, float angle) {
    const float h = angle * 0.5f, s = std::sin(h);
    return Quaternion(axis.x * s, axis.y * s, axis.z * s, std::cos(h));
}

// Axis branch: keep only the twist of the world delta (target * conj(endRot)) about `aW`.
inline Quaternion twistTarget(const Quaternion& target, const Quaternion& endRot, const Vector3& aWorld) {
    const float al = aWorld.length();
    if (al < 1e-6f) return target;
    const Vector3 a(aWorld.x / al, aWorld.y / al, aWorld.z / al);
    const Quaternion qd = target * endRot.inverse();
    // p: unit vector perpendicular to `a` (zero the smallest-magnitude component, swap/negate the
    // other two).
    Vector3 p;
    const float ax = std::fabs(a.x), ay = std::fabs(a.y), az = std::fabs(a.z);
    if (ax <= ay && ax <= az) p = Vector3(0.f, a.z, -a.y);
    else if (ay <= az)        p = Vector3(a.z, 0.f, -a.x);
    else                      p = Vector3(a.y, -a.x, 0.f);
    p = p.normalize();
    Vector3 p2 = qd.rotate(p);
    p2 = p2 - a * p2.dot(a);
    const float l2 = p2.length();
    if (l2 < 1e-4f) return endRot;                 // zero p2 -> no twist
    p2 = Vector3(p2.x / l2, p2.y / l2, p2.z / l2);
    const Vector3 c = p.cross(p2);
    const float cl = c.length();
    if (cl < 1e-6f) return endRot;                 // zero twist axis: identity twist
    const float angle = std::acos(std::clamp(p.dot(p2), -1.f, 1.f));
    return axisAngle(Vector3(c.x / cl, c.y / cl, c.z / cl), angle) * endRot;
}

} // namespace detail

// Rotation-only solve. `weight` is the modifier's fade weight. The target rotation is
// evaluated once, before the iteration loop, from the end effector's pre-solve world rotation.
inline void solveRotation(const Chain& chain, const render::IkModifier& def,
                          render::ModifierInstance& inst, float weight) {
    using core::math::Quaternion;
    using core::math::Vector3;
    if (chain.empty() || weight <= 0.f) return;
    SceneNode* const end = chain.end();
    const int iterations = std::max(1, def.iterations);
    const Quaternion target = inst.resolveTarget(end->getPosition(), end->getRotation());
    for (int it = 0; it < iterations; ++it) {
        for (size_t i = 0; i < chain.nodes.size(); ++i) {
            const render::IkBoneWeight* b = chain.bones[i];
            if (!b || b->rotate <= 0.f) continue;
            SceneNode* const node = chain.nodes[i];
            const Quaternion endRot = end->getRotation();
            Quaternion tgt = target;
            if (b->hasAxis) {
                const Vector3 aW = node->getRotation().rotate(Vector3(b->axisX, b->axisY, b->axisZ));
                tgt = detail::twistTarget(target, endRot, aW);
            }
            const float w = weight * std::clamp(b->rotate / static_cast<float>(iterations), 0.f, 1.f);
            if (w != 1.f) tgt = endRot.slerp(tgt, w);
            Quaternion d = tgt * endRot.inverse();
            if (d.w < 0.f) d = d * -1.f;                      // shortest arc
            const float sinHalf = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
            if (sinHalf < 1e-7f) continue;
            float angle = 2.f * std::atan2(sinHalf, d.w);
            const float maxAngle = b->maxRotate / static_cast<float>(iterations);
            angle = std::min(angle, maxAngle);
            if (angle <= 0.f) continue;
            const Vector3 axis(d.x / sinHalf, d.y / sinHalf, d.z / sinHalf);
            const Quaternion delta = detail::axisAngle(axis, angle);
            SceneNode* const parent = node->getParent();
            const Quaternion parentRot = parent ? parent->getRotation() : Quaternion();
            node->setRotation(parentRot.inverse() * (delta * node->getRotation()));
        }
    }
}

namespace detail {

inline Vector3 normalizeOrZero(const Vector3& v) {
    const float len = v.length();
    return len < 1e-4f ? Vector3(0.f, 0.f, 0.f) : Vector3(v.x / len, v.y / len, v.z / len);
}
inline bool nearVec(const Vector3& a, const Vector3& b) {
    return std::fabs(a.x - b.x) <= 1e-5f && std::fabs(a.y - b.y) <= 1e-5f && std::fabs(a.z - b.z) <= 1e-5f;
}
inline Vector3 toLocalOffset(const SceneNode* node, const Vector3& worldDelta) {
    const SceneNode* parent = node->getParent();
    return parent ? parent->getRotation().inverse().rotate(worldDelta) : worldDelta;
}
inline void rotateNodeAboutSelf(SceneNode* node, const Quaternion& worldDelta) {
    const SceneNode* parent = node->getParent();
    const Quaternion parentRot = parent ? parent->getRotation() : Quaternion();
    node->setRotation(parentRot.inverse() * (worldDelta * node->getRotation()));
}

} // namespace detail

// Position solve. Per iteration, per chain bone root->end
// with a record: translate phase (end pulled towards `target`, length-clamped, then x weight; moving
// bone i carries every later bone along as its descendants), then the rotate phase (swing end onto
// target about bone i, angle clamp, slerp by weight*f). max_rotate/max_translate are divided by the
// iterations at use.
inline void solvePosition(const Chain& chain, const render::IkModifier& def,
                          const core::math::Vector3& target, float weight) {
    using core::math::Quaternion;
    using core::math::Vector3;
    if (chain.empty() || weight <= 0.f) return;
    SceneNode* const end = chain.end();
    const int iterations = std::max(1, def.iterations);
    const float iters = static_cast<float>(iterations);
    for (int it = 0; it < iterations; ++it) {
        for (size_t i = 0; i < chain.nodes.size(); ++i) {
            const render::IkBoneWeight* b = chain.bones[i];
            if (!b) continue;
            SceneNode* const node = chain.nodes[i];
            if (b->translate > 0.f) {
                const float f = std::clamp(b->translate / iters, 0.f, 1.f);
                Vector3 d = (target - end->getPosition()) * f;
                const float maxT = b->maxTranslate / iters;
                if (d.dot(d) > maxT * maxT) d = detail::normalizeOrZero(d) * maxT;
                d = d * weight;
                node->setPosition(node->getLocalPosition() + detail::toLocalOffset(node, d));
            }
            if (b->rotate > 0.f) {
                const float f = std::clamp(b->rotate / iters, 0.f, 1.f);
                const Vector3 P = node->getPosition();
                const Vector3 a = detail::normalizeOrZero(end->getPosition() - P);
                Vector3 bv = detail::normalizeOrZero(target - P);
                if (b->hasAxis) {
                    const Vector3 aW = node->getRotation().rotate(Vector3(b->axisX, b->axisY, b->axisZ));
                    bv = bv + aW * (aW.dot(a) - aW.dot(bv));        // not renormalised
                }
                if (detail::nearVec(a, bv)) continue;
                const Vector3 zero(0.f, 0.f, 0.f);
                if (detail::nearVec(a, zero) || detail::nearVec(bv, zero)) continue;
                const Vector3 axis = detail::normalizeOrZero(a.cross(bv));
                float angle = std::acos(std::clamp(a.dot(bv), -1.f, 1.f));
                const float maxR = b->maxRotate / iters;
                angle = std::clamp(angle, -maxR, maxR);
                const Quaternion r = Quaternion().slerp(detail::axisAngle(axis, angle), weight * f);
                detail::rotateNodeAboutSelf(node, r);
            }
        }
    }
}

// Rotation step when the def has a positioner: one shot, no iterations, no rotate factor, no
// max_rotate clamp. k = the end effector (inferred: the original k is the last chain entry with an
// animatable group, i.e. the end for rigs whose objects all have groups). At weight 1 the end's
// world rotation becomes `target`.
inline void solvePositionedRotation(const Chain& chain, const core::math::Quaternion& target, float weight) {
    using core::math::Quaternion;
    using core::math::Vector3;
    if (chain.empty() || weight <= 0.f) return;
    SceneNode* const end = chain.end();
    const render::IkBoneWeight* b = chain.bones.back();
    const Quaternion endRot = end->getRotation();
    Quaternion tgt = target;
    if (b && b->hasAxis)
        tgt = detail::twistTarget(target, endRot, endRot.rotate(Vector3(b->axisX, b->axisY, b->axisZ)));
    if (weight != 1.f) tgt = endRot.slerp(tgt, weight);
    detail::rotateNodeAboutSelf(end, tgt * endRot.inverse());
}

// Mirror apply on the pair objects' LOCAL transforms:
// snapshot both sides first, then each takes its partner's snapshot blended by the fade weight.
inline void applyMirror(const render::IkModifier& def, float weight, const Resolver& resolve) {
    using core::math::Quaternion;
    using core::math::Vector3;
    using Transform = render::MirrorPair::Transform;
    if (def.mirrorPairs.empty() || weight <= 0.f || !resolve) return;
    struct Snap { SceneNode* a; SceneNode* b; Vector3 posA, posB; Quaternion rotA, rotB; };
    std::vector<Snap> snaps;
    snaps.reserve(def.mirrorPairs.size());
    for (const auto& pair : def.mirrorPairs) {
        SceneNode* a = resolve(pair.first);
        SceneNode* b = resolve(pair.second);
        if (!a || !b) continue;
        Snap s{a, b, -a->getLocalPosition(), -b->getLocalPosition(), a->getLocalRotation(), b->getLocalRotation()};
        const auto conv = [&](Vector3& pos, Quaternion& q) {
            if (pair.transform == Transform::Root) {
                q = Quaternion(q.w, -q.z, q.y, -q.x);        // R * q, R = (1,0,0,0)
                pos = Vector3(pos.x, -pos.y, -pos.z);        // R applied once more: (-x,y,z) of the original
            } else if (pair.transform == Transform::Inverse) {
                q = Quaternion(q.w, q.z, -q.y, -q.x);        // q * R
            }
        };
        conv(s.posA, s.rotA);
        conv(s.posB, s.rotB);
        snaps.push_back(s);
    }
    for (const Snap& s : snaps) {
        s.a->setRotation(s.a->getLocalRotation().slerp(s.rotB, weight));
        s.b->setRotation(s.b->getLocalRotation().slerp(s.rotA, weight));
        s.a->setPosition(s.a->getLocalPosition() * (1.f - weight) + s.posB * weight);
        s.b->setPosition(s.b->getLocalPosition() * (1.f - weight) + s.posA * weight);
    }
}

// One modifier apply: chain build + solve with the instance's fade weight. Defs with a
// `<position>` run the position solve and then the positioned rotation; all others keep the
// rotation-only solve. Mirror defs swap the biped pairs.
inline void apply(const render::IkModifier& def, render::ModifierInstance& inst, const Resolver& resolve) {
    if (def.kind == render::IkModifier::Kind::Mirror) {
        applyMirror(def, inst.blend(), resolve);
        return;
    }
    if (!def.hasPositioner) {
        solveRotation(buildChain(def, resolve), def, inst, inst.blend());
        return;
    }
    const Chain chain = buildPositionChain(def, resolve);
    const float weight = inst.blend();
    if (chain.empty() || weight <= 0.f) return;
    solvePosition(chain, def, inst.targetPosition(), weight);
    if (def.hasRotator) {
        // Evaluated from the end pose AFTER the position solve.
        const core::math::Quaternion tgt =
            inst.resolveTarget(chain.end()->getPosition(), chain.end()->getRotation());
        solvePositionedRotation(chain, tgt, weight);
    }
}

} // namespace world::ik

#endif
