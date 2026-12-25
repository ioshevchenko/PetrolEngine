#ifndef PETROLENGINE_SCENEASSET_HPP
#define PETROLENGINE_SCENEASSET_HPP

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "animation/AnimationTypes.hpp"
#include "core/Idstring.hpp"
#include "core/MaterialParam.hpp"
#include "core/Math/Quaternion.hpp"
#include "core/Math/Vector3.hpp"
#include "core/Package/ResourceIdentity.hpp"

namespace core {
    // CPU-only, format-neutral description of a unit or scene asset.
    //
    // Descriptor contract: runtime modules parse their native resources into these structs and
    // register descriptor callbacks in SceneAssetLoaderRegistry; Scene::applySceneAsset /
    // Scene::applySceneAssetEntity turn them into runtime GameObjects, SceneNode trees, meshes,
    // lights, colliders and constraints without knowing any on-disk format.
    //
    // Resource-path geometry (`SceneAssetMesh::resource`) and materials
    // (`SceneAssetMesh::materialResources`) resolve through the neutral render::model and
    // core::resolveMaterialAsset provider seams when inline data is absent. Node-local scale is
    // carried for source fidelity but not composed by the node tree (SceneNode stores
    // position/rotation only); mesh-local scale and per-mesh atom materials drive applied meshes.
    // Asset-level materials/materialGroups are carried for format fidelity; the neutral apply
    // path currently renders from per-mesh atomMaterials/materialResources.
    struct SceneAssetTransform {
        math::Vector3 position;
        math::Quaternion rotation;
        math::Vector3 scale{1.f, 1.f, 1.f};
    };

    struct SceneAssetNode {
        Idstring name;
        // Index into the owning entity's `nodes`; -1 means the entity root.
        int32_t parentIndex = -1;
        // `local.scale` is carried in the descriptor; SceneNode stores only position/rotation,
        // so the neutral node tree does not compose node-local scale.
        SceneAssetTransform local;
        bool visible = true;
        // Optional render/culling metadata (LOD selection, shadow capability).
        bool shadowCaster = false;
        int32_t lodGroup = -1;
        int32_t lodIndex = 0;
        float maxDistance = 3.4e38f;
    };

    struct SceneAssetMaterial {
        Idstring name;
        uint64_t templateHash = 0; // render-template selector (format-neutral identity)
        std::string shader;        // explicit neutral shader id (e.g. "source/unlit")
        std::vector<std::string> flags; // shader variant flags (ALPHA_TEST, TRANSLUCENT, NO_CULL)
        std::vector<core::MaterialParamValue> params;
        std::vector<std::pair<std::string, std::string>> textures; // slot -> resource path
        float intensity = 1.0f;
        float alphaRef = 0.5f;
        bool colorPass = true;
        // Actual source that supplied this material (used as dependency context for
        // its texture slots). Empty for inline/legacy material descriptors.
        core::package::ResourceIdentity resolvedSource;
    };

    struct SceneAssetMaterialGroup {
        Idstring name;
        bool enabled = true;
        std::vector<Idstring> nodes;
    };

    // Runtime-neutral skeleton/pose metadata. `localTransform` is the source node's raw
    // row-major/row-vector 4x4 local transform (the same layout render::Bone stores).
    struct SceneAssetBone {
        Idstring name;
        int32_t parentIndex = -1;
        std::array<float, 16> localTransform{
            1.f, 0.f, 0.f, 0.f,
            0.f, 1.f, 0.f, 0.f,
            0.f, 0.f, 1.f, 0.f,
            0.f, 0.f, 0.f, 1.f
        };
    };

    // Named member sets used by the object code (graphic groups and embedded animation groups).
    // `enabled` is meaningful for graphic groups: false means the group starts switched off.
    struct SceneAssetGraphicGroup {
        Idstring name;
        bool enabled = true;
        std::vector<Idstring> nodes;
    };

    struct SceneAssetAnimationGroup {
        Idstring name;
        std::vector<Idstring> nodes;
    };

    struct SceneAssetObjectAnimation {
        Idstring node;
        animation::Track position;
        animation::Track rotation;
    };

    // Per-mesh GPU skinning descriptor. Matrices use the engine's row-major/row-vector layout.
    struct SceneAssetSkinning {
        bool active = false;
        Idstring rootBoneNode;
        std::vector<Idstring> boneNodes;
        std::vector<std::array<float, 16>> inverseBindPoses;
        std::array<float, 16> globalSkinTransform{
            1.f, 0.f, 0.f, 0.f,
            0.f, 1.f, 0.f, 0.f,
            0.f, 0.f, 1.f, 0.f,
            0.f, 0.f, 0.f, 1.f
        };
        std::vector<std::vector<uint32_t>> boneMappings;
        float skinBlend = 1.0f;
    };

    // Neutral CPU-side geometry payload. Values stay in the owning entity/node's local space;
    // Scene converts them to render::model::GeometryData when building the render mesh.
    struct SceneAssetGeometry {
        uint32_t vertexCount = 0;
        std::vector<math::Vector3> positions;
        std::vector<math::Vector3> normals;
        std::vector<std::pair<float, float>> uvs;
        std::vector<std::array<float, 2>> uv1;
        std::vector<std::array<float, 4>> colors;
        std::vector<math::Vector3> binormals;
        std::vector<math::Vector3> tangents;
        std::vector<std::array<uint32_t, 4>> blendIndices;
        std::vector<std::array<float, 4>> blendWeights;
        bool hasBones = false;
    };

    struct SceneAssetTopologyFace {
        uint16_t a = 0;
        uint16_t b = 0;
        uint16_t c = 0;
    };

    struct SceneAssetTopology {
        std::vector<SceneAssetTopologyFace> faces;
    };

    // Per-atom draw range. `materialId` is kept for source fidelity; the applied mesh pairs
    // renderAtoms by index with `SceneAssetMesh::atomMaterials`.
    struct SceneAssetRenderAtom {
        uint32_t baseVertex = 0;
        uint32_t triangleCount = 0;
        uint32_t baseIndex = 0;
        uint32_t geometrySliceLength = 0;
        uint32_t materialId = 0;
    };

    struct SceneAssetMesh {
        // Node this mesh is attached to (matches SceneAssetNode::name). When empty or missing
        // from the entity's node list, `local` is applied relative to the entity root.
        Idstring node;
        // Optional model/resource path; when inline geometry below is absent the neutral apply
        // path resolves it through the render model-asset provider seam.
        std::string resource;
        uint32_t sectionIndex = 0;
        // CPU geometry/topology/atoms. When empty and `resource` is set, the neutral apply
        // path resolves the geometry from the registered model-asset provider.
        SceneAssetGeometry geometry;
        SceneAssetTopology topology;
        std::vector<SceneAssetRenderAtom> renderAtoms;
        // Mesh-instance local transform. Position/rotation are the entity-root fallback when
        // `node` is missing from the node list (when a node resolves, its composed transform
        // drives placement); scale is always applied to MeshInstance::localScale.
        SceneAssetTransform local;
        // Material entries are taken from atomMaterials (paired with renderAtoms by index).
        // Optional per-atom resource paths resolve through the neutral material provider seam;
        // when present they take precedence over the inline entry at the same index.
        std::vector<SceneAssetMaterial> atomMaterials;
        std::vector<std::string> materialResources;
        bool enabled = true;
        // When false the mesh's transform comes from `local` (relative to the entity root) and
        // MeshInstance::node is left null, even though `node` still names the source node for
        // bounds/metadata. This mirrors units whose `<graphics>` block does not bind sections.
        bool linkNode = true;
        bool shadowCaster = false;
        int32_t lodGroup = -1;
        int32_t lodIndex = 0;
        float maxDistance = 3.4e38f;
        SceneAssetSkinning skin;
    };

    enum class SceneAssetColliderShape {
        FromMeshBounds,
        TriangleMesh,
        Box,
        Sphere,
        Capsule,
        ConvexHull,
        Unsupported
    };

    struct SceneAssetColliderShapeDesc {
        SceneAssetColliderShape shape = SceneAssetColliderShape::FromMeshBounds;
        Idstring geometryNode;         // optional source geometry node/section
        math::Vector3 center;          // body/attach-local center
        math::Vector3 halfExtents{0.f, 0.f, 0.f};
        float radius = 0.f;
        float halfHeight = 0.f;
        math::Quaternion rotation;
        // Optional CPU geometry embedded in the shape descriptor (collision-only sections that
        // are not present in the entity's render mesh list). `geometryScale` bakes the source
        // node's composed scale into the vertices, matching primitive fit bounds.
        math::Vector3 geometryScale{1.f, 1.f, 1.f};
        SceneAssetGeometry geometry;
        SceneAssetTopology topology;
        // Per-shape authoritative mass (0 = use density/default).
        float mass = 0.f;
    };

    struct SceneAssetCollider {
        Idstring name;
        Idstring attachNode;           // node/body reference followed in the scene tree
        bool hasAttachNode = false;    // attachNode was explicitly stated in the source asset
        std::string templateName;
        std::string collisionClass;
        int32_t collisionGroup = -1;
        uint32_t collidesWithMask = 0xFFFFFFFFu;
        bool hasCollisionGroups = false;
        bool enabled = true;
        bool keyframed = false;
        bool dynamic = false;
        bool noCollision = false;
        bool editorOnly = false;
        bool isTrigger = false;
        bool collidesWithMover = true;
        // Ray/query type names are kept as hashes to stay independent of string tables.
        std::vector<uint64_t> rayTypes;
        std::vector<uint64_t> removedRayTypes;
        // Simulation body properties carried from the source asset/template.
        float friction = -1.f;
        float restitution = -1.f;
        float linearDamping = -1.f;
        float angularDamping = -1.f;
        bool givesStandingVelocity = false;
        bool takesMoverForce = false;
        bool sweep = false;
        bool twoSided = false;
        bool collidesWithWheels = true;
        bool getStandingWeight = false;
        bool minorBody = false;
        bool findable = false;
        bool editable = false;
        bool collidesWithCloth = false;
        bool hardware = false;
        bool synchronized = true;
        int collisionScriptFilter = -1;
        float collisionScriptQuietTime = 0.f;
        float windCoefficient = 0.f;
        float waterDensity = 0.f;
        std::vector<SceneAssetColliderShapeDesc> shapes;
        bool pushedByMover = false;
        float kickVelocity = 0.f;
        bool moverCallback = false;
        float collisionScriptFilterSpeed = -1.f;
    };

    // Joint definition (created/enabled through the runtime's GameObject constraint API).
    // Node references are hashes; empty/zero means the unit root/world side as applicable.
    struct SceneAssetConstraint {
        Idstring name;
        std::string type;
        std::string bodyA;
        std::string bodyB;
        Idstring pivotNode;
        Idstring twistAxisNode;
        uint8_t twistAxisKind = 1;
        Idstring planeAxisNode;
        uint8_t planeAxisKind = 0;
        float twistMin = -180.f;
        float twistMax = 180.f;
        float coneY = 0.f;
        float coneZ = 0.f;
        float minAngle = -180.f;
        float maxAngle = 180.f;
        float minRestitution = 0.f;
        float maxRestitution = 0.f;
        float damping = 0.f;
        float springConstant = 0.f;
        float twistFreedom = 0.f;
        float coneFreedom = 0.f;
        float projection = 0.f;
        bool enabled = false;
    };

    enum class SceneAssetLightKind {
        Omni,
        Directional,
        ClippedOmni,
        AmbientCube,
        Spot
    };

    struct SceneAssetLight {
        Idstring node;
        SceneAssetLightKind kind = SceneAssetLightKind::Omni;
        bool enabled = true;
        math::Vector3 color{1.f, 1.f, 1.f};
        float multiplier = 1.f;
        float nearRange = 0.f;
        float farRange = 1000.f;
        float spotAngleStartDeg = 0.f;
        float spotAngleEndDeg = 45.f;
        bool specular = true;
        bool shadowCaster = false;
    };

    // Runtime-neutral reference to another entity within the same scene instance.
    // 0 means "no reference".
    struct SceneEntityRef {
        uint32_t localId = 0;
    };

    // Typed component property value. The alternative order is part of the descriptor contract.
    using ScenePropertyValue =
        std::variant<bool, int64_t, float, std::string, math::Vector3, SceneEntityRef>;

    struct SceneProperty {
        std::string name;
        ScenePropertyValue value;
    };

    // Runtime-neutral component descriptor attached to a scene entity.
    struct SceneComponentDesc {
        std::string type;
        std::vector<SceneProperty> properties;
    };

    struct SceneAssetEntity {
        Idstring id;
        std::string sourcePath;
        // Unique within one scene instance; 0 means "unassigned/legacy".
        uint32_t localId = 0;
        // Parent entity localId within the same scene instance; 0 means "no parent".
        uint32_t parentLocalId = 0;
        std::vector<SceneComponentDesc> components;
        // Placement of the entity in the owning scene.
        math::Vector3 position;
        math::Quaternion rotation;
        // Source-asset classification index (serialized wire name `slot` kept for compatibility).
        int32_t slot = -1;
        [[nodiscard]] int32_t categoryIndex() const { return slot; }
        bool hasCharacterExtension = false;
        bool visualSuppressed = false;
        // Graphics/LOD gate equivalent to GameObject::setHasGraphics. When true, meshes are
        // drawn through the <graphics>-style pass (node visibility + LOD metadata apply).
        bool hasGraphics = false;
        std::string animationStateMachine;
        std::string animationDef;
        std::string orientationNode;
        std::string sequenceManagerResource;
        std::string materialConfigResource;
        SceneAssetTransform root;
        std::vector<SceneAssetNode> nodes;
        std::vector<SceneAssetMesh> meshes;
        std::vector<SceneAssetLight> lights;
        std::vector<SceneAssetCollider> colliders;
        std::vector<SceneAssetConstraint> constraints;
        std::vector<SceneAssetBone> skeletonBones;
        std::vector<SceneAssetGraphicGroup> graphicGroups;
        std::vector<SceneAssetAnimationGroup> animationGroups;
        std::vector<SceneAssetObjectAnimation> objectAnimations;
        // Optional nested prefab reference. When set, instantiating the owning scene/prefab
        // expands the referenced prefab in place of this entity. Overrides are matched against
        // component property names in the expanded prefab.
        std::string prefabUri;
        std::vector<SceneProperty> prefabOverrides;
    };

    enum class SceneAssetKind {
        Unit,
        Scene,
        Prefab
    };

    struct SceneAsset {
        SceneAssetKind kind = SceneAssetKind::Unit;
        std::string sourcePath;
        // Optional human-facing metadata used by prefab/scene libraries.
        std::string title;
        std::string group;
        std::vector<SceneAssetEntity> entities;
        std::vector<SceneAssetMaterial> materials;
        std::vector<SceneAssetMaterialGroup> materialGroups;
        // Actual source that supplied this scene/unit descriptor. Dependencies resolve
        // against this mount first before falling back to the active mount order.
        core::package::ResourceIdentity resolvedSource;
    };
}

#endif
