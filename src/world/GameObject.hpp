#ifndef PETROLENGINE_GAMEOBJECT_HPP
#define PETROLENGINE_GAMEOBJECT_HPP
#include "SceneNode.hpp"
#include "Light.hpp"
#include "render/AnimationStateMachine.hpp"
#include "core/Idstring.hpp"
#include "core/MaterialParam.hpp"
#include "core/Package/ResourceIdentity.hpp"
#include "render/Mesh.hpp"
#include "render/Model/ModelAsset.hpp"
#include "render/Skeleton.hpp"
#include "render/Animation.hpp"
#include "world/Animation/AnimationController.hpp"
#include "world/Animation/AnimationLod.hpp"
#include "world/AnimationDriving.hpp"
#include "world/AnimationMotion.hpp"
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

struct MeshInstance {
    render::Mesh mesh;
    core::math::Vector3 localPos;
    core::math::Quaternion localRot;
    core::math::Vector3 localScale{1.f, 1.f, 1.f};
    // Axis-aligned bounds of this mesh's geometry in its own (pre-transform)
    // space. Unioned across all meshes by GameObject::oobb() to size the unit; kept
    // per-mesh because skinned meshes don't attach to an SceneNode node.
    core::math::Vector3 boundsMin;
    core::math::Vector3 boundsMax;
    // Per-render-atom resolved material data. Materials resolve per render atom,
    // not per section — each atom can carry a different materialId → different
    // template/PSO/textures. A section with N atoms has N entries here;
    // atomMaterials.empty() means the whole mesh is unlit.
    struct AtomMaterial {
        uint64_t templateHash = 0;
        std::string shader;
        std::vector<std::string> flags;
        std::vector<core::MaterialParamValue> params;
        std::vector<std::pair<std::string, std::string>> textures;
        float intensity = 1.0f;
        float alphaRef = 0.5f;
        bool colorPass = true;
        uint64_t materialNameHash = 0;
        // Resolved texture identities (parallel slot set, keyed by slot name). The
        // original `textures` path strings stay untouched for compatibility; the
        // renderer uses these identities for GPU cache keys and material-instance keys.
        std::vector<std::pair<std::string, core::package::ResourceIdentity>> textureSources;
        // Parent mount context for resolving relative texture paths at draw/load time.
        core::package::ResourceResolveContext dependencyContext;
    };
    std::vector<AtomMaterial> atomMaterials;

    // Graphics/LOD metadata from the object asset's graphics block. Only set when
    // the section's node appears in that block (inGraphics). The renderer uses it
    // to pick one LOD per lod group by camera distance. shadow_caster is an
    // additional pass capability, not a declaration that the mesh is shadow-only.
    bool inGraphics = false;          // node listed in a <graphic_group>
    bool shadowCaster = false;        // shadow_caster="true": also submit to the shadow pass
    int  lodGroup = -1;               // index of owning <lod_object>; -1 = standalone
    int  lodIndex = 0;                // <object lod="N">, 0 = highest detail
    float lodMaxDistance = 3.4e38f;   // <object max_distance>; absent = farthest fallback
    // The SceneNode node this mesh is attached to (owned by the object's child tree).
    // Scripted visual-state sequences toggle node visibility; the renderer gates the
    // mesh on node->isVisible() so only the selected variant draws.
    SceneNode* node = nullptr;

    // Skinning data from the SkinBones section (see render/Skeleton.hpp). A vertex's
    // BlendIndices stay local to each RenderAtom. At submission, boneMappings[atom] builds that
    // atom's compact palette from these parallel arrays [0, bone count).
    //  - inverseBindPoses[b]: model-space inverse bind matrix for bone b.
    //  - boneNodes[b]: the bone's SceneNode node in the unit's child tree, resolved
    //    from SkinBones boneObjectIds at build time. nullptr if the node was missing.
    //  - globalSkinTransform: post transform (usually identity).
    //  - boneMappings: per-RenderAtom blend-index remap (dsl::Bones base). A vertex's local
    //    BlendIndices[k] indexes the compact palette entry copied from the mapped global bone.
    //  - skinBlend: blend factor [0..1] between bind pose (0) and animated pose (1).
    std::vector<render::Matrix4x4> inverseBindPoses;
    std::vector<SceneNode*> boneNodes;
    SceneNode* rootBoneNode = nullptr;
    // rootBoneNode's unit-local transform captured at spawn, BEFORE any animation has moved it.
    // globalSkinTransform is baked bind-pose-relative in the model file; pairing it with the root
    // bone's LIVE (animated) transform instead of this bind snapshot is what let attachment
    // rotation drift away from correct once the root (a real animated bone, e.g. Hips) moved off
    // bind pose during actual gameplay animation. See Scene::update's linked-attachment pass.
    render::Matrix4x4 rootBoneBindLocal = render::Matrix4x4::identity();
    render::Matrix4x4 globalSkinTransform = render::Matrix4x4::identity();
    std::vector<std::vector<uint32_t>> boneMappings;
    std::vector<render::model::RenderAtom> renderAtoms;
    float skinBlend = 1.0f;
};

// A graphics object remains visible in the colour pass when it casts shadows.
// Shadow-only proxy atoms are excluded separately by the material category
// `shadow_caster_only`; substituting a colour fallback for them is wrong.
inline bool isColorPassGraphicsMesh(bool inGraphics, bool /*shadowCaster*/) {
    return inGraphics;
}

namespace world {
    // Neutral capability keys stored on scene objects. Game modules map their
    // asset-specific declarations onto these capabilities; core subsystems query them.
    enum class ObjectCapability : uint32_t {
        CharacterBody = 0,
    };
}

// Runtime-defined component/capability state carried by a scene object.
// Core stores opaque capability flags and per-component enable bits; the active
// game module owns the mapping to its component/extension declarations.
class ComponentState {
public:
    void setCapability(world::ObjectCapability capability, bool enabled) {
        const uint64_t bit = 1ull << static_cast<uint32_t>(capability);
        if (enabled) m_capabilities |= bit;
        else m_capabilities &= ~bit;
    }
    [[nodiscard]] bool hasCapability(world::ObjectCapability capability) const {
        return (m_capabilities & (1ull << static_cast<uint32_t>(capability))) != 0;
    }

    void setComponentCount(size_t count) { m_componentEnabled.assign(count, true); }
    [[nodiscard]] size_t componentCount() const { return m_componentEnabled.size(); }
    [[nodiscard]] bool componentEnabled(size_t index) const {
        return index < m_componentEnabled.size() ? m_componentEnabled[index] : true;
    }
    void setComponentEnabled(size_t index, bool enabled) {
        if (index < m_componentEnabled.size()) m_componentEnabled[index] = enabled;
    }

private:
    uint64_t m_capabilities = 0;
    std::vector<bool> m_componentEnabled;
};

class GameObject : public SceneNode, public std::enable_shared_from_this<GameObject> {
    int32_t m_id;
    std::vector<MeshInstance> m_meshes;
    mutable float m_cullRadius = -1.f; // lazily computed bounding-sphere radius (see cullRadius())
    ComponentState m_componentState;
    // Per-unit-type dependencies/network metadata is parsed by the runtime module's metadata
    // registry, not stored on GameObject.
    bool m_controllerActive = false; // an external physics controller currently drives this object
    std::vector<render::Bone> m_skeletonBones;
    // Physics bodies declared by this object's asset. bodyId is the physics::BodyId (uint32)
    // of the created Jolt body; attachNodeHash is the node/bone the body follows (keyframed).
    struct PhysicsBody {
        uint64_t nameHash = 0;
        std::string name;
        uint32_t bodyId = 0xFFFFFFFFu;
        uint64_t attachNodeHash = 0;
        bool keyframed = true;
        // Format-specific body metadata (collision class, ray-type sets, mover flag,
        // collision-script state, wind/water, ...) lives in the active runtime's
        // PhysicsMetadata provider, not on core GameObject.
        // Where this shape sits RELATIVE to its attach node, captured once at build time.
        // The runtime simulates the body at the reference object's world and keeps the shape
        // offset inside the body (shapeWorld x inverse(refWorld)).
        // Here the body IS the shape, so the offset is stored and re-composed every frame:
        // snapping a following body straight onto the node's transform instead discards the
        // offset and rotates a door's collision box out of line with its leaf.
        bool hasAttachOffset = false;
        core::math::Vector3 attachLocalPos;
        core::math::Quaternion attachLocalRot;
        // The same shape pose, but relative to the UNIT ROOT rather than to an attach node.
        // This is what the body->unit readback needs: the attach offset above is measured against
        // a node that is usually NOT the root, so reusing it there teleports the unit by the node's
        // offset. A simulated body also never records an attach offset at all (only keyframed ones
        // do), which made the readback place the unit at its first SHAPE's origin.
        bool hasUnitLocal = false;
        core::math::Vector3 unitLocalPos;
        core::math::Quaternion unitLocalRot;
        // Set when a body is switched to Dynamic/enabled at runtime so the next physics pre-sync
        // places it on the current animated bone frame before the first simulation step (and before
        // any joint is built from that frame). Without it a ragdoll's first step starts from the
        // previous frame's pose and snaps the visible corpse back one frame.
        bool needsPoseSync = false;
        // Body-level authored/toggled enable state (`<body enabled=...>` / Body:set_enabled).
        // Object-level enable gating is `unitEnabled && bodyEnabled` so a disabled
        // weapon/debris or ragdoll part is not revived by enabling the whole object.
        bool enabled = true;
        // Animation-following motion history. While a body rides an animated bone (keyframed or a
        // disabled ragdoll part), syncBodyToAttachNode records the bone/body world pose each frame
        // and the velocity implied by it. At the transition to dynamic/enabled that motion is
        // seeded into the body so the first ragdoll step carries the character's momentum; a body
        // that never followed animation (freshly spawned dynamic prop) has no previous sample and
        // is never seeded. Field units: cm/s and rad/s (see AnimationMotion.hpp).
        world::AnimationMotionTracker animMotion;
    };
    std::vector<PhysicsBody> m_physicsBodies;

public:
    // Joints declared in the object asset's constraints block. Core keeps only the neutral
    // runtime record (name hash, physics handle, enabled/removed state); the format-side
    // joint definition (type, body refs, pivot/axis refs, limits, spring/damping/freedom/
    // projection) lives in the active runtime's PhysicsMetadata provider and is queried
    // when the constraint is enabled.
    struct PhysicsConstraint {
        uint64_t nameHash = 0;
        uint32_t runtimeId = 0xFFFFFFFFu;
        bool enabled = false;
        bool removed = false;
    };
private:
    std::vector<PhysicsConstraint> m_constraints;

    bool m_hasGraphics = false;
    // Hash of the last material override set applied to this object's mesh atoms.
    uint64_t m_lastMaterialOverride = 0;
    // GameObject-to-object linkage: a parent object keeps a children vector and each
    // child a back-pointer to its parent. An attachment spawned for an actor is linked
    // under it so a tree-enable traversal can hide the actor together with its
    // attachments by walking children(). Non-owning: UnitManager owns every object.
    GameObject* m_linkedParent = nullptr;
    std::vector<GameObject*> m_linkedChildren;
    // Neutral scene-hierarchy parent (GameObject.Parent / Transform.LocalPosition).
    // Separate from the script link/to-bone relationship above: a hierarchy child keeps
    // its transform relative to the parent and follows parent SetPosition/SetRotation/
    // MoveKinematic (including kinematic physics body updates). Non-owning.
    GameObject* m_hierarchyParent = nullptr;
    std::vector<GameObject*> m_hierarchyChildren;
    core::math::Vector3 m_hierarchyLocalPosition;
    core::math::Quaternion m_hierarchyLocalRotation = core::math::Quaternion::identity();
    bool m_externalTeleport = false;
    void propagateHierarchy(float dt);
    void syncKinematicBodiesFromTransform(float dt);
    void detachHierarchyForTeardown();
    // Link state: target parent object/bone, whether the link transform is active (cases 2/3),
    // and the top-level model root list (owned SceneNode roots attached to this GameObject).
    SceneNode* m_linkTarget = nullptr;
    bool m_linkTransformActive = false;
    std::vector<SceneNode*> m_modelRoots;
    // Set after roots are reparented under an external bone or rebased relative to the GameObject root
    // (link/unlink): render culling must then use mesh-node world bounds, not the stale root.
    bool m_geometryDetachedFromRoot = false;

    bool sameLinkPair(GameObject* parent, SceneNode* parentObject) const {
        return m_linkedParent == parent && m_linkTarget == parentObject;
    }
    void detachFromParentBookkeepingOnly();
    void reanchorUnitLocalOffsets();
    // Asset-provided orientation/pivot node hash. Public position/rotation setters and linking
    // operate on this node, not the object root. 0 = unset (falls back to the root).
    uint64_t m_orientationObjectHash = 0;

    // Skeletal animation: a per-object state machine (redirect/pose resolution + weighted blender),
    // driven from the script layer (play_redirect / anim_play / anim_state_machine:set_parameter).
    // updateAnimation() advances it and writes the blended local pose onto the matching bone
    // SceneNode nodes; the renderer's skinning palette then reads their composed world transforms.
    world::animation::AnimationController m_animationController;
    world::animation::AnimationLod m_animationLod;   // default {0, 3, 500, 500, 10000}
    uint64_t m_animationDefHash = 0;

    // GameObject-local animation GROUPS (the asset's animations mechanism — weapon bolt/recoil,
    // doors, vehicle parts, blinking lights). Animation playback resolves a name through
    // THESE first (per-object), then any global subset map.
public:
    struct UnitObjectAnim {                       // one named SceneNode node's embedded tracks
        animation::Track pos, rot;                // empty key channel = absent
    };
private:
    std::unordered_map<uint64_t, std::vector<uint64_t>> m_animGroups; // group name hash -> object name hashes
    std::vector<uint64_t> m_animGroupOrder;                            // group hashes, declaration order
    std::unordered_map<uint64_t, std::vector<uint64_t>> m_graphicGroups; // <graphic_group> name -> members
    // Groups currently switched on, so activating one knows which others to turn off. A group
    // declared enabled by the asset starts here.
    std::unordered_set<uint64_t> m_activeGraphicGroups;
    // Group visibility, and the member->groups reverse index the draw-time gate needs.
    std::unordered_map<uint64_t, bool> m_graphicGroupVisible;
    std::unordered_map<uint64_t, std::vector<uint64_t>> m_nodeGroups;
    std::unordered_map<uint64_t, UnitObjectAnim> m_objectAnims;       // object name hash -> tracks
    // endTime is the per-object stop mark: a play-to operation's `length` is kept alongside a
    // play-once mode, so the clip stops there and holds the pose. Without it a
    // door's single open/close clip ran to its end — swinging open and shut again — so a door
    // the level wants standing open ended up closed. < 0 means "no mark, run to the clip's end".
    struct ActiveGroupAnim {
        uint64_t group = 0; float t = 0.f; float speed = 1.f; bool loop = false;
        float endTime = -1.f;
        bool authoredLoop = false; // preserve unbounded group time for curve-local loops
    };
    std::vector<ActiveGroupAnim> m_activeGroupAnims;
    // Write the group's sampled pose at time t onto its SceneNode nodes (see updateAnimation).
    void applyGroupPose(uint64_t groupHash, float t);

    // GameObject state flags.
    // Initializes this flag enabled. Interaction logic refreshes a moving object's interaction
    // position from it; leaving it false pins a followed object's prompt at the place
    // where following began because the script layer does not explicitly mark walk actions as moving.
    bool m_moving = true;      // set_moving flag
    bool m_active = true;      // activate/deactivate
    std::string m_typeName;    // unit type name ("unit" for generic; "player", etc.)
    std::string m_modelPath;   // source asset resource path (diagnostics: name an object behind a hash)

    bool m_animationsEnabled = true;
    bool m_renderPermanentlyDisabled = false;
    core::math::Vector3 m_unitScale{1.f, 1.f, 1.f};
    // A freshly spawned object is script-driven until an animation-driving action switches it
    // to Animation mode for the length of the action.
    world::DrivingMode m_driving = world::DrivingMode::Script;

    bool m_dead = false;            // set by markDead() on deletion; see isLive.
    std::vector<world::Light*> m_lights; // non-owning, see addLight/lights().

public:
    explicit GameObject(
        const core::math::Quaternion &rotation,
        const core::math::Vector3 &position,
        const core::Idstring &name
    );

    // Detach from any link relationships so a deleted unit (UnitManager frees the
    // owning shared_ptr) never leaves a dangling pointer in a parent's children
    // list or a child's parent back-pointer.
    ~GameObject();

    void addMesh(render::Mesh &&mesh, const core::math::Vector3 &localPos, const core::math::Quaternion &localRot,
                 const core::math::Vector3 &localScale = {1.f, 1.f, 1.f},
                 std::vector<MeshInstance::AtomMaterial> atomMaterials = {},
                 const core::math::Vector3 &boundsMin = {0.f, 0.f, 0.f},
                 const core::math::Vector3 &boundsMax = {0.f, 0.f, 0.f});
    std::vector<MeshInstance> &getMeshes();

    // Radius of a bounding sphere centered at the unit origin that encloses all mesh geometry
    // (rotation-invariant), for frustum culling. Computed once on first use and cached; addMesh
    // invalidates it. 0 means no geometry (logical/dummy unit — never culled).
    [[nodiscard]] float cullRadius() const;

    // Oriented bounding box of the whole unit in world space (union of every
    // mesh's bounds placed by its local transform, then by the unit transform).
    [[nodiscard]] OOBB oobb() const override;

    // Local-space bounds of the mesh attached to `node`, false when that node carries no geometry.
    // A world-space gui panel is sized from these: the workspace's pixel grid spans the gui
    // object's own extent, so without per-node bounds the panel cannot land on the screen it
    // belongs to.
    [[nodiscard]] bool objectBounds(const SceneNode* node,
                                    core::math::Vector3& outMin,
                                    core::math::Vector3& outMax) const {
        if (!node) return false;
        bool found = false;
        for (const auto& mi : m_meshes) {
            if (mi.node != node) continue;
            if (!found) { outMin = mi.boundsMin; outMax = mi.boundsMax; found = true; continue; }
            if (mi.boundsMin.x < outMin.x) outMin.x = mi.boundsMin.x;
            if (mi.boundsMin.y < outMin.y) outMin.y = mi.boundsMin.y;
            if (mi.boundsMin.z < outMin.z) outMin.z = mi.boundsMin.z;
            if (mi.boundsMax.x > outMax.x) outMax.x = mi.boundsMax.x;
            if (mi.boundsMax.y > outMax.y) outMax.y = mi.boundsMax.y;
            if (mi.boundsMax.z > outMax.z) outMax.z = mi.boundsMax.z;
        }
        return found;
    }

    // Generic capability/component metadata (see ComponentState). Core treats the
    // capability keys as neutral flags; the runtime maps its own declarations onto them.
    [[nodiscard]] ComponentState& componentState() { return m_componentState; }
    [[nodiscard]] const ComponentState& componentState() const { return m_componentState; }

    // Whether an external physics controller is CURRENTLY driving this object. This is live
    // state, not the asset's declaration that a controller component exists: some objects
    // declare one and never activate it (initialization switches them to script driving), so
    // the two answers differ. The physics readback in Scene::update must not fight a controller
    // that owns its object, but it must drive everything else. The controller lives in the
    // runtime layer, which core cannot see, so its activation is mirrored here.
    void setControllerActive(bool a) { m_controllerActive = a; }
    [[nodiscard]] bool hasActiveController() const { return m_controllerActive; }
    void setUnitScale(const core::math::Vector3& scale) { m_unitScale = scale; }
    [[nodiscard]] const core::math::Vector3& getUnitScale() const { return m_unitScale; }

    void addPhysicsBody(uint64_t nameHash, std::string name, uint32_t bodyId,
                        uint64_t attachNodeHash, bool keyframed) {
        PhysicsBody b;
        b.nameHash = nameHash;
        b.name = std::move(name);
        b.bodyId = bodyId;
        b.attachNodeHash = attachNodeHash;
        b.keyframed = keyframed;
        m_physicsBodies.push_back(std::move(b));
        registerBody(bodyId, this);
    }

    // Motion type changed at runtime (body:set_dynamic/set_keyframed/set_fixed). The record must
    // follow the physics world: Scene::update decides from `keyframed` whether to TELEPORT the body
    // onto its attach node every frame, or to read the simulated body back onto the unit. Leaving
    // the flag at its build-time value meant a ragdoll promoted to dynamic on death was still being
    // snapped to its (no longer animating) bone each frame, so it hung in the air, and the readback
    // skipped it for the same reason.
    void setBodyKeyframed(uint32_t bodyId, bool keyframed) {
        for (auto& b : m_physicsBodies)
            if (b.bodyId == bodyId) { b.keyframed = keyframed; return; }
    }

    void setBodyNeedsPoseSync(uint32_t bodyId, bool needsSync = true) {
        for (auto& b : m_physicsBodies)
            if (b.bodyId == bodyId) { b.needsPoseSync = needsSync; return; }
    }

    // Scene-space pose this body should have from its attach node / captured offsets (the same
    // composition syncBodyToAttachNode writes to physics).
    bool bodyTargetTransform(const PhysicsBody& b, core::math::Vector3& outPos,
                             core::math::Quaternion& outRot) const;

    // Place one physics body on its attach node (or unit root via the captured unit-local offset)
    // using the current animated bone frame and clear its pending pose-sync flag. Active
    // keyframed bodies move through Jolt MoveKinematic when dt>0; disabled dynamic bodies record
    // current/previous pose+dt for the enable-time velocity transfer.
    void syncBodyToAttachNode(PhysicsBody& b, float dt = 0.f);

    // Enable-time transfer: fresh actor starts at zero velocity; when transferVelocity is true
    // and the body is dynamic with a valid saved dt, seed (current-previous)/savedDt and the
    // angular formula, then refresh current pose.
    void applyBodyEnableVelocity(uint32_t bodyId, const core::math::Vector3& targetPos,
                                 const core::math::Quaternion& targetRot,
                                 bool transferVelocity);

    // Record where the shape was built relative to its attach node, so a following body can be
    // re-composed each frame instead of being snapped onto the node itself.
    void setBodyAttachOffset(uint32_t bodyId, const core::math::Vector3& shapePos,
                             const core::math::Quaternion& shapeRot) {
        const SceneNode* node = nullptr;
        for (auto& b : m_physicsBodies) {
            if (b.bodyId != bodyId) continue;
            node = b.attachNodeHash ? getObject(core::Idstring(b.attachNodeHash)) : nullptr;
            if (!node) return;                       // no node to follow: body stays where built
            const core::math::Quaternion invRot = node->getRotation().inverse();
            b.attachLocalPos = invRot.rotate(shapePos - node->getPosition());
            b.attachLocalRot = invRot * shapeRot;
            b.hasAttachOffset = true;
            return;
        }
    }

    // Record where the shape was built relative to the UNIT ROOT, so a simulated body can drive its
    // unit without dragging it onto the shape's own origin.
    void setBodyUnitLocal(uint32_t bodyId, const core::math::Vector3& shapePos,
                          const core::math::Quaternion& shapeRot) {
        for (auto& b : m_physicsBodies) {
            if (b.bodyId != bodyId) continue;
            const core::math::Quaternion invRot = getRotation().inverse();
            b.unitLocalPos = invRot.rotate(shapePos - getPosition());
            b.unitLocalRot = invRot * shapeRot;
            b.hasUnitLocal = true;
            return;
        }
    }

    // Constraints (joints) declared by the object's asset. Format-specific definition is
    // registered with world::physicsMetadata() before this neutral record is added.
    void addConstraint(uint64_t nameHash) {
        PhysicsConstraint c;
        c.nameHash = nameHash;
        m_constraints.push_back(c);
    }
    [[nodiscard]] const PhysicsConstraint* findConstraint(uint64_t nameHash) const {
        for (const auto& c : m_constraints)
            if (c.nameHash == nameHash) return &c;
        return nullptr;
    }
    PhysicsConstraint* findConstraint(uint64_t nameHash) {
        for (auto& c : m_constraints)
            if (c.nameHash == nameHash) return &c;
        return nullptr;
    }
    bool enableConstraint(uint64_t nameHash);
    void disableConstraint(uint64_t nameHash);
    void removeConstraint(uint64_t nameHash);

    // Body of this unit by physics id, or nullptr.
    const PhysicsBody* bodyById(uint32_t id) const {
        for (const auto& b : m_physicsBodies) if (b.bodyId == id) return &b;
        return nullptr;
    }
    PhysicsBody* physicsBodyById(uint32_t id) {
        for (auto& b : m_physicsBodies) if (b.bodyId == id) return &b;
        return nullptr;
    }

    // Owner of a physics body, or nullptr. A raycast comes back as a BodyId and the script side
    // needs the GameObject behind it (hit.unit drives every damage path), so bodies are indexed as they
    // are created and dropped with the unit. Pointer VALUE lookup, like isLive.
    static GameObject* byBody(uint32_t bodyId);
    std::vector<PhysicsBody> &physicsBodies() { return m_physicsBodies; }
    const std::vector<PhysicsBody> &physicsBodies() const { return m_physicsBodies; }
    // physics::BodyId of the named body, or 0xFFFFFFFF if the unit has no such body.
    uint32_t bodyIdByName(uint64_t nameHash) const {
        for (const auto &b : m_physicsBodies) if (b.nameHash == nameHash) return b.bodyId;
        return 0xFFFFFFFFu;
    }

    // The object's animation state machine — the script layer drives it (play_redirect /
    // anim_play / anim_state_machine:set_parameter); updateAnimation() applies its blended pose
    // to the bones.
    render::AnimationStateMachine& animStateMachine() { return m_animationController.machine(); }
    // Read-only: the controller's stored blended pose (post retain-latch), as applied to the bones.
    // The reference (and any iterator into its .bones) is invalidated by the next updateAnimation().
    const render::PoseFrame& animationPose() const { return m_animationController.pose(); }
    // Advance the active animation by dt and apply the resulting local pose to the
    // matching bone SceneNode nodes. No-op when nothing is playing.
    void updateAnimation(float dt);
    // Sets only the four LOD parameters (period, near, radius, far); the running counter is
    // NOT reset.
    void setAnimationLod(int period, float nearDistance, float radius, float farDistance) {
        m_animationLod.period = period;
        m_animationLod.nearDistance = nearDistance;
        m_animationLod.radius = radius;
        m_animationLod.farDistance = farDistance;
    }
    [[nodiscard]] const world::animation::AnimationLod& animationLod() const { return m_animationLod; }
    // Engine queries for the LOD decision; see AnimationLodEnvironment (not installed by default).
    static void setAnimationLodEnvironment(world::animation::AnimationLodEnvironment env);
    core::math::Vector3 animationDeltaPosition();
    core::math::Quaternion animationDeltaRotation();
    // Sets the motion-driving mode. See AnimationDriving.hpp for the contract;
    // updateAnimation applies the root track to this object's transform only while the mode is
    // Animation.
    void setDrivingMode(world::DrivingMode mode) { m_driving = mode; }
    [[nodiscard]] world::DrivingMode drivingMode() const { return m_driving; }
    // Test/diagnostic: does the controller currently hold a root sample? True for a civilian
    // full-body controller that has retained a completed drop/tied root through an all_no_root
    // loop; false for generic Team AI (whose root sample stays empty — upright).
    bool animationRetainsRootMotion() const {
        return m_animationController.pose().root.hasPosition
            || m_animationController.pose().root.hasRotation;
    }
    bool hasAnimation() const { return m_animationController.machine().active() || !m_activeGroupAnims.empty(); }

    // Animation definition asset path (its <modifier type="ik"> set — see AnimationStateMachine::
    // loadIkModifiers). 0 = no rig-specific modifiers.
    void setAnimationDef(uint64_t pathHash) {
        m_animationDefHash = pathHash;
        m_animationController.machine().setDefinitionAsset(pathHash);
    }

    // Is THIS named group playing right now? Distinct from hasAnimation(), which answers the much
    // weaker "is anything animating at all". Callers rely on it going false when that specific
    // clip ends; a camera controller polls it and only then releases its viewport. Answering the
    // weak question there made the answer permanently true, the pre-game camera never deactivated,
    // and — because it held the highest world-camera priority and so outranked the gameplay
    // viewport — the portal manager kept testing its position at the origin and hid the entire
    // level.
    bool isAnimGroupPlaying(uint64_t groupHash) const {
        for (const auto& a : m_activeGroupAnims)
            if (a.group == groupHash) return true;
        return false;
    }

    // Current playhead of a named group, 0 if it is not playing. Same reasoning as
    // isAnimGroupPlaying: sequence timing computes `end_time = anim_time(name) + duration`,
    // so a constant 0 makes every animation sequence element measure its duration from the start
    // of the clip instead of from where the clip actually is.
    float animGroupTime(uint64_t groupHash) const {
        for (const auto& a : m_activeGroupAnims)
            if (a.group == groupHash) return a.t;
        return 0.f;
    }

    // GameObject-local animation groups (the asset's animations block). Populated at spawn from
    // the object's own asset data — per-object by construction, so a `recoil` here can never
    // resolve to another object's clip (the defect the old global-map lookup had).
    void setAnimGroups(std::unordered_map<uint64_t, std::vector<uint64_t>> groups,
                       std::unordered_map<uint64_t, UnitObjectAnim> objectAnims,
                       std::vector<uint64_t> groupOrder) {
        m_animGroups = std::move(groups);
        m_objectAnims = std::move(objectAnims);
        m_animGroupOrder = std::move(groupOrder);
    }
    bool hasAnimGroup(uint64_t groupHash) const { return m_animGroups.find(groupHash) != m_animGroups.end(); }
    // Group hashes in asset declaration order. The script API returns them, and the save path
    // stores each one's playhead, so the order must not depend on hash-map iteration.
    const std::vector<uint64_t> &animGroupOrder() const { return m_animGroupOrder; }

    // Graphic groups from the asset's graphics block: group name hash -> member object name
    // hashes. These are a SEPARATE namespace from the SceneNode tree — script visibility
    // toggles operate on a GROUP, which is why looking the name up among objects always missed.
    //
    // Group visibility is its OWN state, deliberately NOT the members' SceneNode::setVisible.
    // The runtime keeps the graphics list in a name-keyed record and the node's own visibility
    // separately, and the two are combined at draw time. Writing a group toggle through to each
    // member's node flag — which this class used to do — destroys the per-object state: one
    // group can span many objects of which only a few are enabled="true", so a single group
    // hide flattened the whole actor and nothing could bring the chosen members back.
    void setGraphicGroups(std::unordered_map<uint64_t, std::vector<uint64_t>> groups,
                          std::unordered_set<uint64_t> activeGroups = {}) {
        m_graphicGroups = std::move(groups);
        m_activeGraphicGroups = std::move(activeGroups);
        // Reverse index for the draw-time gate, plus each group's initial visibility from its
        // own enabled attr (activeGroups carries the groups that were NOT declared enabled="false").
        m_nodeGroups.clear();
        m_graphicGroupVisible.clear();
        for (const auto& [gh, members] : m_graphicGroups) {
            m_graphicGroupVisible[gh] = m_activeGraphicGroups.count(gh) != 0;
            for (const uint64_t m : members) m_nodeGroups[m].push_back(gh);
        }
    }

    // Scripted group visibility lands here. Independent of the members' node flags.
    void setGraphicGroupVisible(uint64_t groupHash, bool v) {
        if (m_graphicGroups.find(groupHash) == m_graphicGroups.end()) return;
        m_graphicGroupVisible[groupHash] = v;
        if (v) m_activeGraphicGroups.insert(groupHash);
        else   m_activeGraphicGroups.erase(groupHash);
    }

    // Draw-time gate: a node is group-visible when every group listing it is visible. A node in no
    // group is unconstrained. This is the half that used to be folded into SceneNode::m_visible.
    [[nodiscard]] bool isNodeGroupVisible(uint64_t nodeHash) const {
        const auto it = m_nodeGroups.find(nodeHash);
        if (it == m_nodeGroups.end()) return true;
        for (const uint64_t gh : it->second) {
            const auto v = m_graphicGroupVisible.find(gh);
            if (v != m_graphicGroupVisible.end() && !v->second) return false;
        }
        return true;
    }
    const std::unordered_map<uint64_t, std::vector<uint64_t>>& graphicGroups() const {
        return m_graphicGroups;
    }
    const std::vector<uint64_t>* graphicGroup(uint64_t groupHash) const {
        const auto it = m_graphicGroups.find(groupHash);
        return it == m_graphicGroups.end() ? nullptr : &it->second;
    }
    [[nodiscard]] bool isGraphicGroupActive(uint64_t groupHash) const {
        return m_activeGraphicGroups.count(groupHash) != 0;
    }

    // activate_graphic_group(name): switch this group ON. It does NOT hide the other groups —
    // the runtime only takes the activated group's own objects out of any other group's draw
    // lists so they are not registered twice, then enables the group. Hiding is a separate op:
    // sequences pair this with a visibility toggle when they want something gone. Treating groups
    // as "mutually exclusive sets" and hiding every other group made whole props vanish.
    bool activateGraphicGroup(uint64_t groupHash) {
        if (m_graphicGroups.find(groupHash) == m_graphicGroups.end()) return false;
        // Switches the GROUP on, not each member's node flag — same reason as
        // setGraphicGroupVisible: forcing every member visible here would override the per-object
        // enabled state and light up every costume variant at once.
        setGraphicGroupVisible(groupHash, true);
        return true;
    }
    // Play a group (all its objects' tracks). Returns the group's duration (0 = unknown group).
    // endTime >= 0 stops the group there and holds that pose (play-to semantics).
    float playAnimGroup(uint64_t groupHash, bool loop, float speed = 1.f, float startTime = 0.f,
                        float endTime = -1.f);
    // Group duration = the longest track among its objects (0 = unknown group).
    float animGroupLength(uint64_t groupHash) const;
    // Stop a group and return its objects to their rest pose. false = unknown group.
    bool stopAnimGroup(uint64_t groupHash);
    // Start (or seek) a group at `time` without changing speed — set-time semantics.
    bool setAnimGroupTime(uint64_t groupHash, float time);

    void setSkeletonBones(std::vector<render::Bone> bones) { m_skeletonBones = std::move(bones); }
    std::vector<render::Bone>& skeletonBones() { return m_skeletonBones; }
    const std::vector<render::Bone>& skeletonBones() const { return m_skeletonBones; }

    // Unique per-instance id. The script-level key is a per-instance handle, not
    // tied to the object type, so two objects of the same type get distinct keys.
    int32_t id() const { return m_id; }

    // True when the object asset declared a graphics block, so the renderer
    // should honour its LOD selection / shadow-caster flags instead of drawing
    // every model section.
    void setHasGraphics(bool b) { m_hasGraphics = b; }
    bool hasGraphics() const { return m_hasGraphics; }

    // Hash of the material override set last applied, so the caller can skip re-resolving
    // when the same swap is requested repeatedly, avoiding redundant texture reloads.
    uint64_t lastMaterialOverride() const { return m_lastMaterialOverride; }
    void setLastMaterialOverride(uint64_t h) { m_lastMaterialOverride = h; }

    // Link core (invoked on the CHILD object):
    //   parentObject == null               -> case 1: parent/children relation only
    //   parentObject && !childLocator      -> case 2: reparent ALL top-level model roots under
    //                                         parentObject preserving world, keep edited offset on
    //                                         repeated same-pair link
    //   parentObject && childLocator       -> case 3: reparent only the top-level branch root
    //                                         containing childLocator so locator == parentObject
    // Caller (script layer) validates that named parent/child objects resolved.
    bool linkTo(GameObject* parent, SceneNode* parentObject, SceneNode* childLocator);
    // Detach this unit from its current parent preserving the world pose of every linked root
    // and rebasing the GameObject root to the orientation object's public world pose (unlink).
    void unlinkFromParent();
    // Logical deletion teardown: unlink surviving children (world-preserving), drop runtime
    // constraints and Jolt bodies, clear model-root parent pointers. Idempotent.
    void prepareForLogicalDeletion();
    const std::vector<GameObject*>& linkedChildren() const { return m_linkedChildren; }
    GameObject* linkedParent() const { return m_linkedParent; }

    // Neutral scene-hierarchy parent/children with cycle protection. Setting a parent
    // preserves this object's current world transform and updates its local offset.
    bool setHierarchyParent(GameObject* parent);
    [[nodiscard]] GameObject* hierarchyParent() const { return m_hierarchyParent; }
    [[nodiscard]] const std::vector<GameObject*>& hierarchyChildren() const {
        return m_hierarchyChildren;
    }
    [[nodiscard]] core::math::Vector3 hierarchyLocalPosition() const {
        return m_hierarchyParent ? m_hierarchyLocalPosition : getPosition();
    }
    [[nodiscard]] core::math::Quaternion hierarchyLocalRotation() const {
        return m_hierarchyParent ? m_hierarchyLocalRotation : getRotation();
    }
    void setHierarchyLocalPosition(const core::math::Vector3& localPos);
    void setHierarchyLocalRotation(const core::math::Quaternion& localRot);
    // World-space transform setters that keep the hierarchy local offset coherent and
    // immediately propagate to children and kinematic physics bodies.
    void setWorldPosition(const core::math::Vector3& pos, float dt = 0.f);
    void setWorldRotation(const core::math::Quaternion& rot, float dt = 0.f);
    void moveKinematicTransform(const core::math::Vector3& pos,
                                const core::math::Quaternion& rot, float dt);
    // Shadow SceneNode setters so existing GameObject* callers use the world-space
    // hierarchy-aware path. Explicit SceneNode::setPosition/setRotation remain local.
    void setPosition(const core::math::Vector3& pos) { setWorldPosition(pos); }
    void setRotation(const core::math::Quaternion& rot) { setWorldRotation(rot); }
    void markExternalTeleport() { m_externalTeleport = true; }
    bool consumeExternalTeleport() {
        const bool was = m_externalTeleport;
        m_externalTeleport = false;
        return was;
    }

    void addModelRoot(SceneNode* root) { if (root) m_modelRoots.push_back(root); }
    const std::vector<SceneNode*>& modelRoots() const { return m_modelRoots; }
    SceneNode* linkTarget() const { return m_linkTarget; }
    bool linkTransformActive() const { return m_linkTransformActive; }
    bool geometryDetachedFromRoot() const { return m_geometryDetachedFromRoot; }
    bool hasExternallyParentedRoots() const;
    // Compatibility helper for callers/tests: true when linked geometry rides an external node.
    bool hasLinkedObjectBranch() const { return hasExternallyParentedRoots(); }

    // Local transform-node pose, distinct from the public orientation-object set_position /
    // set_rotation. For linked objects the input is parent-object-local and moves all model
    // roots rigidly so the orientation pivot lands on parentWorld * local; unlinked writes the
    // GameObject root local transform.
    core::math::Vector3 localPosition() const;
    core::math::Quaternion localRotation() const;
    void setLocalPosition(const core::math::Vector3& localPos);
    void setLocalRotation(const core::math::Quaternion& localRot);

    // Permanent visual removal independent of enabled state or runtime membership.
    void disableRenderingPermanent() {
        SceneNode::setVisible(false);
        m_renderPermanentlyDisabled = true;
    }
    bool renderingPermanentlyDisabled() const { return m_renderPermanentlyDisabled; }

    // Effective render visibility through the linked-parent chain: a linked mask/weapon is hidden
    // while its parent is disabled or invisible, without changing the child's own enabled/visible
    // flags (enable/visibility setters are per-object; menu scripts walk children explicitly).
    bool isRenderVisibleThroughLinkedAncestors() const {
        for (const GameObject* u = this; u; u = u->m_linkedParent) {
            if (!u->isEnabled() || !u->isVisible() || u->m_renderPermanentlyDisabled) return false;
            if (u->m_linkedParent == u) break;   // defensive: never loop on a malformed cycle
        }
        return true;
    }

    // Asset-provided orientation/pivot node hash. Public transforms route through this node
    // when set and found in the object tree; otherwise they target the object root.
    void setOrientationObject(uint64_t hash) { m_orientationObjectHash = hash; }
    SceneNode* orientationObject() {
        if (m_orientationObjectHash)
            if (SceneNode* o = getObject(core::Idstring(m_orientationObjectHash))) return o;
        return this;
    }
    void setAnimationsEnabled(bool enabled);
    bool animationsEnabled() const { return m_animationsEnabled; }

    // Game-specific object membership/category state lives in a runtime-installed provider
    // behind world::objectMembership(); core GameObject intentionally owns no such vocabulary.

    // Moving flag (set by movement logic in the script layer).
    void setMoving(bool b) { m_moving = b; }
    bool isMoving() const { return m_moving; }

    // Enable/disable this object and its whole linked subtree. Linked children (masks,
    // weapons) have independent enabled state — disabling the parent does NOT cascade.
    void setEnabled(bool e);

    // Live-object registry. Callers use isLive(&u) — a pointer-VALUE lookup, safe even when
    // the pointee is freed — before touching the object, and the script-level alive() reports
    // liveness from it.
    //
    // A pointer set alone answers "is something alive at this address", NOT "is it still the
    // object you meant". Scripts used to hold raw GameObject*, so when a deleted object's
    // address was recycled by a later spawn, a stale reference silently rebound to the NEW
    // object and isLive said true: a runtime controller ended up calling a visual-state setter
    // on an attachment object whose base component did not exist, and the throw left the
    // actor permanently hidden.
    //
    // The runtime avoids this because scripts never hold the object directly: their handle
    // points at a handle record whose object field is nulled on death, and alive() also checks a
    // dead flag on the object itself. We reproduce both halves: objects reach scripts as
    // shared_ptr, so the address cannot be recycled while a reference exists, and markDead()
    // makes alive() answer false at DELETION time rather than whenever the last holder lets go.
    static bool isLive(const GameObject* u);

    // Mark the object deleted. Called on the deletion path, not from the destructor: with
    // scripts holding strong references the destructor may run much later, and alive() must
    // flip immediately.
    void markDead() { m_dead = true; }
    [[nodiscard]] bool isDead() const { return m_dead; }

    // Lights owned by this object's tree, in section order. Non-owning: every light is a node
    // in the tree and is owned there like any other SceneNode. Registered during the tree build
    // so script queries for objects by type can answer without walking the whole hierarchy on
    // every call — a script polls it while a menu scene is being set up.
    void addLight(world::Light* light) { m_lights.push_back(light); }
    [[nodiscard]] const std::vector<world::Light*>& lights() const { return m_lights; }

private:
    // BodyId -> owner, maintained by addPhysicsBody and the destructor.
    static void registerBody(uint32_t bodyId, GameObject* owner);
    static void unregisterBodies(const GameObject* owner);

public:

    // Script-visible active flag. It does not change active-update registration or rendering;
    // those follow enabled/visible state.
    void activate();
    void deactivate();
    bool active() const { return m_active; }

    // GameObject type name ("unit", "player", etc.).
    void setTypeName(std::string name) { m_typeName = std::move(name); }
    const std::string& typeName() const { return m_typeName; }
    void setModelPath(std::string p) { m_modelPath = std::move(p); }
    const std::string& modelPath() const { return m_modelPath; }

    static int next_id;
};


#endif
