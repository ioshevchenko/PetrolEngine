#include "GameObject.hpp"
#include "Scene.hpp"
#include "ObjectMembership.hpp"
#include "UnitStateRules.hpp"
#include "AnimationMotion.hpp"
#include "LinkTransform.hpp"
#include "AttachmentTransform.hpp"
#include "AnimationPoseApplication.hpp"
#include "IkSolve.hpp"
#include "physics/PhysicsWorld.hpp"
#include "GameObjectLifecycle.hpp"
#include "PhysicsMetadata.hpp"
#include "core/Math/Hash64.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_set>

// Set of currently-alive units (see GameObject::isLive). Pointer-keyed; entries are added in the ctor
// and removed in the dtor, so a lookup by a dangling GameObject* is safe (it simply isn't present).
static std::unordered_set<const GameObject*> s_liveUnits;

// The set lookup must come first and gate the m_dead read: a dangling pointer is simply absent, so
// we never dereference it. A pointer that IS present is safe to read, and m_dead then distinguishes
// "deleted but still referenced from Lua" from "live".
bool GameObject::isLive(const GameObject* u) {
    return u && s_liveUnits.find(u) != s_liveUnits.end() && !u->m_dead;
}

// BodyId -> owning unit. Jolt hands a raycast back as a body id; every damage path in Lua needs
// the GameObject behind it. Entries are added as bodies are created and removed with the unit, so a
// stale id simply misses instead of resolving to a freed unit.
static std::unordered_map<uint32_t, GameObject*> s_unitByBody;

void GameObject::registerBody(const uint32_t bodyId, GameObject* owner) {
    if (bodyId == 0xFFFFFFFFu || !owner) return;
    s_unitByBody[bodyId] = owner;
}

void GameObject::unregisterBodies(const GameObject* owner) {
    for (auto it = s_unitByBody.begin(); it != s_unitByBody.end();)
        it = (it->second == owner) ? s_unitByBody.erase(it) : std::next(it);
}

GameObject* GameObject::byBody(const uint32_t bodyId) {
    const auto it = s_unitByBody.find(bodyId);
    return it == s_unitByBody.end() ? nullptr : it->second;
}

void GameObject::setEnabled(bool e) {
    if (e == isEnabled()) return;   // set_enabled: same value is a no-op
    const bool oldEnabled = isEnabled();
    SceneNode::setEnabled(e);
    // GameObject enabled and per-body enabled are separate flags; effective actor presence is
    // unitEnabled && bodyEnabled. set_enabled(false) removes the unit's bodies from every physics
    // query (mission disable_collision barriers), while re-enabling restores only bodies whose
    // own flag is set. Each transition creates/destroys the physics actor.
    if (auto& phys = physics::PhysicsWorld::instance(); phys.ready()) {
        for (auto& b : m_physicsBodies) {
            if (b.bodyId == physics::INVALID_BODY) continue;
            const bool wasActive = world::unit_state::bodyActive(oldEnabled, b.enabled);
            const bool nowActive = world::unit_state::bodyActive(e, b.enabled);
            if (nowActive == wasActive) continue;
            if (nowActive) {
                core::math::Vector3 targetPos;
                core::math::Quaternion targetRot;
                bodyTargetTransform(b, targetPos, targetRot);
                phys.setBodyTransform(b.bodyId, targetPos, targetRot);
                phys.setBodyEnabled(b.bodyId, true);
                applyBodyEnableVelocity(b.bodyId, targetPos, targetRot, true);
            } else {
                phys.setBodyEnabled(b.bodyId, false);
            }
        }
    }
    // set_enabled does NOT mutate linked children's enabled flags; directory-tree hiding
    // of masks/weapons is done by Lua walking children(), and late-linked children are gated
    // visually through the ancestor chain in Scene::renderWithCamera. Registration in the active
    // update list follows enabled (no category/active-flag term).
    if (auto* world = core::Scene::instance())
        world->refreshUnitRegistration(*this);
}

GameObject::GameObject(
    const core::math::Quaternion &rotation,
    const core::math::Vector3 &position,
    const core::Idstring &name
) : SceneNode(name, position, rotation),
    m_id(next_id++),
    m_typeName("unit") {
    s_liveUnits.insert(this);
}

void GameObject::addMesh(render::Mesh &&mesh, const core::math::Vector3 &localPos, const core::math::Quaternion &localRot,
                   const core::math::Vector3 &localScale,
                   std::vector<MeshInstance::AtomMaterial> atomMaterials,
                   const core::math::Vector3 &boundsMin, const core::math::Vector3 &boundsMax) {
    MeshInstance mi{std::move(mesh), localPos, localRot, localScale};
    mi.boundsMin = boundsMin;
    mi.boundsMax = boundsMax;
    mi.atomMaterials = std::move(atomMaterials);
    m_meshes.push_back(std::move(mi));
    m_cullRadius = -1.f;
}

std::vector<MeshInstance> &GameObject::getMeshes() {
    return m_meshes;
}

void GameObject::setAnimationsEnabled(bool enabled) {
    if (enabled == m_animationsEnabled) return;
    // Disabling removes the position/rotation controllers but does not rewrite the SceneNode
    // local matrix. It therefore freezes the fully blended current pose.
    m_animationsEnabled = enabled;
}

float GameObject::cullRadius() const {
    if (m_cullRadius >= 0.f) return m_cullRadius;
    float r2 = 0.f;
    for (const auto &mi : m_meshes) {
        for (int ci = 0; ci < 8; ci++) {
            const core::math::Vector3 c(
                (ci & 1) ? mi.boundsMax.x : mi.boundsMin.x,
                (ci & 2) ? mi.boundsMax.y : mi.boundsMin.y,
                (ci & 4) ? mi.boundsMax.z : mi.boundsMin.z);
            const core::math::Vector3 p(mi.localPos.x + c.x * mi.localScale.x,
                                        mi.localPos.y + c.y * mi.localScale.y,
                                        mi.localPos.z + c.z * mi.localScale.z);
            const float m2 = p.x * p.x + p.y * p.y + p.z * p.z;
            if (m2 > r2) r2 = m2;
        }
    }
    m_cullRadius = std::sqrt(r2);
    return m_cullRadius;
}

namespace {
    world::animation::AnimationLodEnvironment g_animationLodEnvironment;
}

void GameObject::setAnimationLodEnvironment(world::animation::AnimationLodEnvironment env) {
    g_animationLodEnvironment = std::move(env);
}

void GameObject::updateAnimation(float dt) {
    // The animation update runs queued key callbacks after animator evaluation and root motion,
    // before modifiers/IK. Take over the flush so it happens at that point below.
    m_animationController.machine().setManualKeyFlush(true);
    if (m_animationsEnabled && m_animationController.machine().active()) {
        // Animation LOD: decide whether the animator evaluates this frame. With no engine
        // environment installed (the seam in AnimationLod.hpp) every frame evaluates.
        bool evaluate = true;
        if (g_animationLodEnvironment.installed()) {
            const auto& env = g_animationLodEnvironment;
            evaluate = world::animation::animationLodShouldEvaluate(
                m_animationLod, env.cameraDistance(*this, m_animationLod.radius),
                [&] { return env.visible && env.visible(*this, m_animationLod.radius); },
                [&] { return env.culled && env.culled(*this); });
        }
        // Root motion is expressed in the unit's world frame. When the asset declares an orientation
        // node, that node carries the unit's public world orientation; Scene::spawnUnit compensates
        // the synthetic GameObject root rotation so the node lands on the requested world pose.
        core::math::Quaternion animationUnitRotation = getRotation();
        if (SceneNode* orient = orientationObject(); orient && orient != this)
            animationUnitRotation = orient->getRotation();
        m_animationController.update(dt, evaluate, animationUnitRotation);
        // A timed animation key may disable the unit from inside update(). Disabling removes the
        // controllers and freezes the current SceneNode matrices, so do not overwrite that frozen
        // pose with another evaluation after the callback.
        if (!m_animationsEnabled) return;
        // set_driving("animation"): the engine, not Lua, carries the unit along the root track for
        // the length of a scripted act (CopActionAct sets the mode and then only mirrors the
        // resulting transform back into the movement controller). Applied from the per-frame
        // DIFFERENCE of the root curve — the absolute curve itself compounds, which is what made the
        // 2026-08-22 "copy root_point's world transform onto the unit" attempt fly the character off
        // the level. Nothing is drained here: get_animation_delta_position stays whole for
        // CopActionWalk's act-walk velocity.
        // The engine moves/rotates and applies the pose only inside the evaluated branch, and the
        // root delta is stored only for dt > 0.
        // DrivingMode::OrientationObject needs no separate root write in this port: public
        // Unit:position/rotation/set_position/set_rotation (WorldBinding) already target the
        // asset-provided orientation/pivot child, and the object root is solved so that node lands
        // at the requested world frame. The orientation-node mode snaps the object cache to that
        // same node, which is observable-equivalent here; writing root = orientation->getPosition()
        // would instead double-apply the child's local offset each frame.
        if (evaluate && dt > 0.f && m_driving == world::DrivingMode::Animation) {
            const auto driven = world::applyAnimationDriving(m_driving, getPosition(), getRotation(),
                                                      m_animationController.lastTickDeltaPosition(),
                                                      m_animationController.lastTickDeltaRotation());
            setPosition(driven.position);
            setRotation(driven.rotation);
        }
        // The state machine blends its weighted layers into one local pose per animated bone; apply
        // each onto the matching bone SceneNode node (matched by name hash). Scene::draw's skinning
        // palette then reads the bones' composed world transforms.
        //
        // a_weapon_* locator tracks in the shipped menu clips contain their authored grip
        // translation and rotation. They are not SkinBones members, but Unit:link consumes their
        // final SceneNode pose, so both channels must still be applied.
        // A skipped frame keeps the previous pose (the pose is applied only on evaluated frames).
        static const std::vector<render::BlendedBonePose> kNoPose;
        const auto& pose = evaluate ? m_animationController.pose().bones : kNoPose;
        // The definition's alignment bone (root_point, or rp_* for vehicles/props).
        const uint64_t explicitRootHash = m_animationController.machine().rootBoneHash();
        for (const auto &p : pose) {
            SceneNode *node = getObject(core::Idstring(p.boneNameHash));
            if (!node || node == this) continue;  // skip unmatched bones and the unit root
            // PoseFrame::root already carries root_point separately. Exclude that explicit channel
            // only; hierarchy depth is not root identity, and ordinary skeleton nodes can be direct
            // children of the GameObject on valid rigs.
            if (!world::shouldApplySkeletonPose(p.boneNameHash, explicitRootHash)) continue;
            if (p.hasPos) {
                node->setPosition(core::math::Vector3(p.px, p.py, p.pz));
            }
            // No IK solver is implemented in this task, so the clip remains authoritative for Head.
            // Suppressing it without a replacement leaves head attachments at a stale orientation.
            if (p.hasRot && world::shouldApplyClipRotation(p.boneNameHash, false))
                node->setRotation(core::math::Quaternion(p.qx, p.qy, p.qz, p.qw));
        }
    }

    // Queued key events (scripting layer) run now — after the pose and root motion, before IK.
    m_animationController.machine().flushKeyEvents();

    // Animator modifier pass. After the composite, root delta, driving and the key flush: finished
    // instances are dropped, then each active modifier (ascending definition parse serial) advances
    // its fade and solves its IK chain on top of the pose written above. Activation comes only from
    // machine:force_modifier/allow_modifier and the targets from the Lua modifier object
    // (set_target_*); there is no synthetic target. Runs once per evaluated animator step
    // (LOD-skipped frames keep the previous result). A key callback can switch animations off
    // (death: switch_to_ragdoll); the engine removes the controllers then, so do not solve one
    // last IK pass over a corpse that is already owned by physics.
    if (m_animationDefHash && m_animationsEnabled) {
        m_animationController.machine().runModifierPass(
            [this](render::ModifierInstance& inst) {
                const render::IkModifier* def = inst.def();
                if (!def) return;
                world::ik::apply(*def, inst, [this](uint64_t h) -> SceneNode* {
                    SceneNode* o = getObject(core::Idstring(h));
                    return o == this ? nullptr : o;
                });
            });
    }

    // GameObject-local animation groups declared by the asset: advance each playing group and write
    // the sampled local transform onto its SceneNode nodes. Track values are absolute local
    // (key 0 = rest), so a finished one-shot ends exactly back at the bind pose.
    for (size_t i = 0; i < m_activeGroupAnims.size();) {
        ActiveGroupAnim &a = m_activeGroupAnims[i];
        if (!a.playing) {
            ++i;
            continue;
        }
        const float dur = animGroupLength(a.group);
        a.t += dt * a.speed;
        float t = a.t;
        bool finished = false;
        bool hold = false;
        if (a.loop) {
            if (dur > 0.f) t = std::fmod(t, dur);
        } else if (a.endTime >= 0.f && t >= a.endTime) {
            // anim_play_to: stop AT the mark and keep that pose. Unlike a finished one-shot the
            // entry stays alive holding its transform, because for these clips the mid-clip pose IS
            // the state — a door's anim_open_close is one clip covering open and close, so running
            // it to the end would swing the leaf shut again.
            t = a.endTime;
            a.t = a.endTime;
            hold = true;
        } else if (!a.authoredLoop && (dur <= 0.f || t >= dur)) {
            t = dur > 0.f ? dur : 0.f;
            finished = true;
        }
        applyGroupPose(a.group, t);
        if (finished) {
            m_activeGroupAnims.erase(m_activeGroupAnims.begin() + i);
        } else {
            (void)hold;   // held entries stay in the list so their pose is re-applied each frame
            ++i;
        }
    }
}

// get_animation_delta_position/rotation: the delta stored by the last evaluated animation frame,
// NON-draining. The original divides by the number of frames since the previous evaluation;
// PetrolEngine evaluates every frame, so that count is always 1.
core::math::Vector3 GameObject::animationDeltaPosition() { return m_animationController.averagedDeltaPosition(); }

core::math::Quaternion GameObject::animationDeltaRotation() { return m_animationController.averagedDeltaRotation(); }

// Sample a neutral object track at time t (linear interp, clamped ends).
// Quaternions are nlerp'd (renormalized after the lerp — a raw lerp of two unit
// quats drifts off the unit sphere).
namespace {
    template <typename Key>
    std::array<float, 4> sampleObjectKeys(const std::vector<Key>& keys,
                                          const animation::Track& tr, float t, bool normalizeQuat) {
        auto valueOf = [](const Key& key) {
            std::array<float, 4> v{key.x, key.y, key.z, 0.f};
            if constexpr (requires { key.w; }) v[3] = key.w;
            return v;
        };
        std::array<float, 4> out{0.f, 0.f, 0.f, 0.f};
        const size_t n = keys.size();
        if (n == 0) return out;
        if (tr.loop && (t < tr.startTime || t > tr.duration)) {
            const float period = tr.duration - tr.startTime;
            if (period > 1e-5f) {
                float phase = std::fmod(t - tr.startTime, period);
                if (phase < 0.f) phase += period;
                t = keys.front().time + phase;
            } else t = keys.front().time;
        }
        if (t <= keys.front().time) return valueOf(keys.front());
        if (t >= keys.back().time) return valueOf(keys.back());
        size_t hi = 1;
        while (hi < n && keys[hi].time < t) ++hi;
        const float t0 = keys[hi - 1].time, t1 = keys[hi].time;
        const float f = t1 > t0 ? (t - t0) / (t1 - t0) : 0.f;
        const auto a = valueOf(keys[hi - 1]);
        const auto b = valueOf(keys[hi]);
        for (int k = 0; k < 4; ++k)
            out[k] = a[k] + (b[k] - a[k]) * f;
        if (normalizeQuat) {
            const float len = std::sqrt(out[0]*out[0] + out[1]*out[1] + out[2]*out[2] + out[3]*out[3]);
            if (len > 1e-6f) { const float inv = 1.f / len; for (float &c : out) c *= inv; }
        }
        return out;
    }
}

void GameObject::applyGroupPose(uint64_t groupHash, float t) {
    const auto git = m_animGroups.find(groupHash);
    if (git == m_animGroups.end()) return;
    for (const uint64_t objHash : git->second) {
        const auto ait = m_objectAnims.find(objHash);
        if (ait == m_objectAnims.end()) continue;
        SceneNode *node = getObject(core::Idstring(objHash));
        if (!node || node == this) continue;
        const UnitObjectAnim &anim = ait->second;
        if (!anim.pos.positionKeys.empty() && anim.pos.enabled) {
            const auto v = sampleObjectKeys(anim.pos.positionKeys, anim.pos, t, false);
            node->setPosition(core::math::Vector3(v[0], v[1], v[2]));
        }
        if (!anim.rot.rotationKeys.empty() && anim.rot.enabled) {
            const auto v = sampleObjectKeys(anim.rot.rotationKeys, anim.rot, t, true);
            node->setRotation(core::math::Quaternion(v[0], v[1], v[2], v[3]));
        }
    }
}

float GameObject::playAnimGroup(uint64_t groupHash, bool loop, float speed, float startTime, float endTime) {
    const auto git = m_animGroups.find(groupHash);
    if (git == m_animGroups.end()) return 0.f;
    const float dur = animGroupLength(groupHash);
    bool authoredLoop = false;
    if (endTime < 0.f && !loop) {
        for (uint64_t hash : git->second) {
            const auto track = m_objectAnims.find(hash);
            if (track == m_objectAnims.end()) continue;
            const auto& anim = track->second;
            if ((anim.pos.enabled && anim.pos.loop) || (anim.rot.enabled && anim.rot.loop)) {
                authoredLoop = true;
                break;
            }
        }
    }
    // A stop mark past the clip is the same as no mark; clamp so the tick below can compare freely.
    if (endTime >= 0.f && endTime > dur) endTime = dur;
    // speed == 0 with a stop mark means "assume that pose", not "freeze where you are": the level
    // data uses it to place a prop in a state without any visible motion (a door spawned already
    // open sends anim_play_to(anim_open_close, 1.333, 0)). Advancing by dt*0 would have held the
    // clip at frame 0 forever — i.e. the door stayed shut.
    if (endTime >= 0.f && speed == 0.f) startTime = endTime;
    for (auto &a : m_activeGroupAnims)
        if (a.group == groupHash) {
            a.t = startTime; a.speed = speed; a.loop = loop; a.endTime = endTime;
            a.authoredLoop = authoredLoop;
            a.playing = true;
            applyGroupPose(groupHash, startTime);
            return dur;
        }
    m_activeGroupAnims.push_back({groupHash, startTime, speed, loop, endTime, authoredLoop});
    applyGroupPose(groupHash, startTime);
    return dur;
}

float GameObject::animGroupLength(uint64_t groupHash) const {
    const auto git = m_animGroups.find(groupHash);
    if (git == m_animGroups.end()) return 0.f;
    float dur = 0.f;
    for (const uint64_t objHash : git->second) {
        const auto ait = m_objectAnims.find(objHash);
        if (ait == m_objectAnims.end()) continue;
        dur = std::max(dur, std::max(ait->second.pos.duration, ait->second.rot.duration));
    }
    return dur;
}

bool GameObject::stopAnimGroup(uint64_t groupHash) {
    const auto git = m_animGroups.find(groupHash);
    if (git == m_animGroups.end()) return false;
    for (size_t i = 0; i < m_activeGroupAnims.size();)
        if (m_activeGroupAnims[i].group == groupHash) m_activeGroupAnims.erase(m_activeGroupAnims.begin() + i);
        else ++i;
    applyGroupPose(groupHash, 0.f); // back to rest (key 0)
    return true;
}

bool GameObject::setAnimGroupTime(uint64_t groupHash, float time) {
    const auto git = m_animGroups.find(groupHash);
    if (git == m_animGroups.end()) return false;
    for (auto &a : m_activeGroupAnims)
        if (a.group == groupHash) { a.t = time; applyGroupPose(groupHash, time); return true; }
    // Keep an idle seek available to a subsequent play-to operation.
    m_activeGroupAnims.push_back({.group = groupHash, .t = time, .playing = false});
    applyGroupPose(groupHash, time);
    return true;
}

OOBB GameObject::oobb() const {
    bool any = false;
    core::math::Vector3 lmin, lmax;
    // Union every mesh's local bounds into a unit-local AABB. Each mesh's 8
    // bound corners are scaled, rotated and offset by the mesh's local transform
    // (the same composition the renderer applies before the unit transform).
    for (const auto &mi : m_meshes) {
        const auto &mn = mi.boundsMin;
        const auto &mx = mi.boundsMax;
        if (mn.x > mx.x) continue; // mesh carried no geometry bounds
        for (int i = 0; i < 8; ++i) {
            core::math::Vector3 c(
                (i & 1) ? mx.x : mn.x,
                (i & 2) ? mx.y : mn.y,
                (i & 4) ? mx.z : mn.z);
            c = core::math::Vector3(c.x * mi.localScale.x, c.y * mi.localScale.y, c.z * mi.localScale.z);
            c = mi.localRot.rotate(c) + mi.localPos;
            if (!any) {
                lmin = lmax = c;
                any = true;
            } else {
                lmin = core::math::Vector3(std::min(lmin.x, c.x), std::min(lmin.y, c.y), std::min(lmin.z, c.z));
                lmax = core::math::Vector3(std::max(lmax.x, c.x), std::max(lmax.y, c.y), std::max(lmax.z, c.z));
            }
        }
    }
    if (!any)
        return OOBB{getPosition(), core::math::Vector3(0, 0, 0)};

    // Place the unit-local box into world space via the unit transform. Size is
    // taken from the local extents so it stays rotation-invariant.
    const core::math::Vector3 localCenter = (lmin + lmax) * 0.5f;
    const auto rotation = getRotation();
    const core::math::Vector3 worldCenter = getPosition() + rotation.rotate(localCenter);
    return OOBB{worldCenter, lmax - lmin, rotation};
}

void GameObject::prepareForLogicalDeletion() {
    // Teardown: unlink this unit from its parent and detach surviving linked children preserving
    // their world transforms; children are not destroyed.
    detachHierarchyForTeardown();
    detachFromParentBookkeepingOnly();
    const std::vector<GameObject*> children = m_linkedChildren;
    for (GameObject* child : children)
        if (child && child->m_linkedParent == this) child->unlinkFromParent();
    for (SceneNode* root : m_modelRoots)
        if (root) root->setParent(nullptr);

    auto& phys = physics::PhysicsWorld::instance();
    for (auto& c : m_constraints) {
        if (c.runtimeId != physics::INVALID_CONSTRAINT) {
            phys.removeConstraint(c.runtimeId);
            c.runtimeId = physics::INVALID_CONSTRAINT;
        }
    }
    m_constraints.clear();
    if (phys.ready()) {
        for (auto& b : m_physicsBodies) {
            if (b.bodyId != physics::INVALID_BODY) {
                phys.removeBody(b.bodyId);
                b.bodyId = physics::INVALID_BODY;
            }
        }
    }
    m_physicsBodies.clear();
    world::physicsMetadata().clearUnit(*this);
    unregisterBodies(this);
}

void GameObject::activate() {
    m_active = true;   // script-visible flag only; no registration side effect
}

void GameObject::deactivate() {
    m_active = false;
}

bool GameObject::bodyTargetTransform(const PhysicsBody& b, core::math::Vector3& outPos,
                               core::math::Quaternion& outRot) const {
    const SceneNode* node = b.attachNodeHash ? getObject(core::Idstring(b.attachNodeHash)) : nullptr;
    if (node && b.hasAttachOffset) {
        // body = node * attachLocal (same convention as SceneNode world = parentRot * local).
        outRot = node->getRotation() * b.attachLocalRot;
        outPos = node->getPosition() + node->getRotation().rotate(b.attachLocalPos);
        return true;
    }
    if (!node && b.hasUnitLocal) {
        outRot = getRotation() * b.unitLocalRot;
        outPos = getPosition() + getRotation().rotate(b.unitLocalPos);
        return true;
    }
    if (node) {
        outPos = node->getPosition();
        outRot = node->getRotation();
    } else {
        outPos = getPosition();
        outRot = getRotation();
    }
    return true;
}

void GameObject::syncBodyToAttachNode(PhysicsBody& b, float dt) {
    if (b.bodyId == physics::INVALID_BODY) return;
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) return;
    core::math::Vector3 targetPos;
    core::math::Quaternion targetRot;
    bodyTargetTransform(b, targetPos, targetRot);
    const physics::MotionType motion = phys.getBodyMotionType(b.bodyId);
    const bool active = phys.isBodyActive(b.bodyId);

    if (b.keyframed && active && motion == physics::MotionType::Kinematic) {
        // Keyframed path: Jolt MoveKinematic gives the kinematic body real velocity for
        // body:velocity() and preserves it when the body becomes dynamic.
        if (dt > 0.f) phys.moveBodyKinematic(b.bodyId, targetPos, targetRot, dt);
        else          phys.setBodyTransform(b.bodyId, targetPos, targetRot);
    } else {
        // Disabled dynamic body path: no active actor yet, remember current/previous reference
        // pose + frame dt for the enable-time transfer. Broaden beyond ragdoll parts.
        if (dt > 0.f && motion == physics::MotionType::Dynamic && !active)
            b.animMotion.sample(targetPos, targetRot, dt);
        phys.setBodyTransform(b.bodyId, targetPos, targetRot);
    }
    b.needsPoseSync = false;
}

void GameObject::applyBodyEnableVelocity(uint32_t bodyId, const core::math::Vector3& targetPos,
                                   const core::math::Quaternion& targetRot,
                                   bool transferVelocity) {
    PhysicsBody* b = physicsBodyById(bodyId);
    if (!b || b->bodyId == physics::INVALID_BODY) return;
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) return;
    // Re-enabling creates a fresh actor: start from zero linear + angular velocity.
    phys.setBodyLinearVelocity(b->bodyId, {0.f, 0.f, 0.f});
    phys.setBodyAngularVelocity(b->bodyId, {0.f, 0.f, 0.f});
    if (!transferVelocity || phys.getBodyMotionType(b->bodyId) != physics::MotionType::Dynamic)
        return;
    world::AnimationBodyVelocity v;
    if (!b->animMotion.computeVelocity(v)) return;
    phys.setBodyLinearVelocity(b->bodyId, v.linear);
    if (v.hasAngular) phys.setBodyAngularVelocity(b->bodyId, v.angular);
    // Refresh the cached current pose after the transfer attempt.
    b->animMotion.refreshCurrent(targetPos, targetRot);
}

bool GameObject::enableConstraint(uint64_t nameHash) {
    PhysicsConstraint* c = findConstraint(nameHash);
    if (!c || c->removed) return false;
    c->enabled = true;
    uint32_t runtimeId = c->runtimeId;
    const bool ok = world::physicsMetadata().enableConstraint(*this, nameHash, runtimeId);
    c->runtimeId = runtimeId;
    return ok;
}

void GameObject::disableConstraint(uint64_t nameHash) {
    PhysicsConstraint* c = findConstraint(nameHash);
    if (!c) return;
    c->enabled = false;
    // disable_constraint destroys the runtime physics constraint; it is re-created lazily on the
    // next enable. Drop ours too so a later enable builds fresh world-space frames from the
    // bodies' current pose.
    if (c->runtimeId != physics::INVALID_CONSTRAINT) {
        physics::PhysicsWorld::instance().removeConstraint(c->runtimeId);
        c->runtimeId = physics::INVALID_CONSTRAINT;
    }
}

void GameObject::removeConstraint(uint64_t nameHash) {
    const auto it = std::ranges::find_if(m_constraints, [nameHash](const PhysicsConstraint& c) {
        return c.nameHash == nameHash;
    });
    if (it == m_constraints.end()) return;
    if (it->runtimeId != physics::INVALID_CONSTRAINT)
        physics::PhysicsWorld::instance().removeConstraint(it->runtimeId);
    world::physicsMetadata().forgetConstraint(*this, nameHash);
    // remove_constraint erases the definition from the unit's list; a later enable/has/list query
    // no longer sees it.
    m_constraints.erase(it);
}

void GameObject::detachHierarchyForTeardown() {
    if (m_hierarchyParent) {
        auto& siblings = m_hierarchyParent->m_hierarchyChildren;
        siblings.erase(std::remove(siblings.begin(), siblings.end(), this), siblings.end());
        m_hierarchyParent = nullptr;
    }
    for (GameObject* child : m_hierarchyChildren) {
        if (!child || child->m_hierarchyParent != this) continue;
        // Keep the child's current world pose; it simply stops following this object.
        child->m_hierarchyLocalPosition = child->getPosition();
        child->m_hierarchyLocalRotation = child->getRotation();
        child->m_hierarchyParent = nullptr;
    }
    m_hierarchyChildren.clear();
}

bool GameObject::setHierarchyParent(GameObject* parent) {
    if (parent == this) return false;
    if (parent && parent->isDead()) return false;
    if (parent == m_hierarchyParent) return true;
    // Reject cycles: the requested parent cannot be a descendant of this object.
    for (GameObject* cursor = parent; cursor; cursor = cursor->m_hierarchyParent) {
        if (cursor == this) return false;
    }
    const core::math::Vector3 worldPos = getPosition();
    const core::math::Quaternion worldRot = getRotation();
    if (m_hierarchyParent) {
        auto& siblings = m_hierarchyParent->m_hierarchyChildren;
        siblings.erase(std::remove(siblings.begin(), siblings.end(), this), siblings.end());
    }
    m_hierarchyParent = parent;
    if (parent) {
        parent->m_hierarchyChildren.push_back(this);
        const core::math::Vector3 parentPos = parent->getPosition();
        const core::math::Quaternion parentRot = parent->getRotation();
        const core::math::Quaternion invParentRot = parentRot.inverse();
        m_hierarchyLocalPosition = invParentRot.rotate(worldPos - parentPos);
        m_hierarchyLocalRotation = (invParentRot * worldRot).normalized();
    } else {
        m_hierarchyLocalPosition = worldPos;
        m_hierarchyLocalRotation = worldRot;
    }
    return true;
}

void GameObject::syncKinematicBodiesFromTransform(float dt) {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) return;
    for (auto& body : m_physicsBodies) {
        if (body.bodyId == physics::INVALID_BODY) continue;
        if (phys.getBodyMotionType(body.bodyId) != physics::MotionType::Kinematic) continue;
        core::math::Vector3 targetPos;
        core::math::Quaternion targetRot;
        bodyTargetTransform(body, targetPos, targetRot);
        if (std::isfinite(dt) && dt > 0.f) {
            phys.moveKinematic(body.bodyId, targetPos, targetRot, dt);
            phys.setBodyTransform(body.bodyId, targetPos, targetRot);
            phys.setBodyLinearVelocity(body.bodyId, {0.f, 0.f, 0.f});
            phys.setBodyAngularVelocity(body.bodyId, {0.f, 0.f, 0.f});
        } else {
            phys.setBodyTransform(body.bodyId, targetPos, targetRot);
        }
    }
}

void GameObject::propagateHierarchy(float dt) {
    if (m_hierarchyChildren.empty()) return;
    // Copy in case a callback/body sync mutates the hierarchy.
    const std::vector<GameObject*> children = m_hierarchyChildren;
    const core::math::Vector3 parentPos = getPosition();
    const core::math::Quaternion parentRot = getRotation();
    for (GameObject* child : children) {
        if (!child || child->isDead() || child->m_hierarchyParent != this) continue;
        const core::math::Vector3 worldPos =
            parentPos + parentRot.rotate(child->m_hierarchyLocalPosition);
        const core::math::Quaternion worldRot =
            (parentRot * child->m_hierarchyLocalRotation).normalized();
        child->SceneNode::setPosition(worldPos);
        child->SceneNode::setRotation(worldRot);
        child->syncKinematicBodiesFromTransform(dt);
        child->propagateHierarchy(dt);
    }
}

void GameObject::setWorldPosition(const core::math::Vector3& pos, float dt) {
    if (m_hierarchyParent && !m_hierarchyParent->isDead()) {
        const core::math::Vector3 parentPos = m_hierarchyParent->getPosition();
        const core::math::Quaternion parentRot = m_hierarchyParent->getRotation();
        m_hierarchyLocalPosition = parentRot.inverse().rotate(pos - parentPos);
    } else {
        m_hierarchyLocalPosition = pos;
    }
    SceneNode::setPosition(pos);
    syncKinematicBodiesFromTransform(dt);
    propagateHierarchy(dt);
}

void GameObject::setWorldRotation(const core::math::Quaternion& rot, float dt) {
    if (m_hierarchyParent && !m_hierarchyParent->isDead()) {
        const core::math::Quaternion parentRot = m_hierarchyParent->getRotation();
        m_hierarchyLocalRotation = (parentRot.inverse() * rot).normalized();
    } else {
        m_hierarchyLocalRotation = rot;
    }
    SceneNode::setRotation(rot);
    syncKinematicBodiesFromTransform(dt);
    propagateHierarchy(dt);
}

void GameObject::setHierarchyLocalPosition(const core::math::Vector3& localPos) {
    if (!m_hierarchyParent || m_hierarchyParent->isDead()) {
        setWorldPosition(localPos);
        return;
    }
    m_hierarchyLocalPosition = localPos;
    const core::math::Vector3 parentPos = m_hierarchyParent->getPosition();
    const core::math::Quaternion parentRot = m_hierarchyParent->getRotation();
    const core::math::Vector3 worldPos = parentPos + parentRot.rotate(localPos);
    SceneNode::setPosition(worldPos);
    syncKinematicBodiesFromTransform(0.f);
    propagateHierarchy(0.f);
}

void GameObject::setHierarchyLocalRotation(const core::math::Quaternion& localRot) {
    if (!m_hierarchyParent || m_hierarchyParent->isDead()) {
        setWorldRotation(localRot);
        return;
    }
    m_hierarchyLocalRotation = localRot.normalized();
    const core::math::Quaternion parentRot = m_hierarchyParent->getRotation();
    const core::math::Quaternion worldRot = (parentRot * m_hierarchyLocalRotation).normalized();
    SceneNode::setRotation(worldRot);
    syncKinematicBodiesFromTransform(0.f);
    propagateHierarchy(0.f);
}

void GameObject::moveKinematicTransform(const core::math::Vector3& pos,
                                        const core::math::Quaternion& rot, float dt) {
    if (m_hierarchyParent && !m_hierarchyParent->isDead()) {
        const core::math::Vector3 parentPos = m_hierarchyParent->getPosition();
        const core::math::Quaternion parentRot = m_hierarchyParent->getRotation();
        m_hierarchyLocalPosition = parentRot.inverse().rotate(pos - parentPos);
        m_hierarchyLocalRotation = (parentRot.inverse() * rot).normalized();
    } else {
        m_hierarchyLocalPosition = pos;
        m_hierarchyLocalRotation = rot;
    }
    SceneNode::setPosition(pos);
    SceneNode::setRotation(rot);
    syncKinematicBodiesFromTransform(dt);
    propagateHierarchy(dt);
}

GameObject::~GameObject() {
    world::gameObjectLifecycle().notify(this, world::GameObjectLifecycleEvent::Destruction);
    world::objectMembership().notifyUnitDestroyed(this);
    world::physicsMetadata().clearUnit(*this);
    s_liveUnits.erase(this); // mark dead before teardown so any concurrent isLive() sees it gone
    unregisterBodies(this);  // a later raycast must not resolve our body ids to freed memory
    // The destructor path only drops parent bookkeeping (no transform preservation for the dying
    // unit); surviving linked children are fully world-preservingly unlinked.
    detachHierarchyForTeardown();
    detachFromParentBookkeepingOnly();
    const std::vector<GameObject*> children = m_linkedChildren;
    for (GameObject* c : children)
        if (c && c->m_linkedParent == this) c->unlinkFromParent();
    for (SceneNode* r : m_modelRoots)
        if (r && r->getParent() && r->getParent() != this) r->setParent(nullptr);
}

bool GameObject::hasExternallyParentedRoots() const {
    for (SceneNode* r : m_modelRoots)
        if (r && r->getParent() && r->getParent() != this) return true;
    return false;
}

namespace {
    SceneNode* linkedParentObject(const GameObject& unit) {
        if (const_cast<GameObject&>(unit).linkTarget()) return const_cast<GameObject&>(unit).linkTarget();
        for (SceneNode* r : unit.modelRoots())
            if (r && r->getParent() && r->getParent() != &unit) return r->getParent();
        return nullptr;
    }
}

core::math::Vector3 GameObject::localPosition() const {
    if (linkTransformActive() && hasExternallyParentedRoots()) {
        SceneNode* orient = const_cast<GameObject*>(this)->orientationObject();
        SceneNode* parent = linkedParentObject(*this);
        if (orient && orient != this && parent) {
            const world::WorldPose ow = world::captureWorldPose(*orient);
            const world::WorldPose pw = world::captureWorldPose(*parent);
            return pw.rotation.inverse().rotate(ow.position - pw.position);
        }
    }
    return getLocalPosition();
}

core::math::Quaternion GameObject::localRotation() const {
    if (linkTransformActive() && hasExternallyParentedRoots()) {
        SceneNode* orient = const_cast<GameObject*>(this)->orientationObject();
        SceneNode* parent = linkedParentObject(*this);
        if (orient && orient != this && parent) {
            const world::WorldPose ow = world::captureWorldPose(*orient);
            const world::WorldPose pw = world::captureWorldPose(*parent);
            return (pw.rotation.inverse() * ow.rotation).normalized();
        }
    }
    return getLocalRotation();
}

void GameObject::setLocalPosition(const core::math::Vector3& localPos) {
    if (!linkTransformActive() || !hasExternallyParentedRoots()) {
        SceneNode::setPosition(localPos);
        return;
    }
    SceneNode* orient = orientationObject();
    SceneNode* parent = linkedParentObject(*this);
    if (!orient || orient == this || !parent) {
        SceneNode::setPosition(localPos);
        return;
    }
    const world::WorldPose cur = world::captureWorldPose(*orient);
    const world::WorldPose pw = world::captureWorldPose(*parent);
    const world::WorldPose desired{pw.position + pw.rotation.rotate(localPos), cur.rotation};

    // Apply the rigid delta orientationWorld -> desired to every owned model root. Roots
    // parented to the link target keep their parent; roots still under the artificial GameObject root
    // are rebased in that root's frame.
    const core::math::Quaternion deltaRot = desired.rotation * cur.rotation.inverse();
    const core::math::Vector3 deltaPos = desired.position - deltaRot.rotate(cur.position);
    const core::math::Quaternion invRootRot = getRotation().inverse();
    for (SceneNode* root : m_modelRoots) {
        if (!root) continue;
        const world::WorldPose oldW = world::captureWorldPose(*root);
        const world::WorldPose newW{deltaPos + deltaRot.rotate(oldW.position),
                                    (deltaRot * oldW.rotation).normalized()};
        SceneNode* rp = root->getParent();
        if (!rp || rp == this) {
            root->setPosition(invRootRot.rotate(newW.position - getPosition()));
            root->setRotation((invRootRot * newW.rotation).normalized());
        } else {
            world::setObjectWorldPosition(*root, newW.position);
            world::setObjectWorldRotation(*root, newW.rotation);
        }
    }
}

void GameObject::setLocalRotation(const core::math::Quaternion& localRot) {
    const core::math::Quaternion q = localRot.normalized();
    if (!linkTransformActive() || !hasExternallyParentedRoots()) {
        SceneNode::setRotation(q);
        return;
    }
    SceneNode* orient = orientationObject();
    SceneNode* parent = linkedParentObject(*this);
    if (!orient || orient == this || !parent) {
        SceneNode::setRotation(q);
        return;
    }
    const world::WorldPose cur = world::captureWorldPose(*orient);
    const world::WorldPose pw = world::captureWorldPose(*parent);
    const world::WorldPose desired{cur.position, (pw.rotation * q).normalized()};

    const core::math::Quaternion deltaRot = desired.rotation * cur.rotation.inverse();
    const core::math::Vector3 deltaPos = desired.position - deltaRot.rotate(cur.position);
    const core::math::Quaternion invRootRot = getRotation().inverse();
    for (SceneNode* root : m_modelRoots) {
        if (!root) continue;
        const world::WorldPose oldW = world::captureWorldPose(*root);
        const world::WorldPose newW{deltaPos + deltaRot.rotate(oldW.position),
                                    (deltaRot * oldW.rotation).normalized()};
        SceneNode* rp = root->getParent();
        if (!rp || rp == this) {
            root->setPosition(invRootRot.rotate(newW.position - getPosition()));
            root->setRotation((invRootRot * newW.rotation).normalized());
        } else {
            world::setObjectWorldPosition(*root, newW.position);
            world::setObjectWorldRotation(*root, newW.rotation);
        }
    }
}

void GameObject::detachFromParentBookkeepingOnly() {
    if (!m_linkedParent) return;
    auto& sib = m_linkedParent->m_linkedChildren;
    sib.erase(std::remove(sib.begin(), sib.end(), this), sib.end());
    m_linkedParent = nullptr;
    m_linkTarget = nullptr;
    m_linkTransformActive = false;
}

void GameObject::reanchorUnitLocalOffsets() {
    auto& phys = physics::PhysicsWorld::instance();
    if (!phys.ready()) return;
    for (auto& b : m_physicsBodies) {
        if (!b.hasUnitLocal || b.bodyId == physics::INVALID_BODY || !b.attachNodeHash) continue;
        core::math::Vector3 targetPos;
        core::math::Quaternion targetRot;
        if (bodyTargetTransform(b, targetPos, targetRot))
            setBodyUnitLocal(b.bodyId, targetPos, targetRot);
    }
}

bool GameObject::linkTo(GameObject* parent, SceneNode* parentObject, SceneNode* childLocator) {
    if (!parent || parent == this) return false;
    // Cycle check: linking under a descendant would create a parent cycle.
    for (GameObject* p = parent; p;) {
        if (p == this) return false;
        GameObject* next = p->m_linkedParent;
        if (!next || next == p) break;
        p = next;
    }
    if (childLocator && childLocator == this) return false;
    if (parentObject && parentObject == this) return false;

    const bool samePair = sameLinkPair(parent, parentObject);
    // Case 2 repeated same pair: early-return to preserve a caller-edited offset. Case 3
    // repeated same pair skips the clean-up but still re-solves the branch below.
    if (samePair && parentObject && !childLocator && m_linkTransformActive) return true;

    const bool oldTransformLink = m_linkedParent && m_linkTransformActive;
    // Full world-preserving clean-up only when the old link differs.
    if (m_linkedParent && !samePair) {
        unlinkFromParent();
    } else if (oldTransformLink && samePair && parentObject && !childLocator) {
        return true;
    } else if (oldTransformLink && samePair && parentObject == nullptr) {
        // Re-linking an existing transform link as plain unit-parent relation: detach roots first.
        unlinkFromParent();
    }

    // GameObject parent/children bookkeeping records the parent and child list; callers that wrap this
    // in a child-only link get no transform changes.
    if (m_linkedParent != parent) {
        if (m_linkedParent) detachFromParentBookkeepingOnly();
        m_linkedParent = parent;
        parent->m_linkedChildren.push_back(this);
    }

    if (!parentObject) {
        m_linkTarget = nullptr;
        m_linkTransformActive = false;
        return true;
    }

    if (!childLocator) {
        // Case 2: reparent EVERY top-level model root under the parent bone preserving world pose.
        // An already-correct pair returned above, preserving edited offsets.
        for (SceneNode* root : m_modelRoots) {
            if (!root) continue;
            if (root == parentObject || root->getParent() == parentObject) continue;
            world::reparentPreservingWorld(*root, parentObject);
        }
        m_linkTarget = parentObject;
        m_linkTransformActive = true;
        m_geometryDetachedFromRoot = true;
        return true;
    }

    // Case 3: find the top-level branch root containing the locator through the owned root list
    // (works even after a previous reparent), and align only that branch onto target.
    SceneNode* branchRoot = world::findBranchRoot(childLocator, m_modelRoots);
    if (!branchRoot) {
        // Fallback: topmost node under the owning unit if the root list missed it.
        SceneNode* n = childLocator;
        while (n && n->getParent() && n->getParent() != this) n = n->getParent();
        if (n && n->getParent() == this) branchRoot = n;
    }
    if (!branchRoot) return false;
    world::AttachmentTransform rel;
    if (!world::branchRelativeTransform(*branchRoot, *childLocator, rel)) return false;
    const world::AttachmentTransform local = world::inverseAttachment(rel);
    if (branchRoot != parentObject) {
        branchRoot->setParent(parentObject);
        branchRoot->setPosition(local.position);
        branchRoot->setRotation(local.rotation.normalized());
    }
    m_linkTarget = parentObject;
    m_linkTransformActive = true;
    m_geometryDetachedFromRoot = true;
    return true;
}

void GameObject::unlinkFromParent() {
    if (!m_linkedParent) return;
    // Preserve the live world pose of EVERY top-level model root; the GameObject's public pose
    // (orientation object world) becomes the root's cached pose. For a view/tick
    // root this means setting the root to the orientation world and re-parenting all model roots
    // under it with locals recomputed to keep their world transforms.
    const world::WorldPose newRootPose =
        (orientationObject() && orientationObject() != this)
            ? world::captureWorldPose(*orientationObject())
            : world::captureWorldPose(*this);

    struct SavedRoot {
        SceneNode* node = nullptr;
        world::WorldPose world;
        bool hadParent = false;
    };
    std::vector<SavedRoot> saved;
    saved.reserve(m_modelRoots.size());
    for (SceneNode* root : m_modelRoots) {
        if (!root) continue;
        saved.push_back({root, world::captureWorldPose(*root), root->getParent() != nullptr});
    }

    // Remove this unit from the parent's child vector and clear link fields. Parent pointer for
    // any externally reparented main SceneNode root is handled through the saved roots below.
    detachFromParentBookkeepingOnly();

    // Rebase the artificial GameObject root to the public/orientation world pose.
    SceneNode::setPosition(newRootPose.position);
    SceneNode::setRotation(newRootPose.rotation);

    // Restore every model root under the GameObject root preserving its saved world pose. Roots that
    // had no parent stay rootless, matching the original's skip of parentless roots.
    const core::math::Quaternion invRoot = newRootPose.rotation.inverse();
    for (const SavedRoot& s : saved) {
        if (!s.hadParent || !s.node) continue;
        s.node->setParent(this);
        s.node->setRotation((invRoot * s.world.rotation).normalized());
        s.node->setPosition(invRoot.rotate(s.world.position - newRootPose.position));
    }
    // Root moved relative its spawn frame: re-anchor body unit-local poses from attach nodes so
    // dynamic body -> unit readback does not jump the dropped weapon/held item.
    reanchorUnitLocalOffsets();
    m_geometryDetachedFromRoot = true;
}

int32_t GameObject::next_id = 0;
