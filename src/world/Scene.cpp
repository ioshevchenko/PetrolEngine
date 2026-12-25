#include "Scene.hpp"
#include "SceneAsset.hpp"
#include "SceneAssetLoader.hpp"
#include "ISceneGui.hpp"
#include "UnitStateRules.hpp"
#include "AttachmentTransform.hpp"
#include "ModelTransform.hpp"
#include "MaterialAssetProvider.hpp"
#include "MaterialConfig.hpp"
#include "PhysicsTemplateSettings.hpp"
#include "CullSphere.hpp"
#include "PhysicsBodyReference.hpp"
#include "GameObjectLifecycle.hpp"
#include "ObjectMembership.hpp"
#include "PhysicsMetadata.hpp"
#include <cstdio>

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <ranges>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include "core/Diagnostics/FrameProfiler.hpp"
#include "core/Math/Hash64.hpp"
#include "core/ResourceResolver.hpp"
#include "render/Model/ModelAsset.hpp"
#include "render/Model/ModelLoader.hpp"
#include "render/LightIntensityTable.hpp"
#include "render/MaterialVariables.hpp"
#include "physics/PhysicsWorld.hpp"
#include "engine/ManagedSceneRuntime.hpp"
#include "render/Manager/TextureCache.hpp"

namespace core {
    namespace {
        static std::vector<uint64_t> splitRayHashes(const std::string& s) {
            std::vector<uint64_t> out;
            for (size_t i = 0; i < s.size();) {
                const size_t sp = s.find(' ', i);
                const std::string tok = s.substr(i, sp == std::string::npos ? sp : sp - i);
                if (!tok.empty()) out.push_back(math::Hash64::hashString(tok, 0));
                if (sp == std::string::npos) break;
                i = sp + 1;
            }
            return out;
        }
    }

    // --- Collision debug view -----------------------------------------------------------------
    // Set PETROL_COLLISION_DEBUG=1 to draw what the physics world actually contains, using the
    // builtin flat shader. Looking at the collision beats inferring it from probes: every physics
    // bug this session (bodies 17 m off their tile, mesh colliders swept through, floors with no
    // body at all) would have been obvious in one glance.
    namespace {

        // A debug shape is keyed by the BODY it represents, not by the transform we meant to give
        // it. The overlay used to be filled in right after the create call and drawn at the
        // requested pos/rot — so it happily drew a perfect staircase for a body that had failed to
        // build or had been placed elsewhere, and "the debug looks right but I fall through" became
        // impossible to reason about. Only real bodies get an entry, and the draw pass asks the
        // physics world where each one actually is.
        struct DebugShape {
            render::Mesh mesh;
            physics::BodyId bodyId;
            bool moving;   // Moving layer: actors, ragdolls, props controllers pass through
        };
        std::vector<DebugShape> g_debugShapes;


        // Set by the -collision-debug launch flag, which is checked before any unit spawns.
        bool g_collisionDebugForced = false;

        bool collisionDebugEnabled() {
            // Deliberately NOT cached: the launch flag is applied during argument parsing, which can
            // run after this translation unit's statics are initialized. The environment lookup is
            // cheap and only reached when the flag is off.
            if (g_collisionDebugForced) return true;
            static const bool fromEnv = [] {
                // This used to be `char e = '1'` — a stub that ignored the environment entirely and
                // returned true unconditionally, so the overlay was drawn in every build and every
                // session whether anyone asked for it or not.
                const char* e = std::getenv("PETROL_COLLISION_DEBUG");
                return e && e[0] && e[0] != '0';
            }();
            return fromEnv;
        }

        // Build a renderable box from half extents (12 triangles).
        render::model::GeometryData boxGeometry(const math::Vector3& h) {
            render::model::GeometryData g;
            for (int i = 0; i < 8; ++i)
                g.positions.push_back(math::Vector3((i & 1) ? h.x : -h.x,
                                                    (i & 2) ? h.y : -h.y,
                                                    (i & 4) ? h.z : -h.z));
            g.vertexCount = 8;
            return g;
        }
        render::model::TopologyData boxTopology() {
            render::model::TopologyData t;
            static const int f[12][3] = {{0,1,3},{0,3,2},{4,6,7},{4,7,5},{0,4,5},{0,5,1},
                                         {2,3,7},{2,7,6},{0,2,6},{0,6,4},{1,5,7},{1,7,3}};
            for (auto& tri : f) t.faces.push_back({static_cast<uint16_t>(tri[0]),
                                                   static_cast<uint16_t>(tri[1]),
                                                   static_cast<uint16_t>(tri[2])});
            return t;
        }
    }

    bool Scene::addMeshToUnit(GameObject &unit, render::model::ModelAsset &model,
                              const render::model::ModelSectionData &modelSection,
                              math::Vector3 localPos, math::Quaternion localRot,
                              math::Vector3 localScale,
                              std::vector<MeshInstance::AtomMaterial> atomMaterials,
                              const std::unordered_map<uint32_t, SceneNode*>* sectionNodes) const {
        if (!model.passthroughs.contains(modelSection.passthroughGPId)) return false;
        auto &[geometryId, topologyId] = model.passthroughs.at(modelSection.passthroughGPId);
        if (!model.geometries.contains(geometryId)) return false;
        if (!model.topologies.contains(topologyId)) return false;

        auto &geo = model.geometries.at(geometryId);
        auto &topo = model.topologies.at(topologyId);
        if (geo.positions.empty() || topo.faces.empty()) return false;

        math::Vector3 vmin(1e9f, 1e9f, 1e9f), vmax(-1e9f, -1e9f, -1e9f);
        for (auto &p: geo.positions) {
            if (p.x < vmin.x) vmin.x = p.x;
            if (p.x > vmax.x) vmax.x = p.x;
            if (p.y < vmin.y) vmin.y = p.y;
            if (p.y > vmax.y) vmax.y = p.y;
            if (p.z < vmin.z) vmin.z = p.z;
            if (p.z > vmax.z) vmax.z = p.z;
        }

        auto mesh = m_renderer ? m_renderer->createMesh(geo, topo)
                               : render::Mesh(nullptr, geo, topo);
        unit.addMesh(std::move(mesh), localPos, localRot, localScale,
                     std::move(atomMaterials), vmin, vmax);

        auto& mi = unit.getMeshes().back();
        mi.renderAtoms = modelSection.renderAtoms;
        if (modelSection.skinbonesId != 0 && model.skinBones.contains(modelSection.skinbonesId)) {
            auto& sb = model.skinBones.at(modelSection.skinbonesId);
            mi.inverseBindPoses = sb.inverseBindPoses;
            mi.globalSkinTransform = sb.globalSkinTransform;
            mi.boneMappings = sb.boneMappings;
            mi.renderAtoms = modelSection.renderAtoms;
            mi.skinBlend = sb.skinBlend;
            mi.boneNodes.resize(sb.boneObjectIds.size(), nullptr);
            if (sectionNodes) {
                for (size_t b = 0; b < sb.boneObjectIds.size(); b++) {
                    auto it = sectionNodes->find(sb.boneObjectIds[b]);
                    if (it != sectionNodes->end()) mi.boneNodes[b] = it->second;
                }
                if (auto rit = sectionNodes->find(sb.rootObjectId); rit != sectionNodes->end()) {
                    mi.rootBoneNode = rit->second;
                    // Snapshot NOW, before GameObject::updateAnimation ever runs for this unit — this is
                    // the bind pose gs was baked against.
                    const auto uP0 = unit.getPosition();
                    const auto invU0 = unit.getRotation().inverse();
                    const auto p0 = invU0.rotate(mi.rootBoneNode->getPosition() - uP0);
                    const auto r0 = invU0 * mi.rootBoneNode->getRotation();
                    const auto x0 = r0.xAxis(), y0 = r0.yAxis(), z0 = r0.zAxis();
                    mi.rootBoneBindLocal = render::Matrix4x4::fromAxes(
                        x0.x, x0.y, x0.z, y0.x, y0.y, y0.z, z0.x, z0.y, z0.z, p0.x, p0.y, p0.z);
                }
            }
        }

        return true;
    }

    void Scene::setCollisionDebugEnabled(bool on) {
        g_collisionDebugForced = on;
    }

    bool Scene::collisionDebugEnabled() {
        return ::core::collisionDebugEnabled();
    }

    void Scene::addCollisionDebugMesh(render::Mesh&& mesh, physics::BodyId bodyId, bool moving) const {
        g_debugShapes.push_back({std::move(mesh), bodyId, moving});
    }

    void Scene::addCollisionDebugBox(const math::Vector3& halfExtents, physics::BodyId bodyId,
                                     bool moving) const {
        if (!m_renderer) return;
        auto bg = boxGeometry(halfExtents);
        auto bt = boxTopology();
        g_debugShapes.push_back({m_renderer->createMesh(bg, bt), bodyId, moving});
    }

    void Scene::buildObject3DTree(GameObject &unit, const render::model::ModelAsset &model,
                                  std::unordered_map<uint32_t, SceneNode*>* sectionNodes) const {
        // SceneNode nodes and Model sections share one section-id space; a Model is
        // itself an SceneNode node in the hierarchy, so both must populate the tree.
        std::unordered_map<uint32_t, std::unique_ptr<SceneNode>> owned;
        std::unordered_map<uint32_t, SceneNode*> nodeOf;
        std::unordered_map<uint32_t, uint32_t> parentOf;

        auto placeNode = [&](uint32_t sectionId, const render::model::Object3DData &o,
                             std::unique_ptr<SceneNode> obj) {
            nodeOf[sectionId] = obj.get();
            parentOf[sectionId] = o.parentId;
            if (sectionNodes) (*sectionNodes)[sectionId] = obj.get();
            owned[sectionId] = std::move(obj);
        };

        auto nodeTransform = [](const render::model::Object3DData &o) {
            auto &t = o.transform;
            return std::pair{
                math::Vector3(o.position[0], o.position[1], o.position[2]),
                math::Quaternion(
                    math::Vector3(t[0], t[1], t[2]).normalize(),
                    math::Vector3(t[4], t[5], t[6]).normalize(),
                    math::Vector3(t[8], t[9], t[10]).normalize())
            };
        };

        auto makeNode = [&](uint32_t sectionId, const render::model::Object3DData &o) {
            auto [pos, rot] = nodeTransform(o);
            placeNode(sectionId, o, std::make_unique<SceneNode>(Idstring(o.hashName), pos, rot));
        };

        for (auto &[sectionId, objData]: model.objects) makeNode(sectionId, objData);
        for (auto &[sectionId, modelSection]: model.models) makeNode(sectionId, modelSection.object3d);

        // Light sections are nodes too — a Light IS a SceneNode. They must join the same
        // tree (and the same section-id space) as every other node, or script that looks a light
        // up by name finds nothing. Unit:get_objects_by_type("light") answers from the list built
        // here; before lights existed as nodes it could only ever return an empty list, which hung
        // MenuSceneManager:_change_workbench_room_lights in a `while` that waits for five of them.
        for (auto &[sectionId, lightData]: model.lights) {
            auto [pos, rot] = nodeTransform(lightData.object3d);
            auto light = std::make_unique<world::Light>(Idstring(lightData.object3d.hashName), pos, rot);
            light->setEnable(lightData.enable);
            light->setType(lightData.kind == 2 ? world::Light::Type::Spot
                                               : world::Light::Type::Omni);
            light->setColor(math::Vector3(lightData.color[0], lightData.color[1],
                                          lightData.color[2]));
            light->setMultiplier(lightData.multiplier);
            light->setNearRange(lightData.nearRange);
            light->setFarRange(lightData.farRange);
            // Radians on disk, degrees in the script API (Lua passes 45, 25, 60, ...).
            constexpr float kRadToDeg = 57.2957795f;
            light->setSpotAngleStart(lightData.spotAngleStart * kRadToDeg);
            light->setSpotAngleEnd(lightData.spotAngleEnd * kRadToDeg);
            unit.addLight(light.get());
            placeNode(sectionId, lightData.object3d, std::move(light));
        }

        // A light section whose payload does not consume the section means the layout is wrong for
        // that file — the check that verified the format in the first place, kept as a guard for
        // assets we have not seen. Silent on healthy models.
        for (auto &[sectionId, lightData]: model.lights) {
            if (lightData.trailingBytes == 0) continue;
            static int reported = 0;
            if (reported++ >= 10) break;
            std::printf("[light] '%s': section for '%s' has %u byte(s) left after the light "
                        "payload — the layout does not fit this file\n",
                        unit.getName().tostring().c_str(),
                        Idstring(lightData.object3d.hashName).tostring().c_str(),
                        lightData.trailingBytes);
        }

        // Link parents by raw pointer so attach order does not matter: a node moved
        // into its parent's children is still reachable for its own children to attach.
        // The hierarchy is required: composing it matches the original (the original engine,
        // world = local x parentWorld), and cutting it — wholesale or for geometry nodes only —
        // collapses the level, since these nodes carry offsets of tens of metres.
        for (auto &[sectionId, parentId]: parentOf) {
            if (parentId != 0 && nodeOf.count(parentId))
                nodeOf[parentId]->addChild(std::move(owned[sectionId]));
        }

        for (auto &owning: owned | std::views::values) {
            if (!owning) continue;
            SceneNode* root = owning.get();
            unit.addChild(std::move(owning));
            unit.addModelRoot(root);   // top-level SceneNode roots owned by the unit
        }
    }

    namespace {
        void configureSceneAssetLight(world::Light& light, const SceneAssetLight& desc) {
            light.setEnable(desc.enabled);
            switch (desc.kind) {
                case SceneAssetLightKind::Omni:
                    light.setType(world::Light::Type::Omni);
                    break;
                case SceneAssetLightKind::Directional:
                    light.setType(world::Light::Type::Directional);
                    break;
                case SceneAssetLightKind::ClippedOmni:
                    light.setType(world::Light::Type::ClippedOmni);
                    break;
                case SceneAssetLightKind::AmbientCube:
                    light.setType(world::Light::Type::AmbientCube);
                    break;
                case SceneAssetLightKind::Spot:
                    light.setType(world::Light::Type::Spot);
                    break;
            }
            light.setColor(desc.color);
            light.setMultiplier(desc.multiplier);
            light.setNearRange(desc.nearRange);
            light.setFarRange(desc.farRange);
            light.setSpotAngleStart(desc.spotAngleStartDeg);
            light.setSpotAngleEnd(desc.spotAngleEndDeg);
            light.setSpecular(desc.specular);
            light.setShadowCaster(desc.shadowCaster);
        }

        const SceneAssetMesh* findSceneAssetMeshByNode(const SceneAssetEntity& entity,
                                                       const Idstring& geometryNode) {
            if (geometryNode.raw_hash() != 0) {
                for (const auto& mesh : entity.meshes) {
                    if (mesh.node.raw_hash() == geometryNode.raw_hash()) return &mesh;
                }
            }
            return entity.meshes.empty() ? nullptr : &entity.meshes.front();
        }

        render::Matrix4x4 matrix4x4FromArray(const std::array<float, 16>& values) {
            render::Matrix4x4 out{};
            for (size_t i = 0; i < 16; ++i) out.m[i] = values[i];
            return out;
        }

        void copyGeometryToModel(const SceneAssetGeometry& src, render::model::GeometryData& dst,
                                 const math::Vector3& scale = {1.f, 1.f, 1.f}) {
            dst.vertexCount = src.vertexCount != 0 ? src.vertexCount
                                                   : static_cast<uint32_t>(src.positions.size());
            dst.positions.reserve(src.positions.size());
            for (const auto& p : src.positions)
                dst.positions.push_back(math::Vector3(p.x * scale.x, p.y * scale.y,
                                                      p.z * scale.z));
            dst.normals = src.normals;
            dst.uvs = src.uvs;
            dst.uv1 = src.uv1;
            dst.colors = src.colors;
            dst.binormals = src.binormals;
            dst.tangents = src.tangents;
            dst.blendIndices = src.blendIndices;
            dst.blendWeights = src.blendWeights;
            dst.hasBones = src.hasBones;
        }
    }

    std::vector<GameObject*> Scene::applySceneAsset(
            const SceneAsset& asset, bool registerObjectTrees,
            std::unordered_map<uint32_t, GameObject*>* outLocalIds) const {
        std::vector<GameObject*> applied;
        applied.reserve(asset.entities.size());
        for (const auto& entity : asset.entities) {
            // Only entities that actually carry a SceneNode tree register into Scene::getObject()
            // space; scene-level section entities are standalone meshes like the legacy loader.
            const bool registerTree = registerObjectTrees && !entity.nodes.empty();
            if (GameObject* unit = applySceneAssetEntity(entity, asset, registerTree)) {
                applied.push_back(unit);
                if (outLocalIds && entity.localId != 0) (*outLocalIds)[entity.localId] = unit;
            }
        }
        return applied;
    }

    std::optional<SceneAsset> Scene::resolveSceneAsset(const std::string& path,
                                                       bool loadObjects) const {
        if (const auto* loader = SceneAssetLoaderRegistry::instance().findSceneAssetLoader()) {
            auto asset = loader->loadSceneAsset(*this, path, loadObjects);
            if (!asset) return std::nullopt;
            if (!asset->resolvedSource.valid()) {
                const char* extension = asset->kind == SceneAssetKind::Scene ? "scene"
                    : asset->kind == SceneAssetKind::Prefab ? "prefab" : "model";
                auto resolved = core::package::resolveActiveResource(path, extension, {});
                if (resolved.found()) asset->resolvedSource = resolved.identity;
            }
            return asset;
        }
        return std::nullopt;
    }

    GameObject* Scene::applySceneAssetEntity(const SceneAssetEntity& entity,
                                             const SceneAsset& asset,
                                             bool registerObjectTree) const {
        auto unit = std::make_shared<GameObject>(entity.rotation, entity.position, entity.id);
        unit->componentState().setCapability(world::ObjectCapability::CharacterBody,
                                             entity.hasCharacterExtension);
        world::objectMembership().applyInitialCategory(unit.get(), entity.categoryIndex());
        unit->setHasGraphics(entity.hasGraphics);
        if (asset.kind == SceneAssetKind::Unit && !entity.sourcePath.empty())
            unit->setModelPath(entity.sourcePath);

        // --- SceneNode hierarchy (plus Light nodes) ------------------------------------------
        const size_t nodeCount = entity.nodes.size();
        std::vector<SceneNode*> created(nodeCount, nullptr);
        std::vector<std::unique_ptr<SceneNode>> owned(nodeCount);
        std::vector<bool> lightBound(entity.lights.size(), false);
        std::unordered_map<uint64_t, SceneNode*> nodeByName;
        nodeByName.reserve(nodeCount + entity.lights.size());

        for (size_t i = 0; i < nodeCount; ++i) {
            const auto& desc = entity.nodes[i];
            size_t lightIndex = entity.lights.size();
            for (size_t li = 0; li < entity.lights.size(); ++li) {
                if (!lightBound[li] && entity.lights[li].node == desc.name) {
                    lightIndex = li;
                    break;
                }
            }
            if (lightIndex < entity.lights.size()) {
                auto light = std::make_unique<world::Light>(desc.name, desc.local.position,
                                                             desc.local.rotation);
                configureSceneAssetLight(*light, entity.lights[lightIndex]);
                unit->addLight(light.get());
                lightBound[lightIndex] = true;
                owned[i] = std::move(light);
            } else {
                owned[i] = std::make_unique<SceneNode>(desc.name, desc.local.position,
                                                       desc.local.rotation);
            }
            owned[i]->setVisible(desc.visible);
            created[i] = owned[i].get();
            nodeByName[desc.name.raw_hash()] = created[i];
            // TODO(scene-asset-migration): desc.local.scale is not stored by SceneNode yet.
        }

        auto hasParentCycle = [&](size_t index) {
            int32_t parent = entity.nodes[index].parentIndex;
            for (size_t guard = 0; guard < nodeCount; ++guard) {
                if (parent == static_cast<int32_t>(index)) return true;
                if (parent < 0 || static_cast<size_t>(parent) >= nodeCount) return false;
                parent = entity.nodes[static_cast<size_t>(parent)].parentIndex;
            }
            return true;
        };

        for (size_t i = 0; i < nodeCount; ++i) {
            if (!owned[i]) continue;
            const int32_t parentIndex = entity.nodes[i].parentIndex;
            if (parentIndex < 0 || static_cast<size_t>(parentIndex) >= nodeCount) continue;
            SceneNode* parent = created[static_cast<size_t>(parentIndex)];
            if (!parent || parent == owned[i].get() || hasParentCycle(i)) continue;
            parent->addChild(std::move(owned[i]));
        }
        for (size_t i = 0; i < nodeCount; ++i) {
            if (!owned[i]) continue;
            SceneNode* root = owned[i].get();
            unit->addChild(std::move(owned[i]));
            unit->addModelRoot(root);
        }

        // Lights whose node was not declared in `nodes` still become root nodes of the unit.
        for (size_t li = 0; li < entity.lights.size(); ++li) {
            if (lightBound[li]) continue;
            const auto& desc = entity.lights[li];
            auto light = std::make_unique<world::Light>(desc.node, math::Vector3(),
                                                         math::Quaternion());
            configureSceneAssetLight(*light, desc);
            unit->addLight(light.get());
            SceneNode* root = light.get();
            nodeByName[desc.node.raw_hash()] = root;
            unit->addChild(std::move(light));
            unit->addModelRoot(root);
        }

        if (!entity.skeletonBones.empty()) {
            std::vector<render::Bone> bones;
            bones.reserve(entity.skeletonBones.size());
            for (const auto& desc : entity.skeletonBones) {
                render::Bone bone;
                bone.parentIndex = desc.parentIndex;
                bone.nameHash = desc.name.raw_hash();
                for (size_t i = 0; i < 16; ++i)
                    bone.localTransform[i] = desc.localTransform[i];
                bones.push_back(bone);
            }
            unit->setSkeletonBones(std::move(bones));
        }

        if (!entity.orientationNode.empty()) {
            unit->setOrientationObject(Idstring(entity.orientationNode).raw_hash());
            if (SceneNode* oo = unit->orientationObject(); oo && oo != unit.get()) {
                const math::Quaternion rootRot = unit->getRotation();
                const math::Quaternion rel = rootRot.inverse() * oo->getRotation();
                unit->SceneNode::setRotation(rootRot * rel.inverse());
                const math::Vector3 delta = oo->getPosition() - unit->getPosition();
                unit->SceneNode::setPosition(unit->getPosition() - delta);
            }
        }

        if (!entity.animationDef.empty())
            unit->setAnimationDef(Idstring(entity.animationDef).raw_hash());

        // Named graphic/animation groups. The legacy unit loader only installs these when the
        // asset declares at least one <animation_group>; keep that scope so behavior matches.
        if (!entity.animationGroups.empty()) {
            if (!entity.objectAnimations.empty()) {
                std::unordered_map<uint64_t, std::vector<uint64_t>> animGroups;
                std::vector<uint64_t> animGroupOrder;
                animGroupOrder.reserve(entity.animationGroups.size());
                for (const auto& grp : entity.animationGroups) {
                    std::vector<uint64_t> members;
                    members.reserve(grp.nodes.size());
                    for (const auto& n : grp.nodes) members.push_back(n.raw_hash());
                    const uint64_t hash = grp.name.raw_hash();
                    animGroups[hash] = std::move(members);
                    animGroupOrder.push_back(hash);
                }
                std::unordered_map<uint64_t, GameObject::UnitObjectAnim> objectAnims;
                for (const auto& desc : entity.objectAnimations) {
                    if (desc.position.positionKeys.empty() && desc.rotation.rotationKeys.empty())
                        continue;
                    GameObject::UnitObjectAnim anim;
                    anim.pos = desc.position;
                    anim.rot = desc.rotation;
                    objectAnims[desc.node.raw_hash()] = std::move(anim);
                }
                if (!objectAnims.empty())
                    unit->setAnimGroups(std::move(animGroups), std::move(objectAnims),
                                        std::move(animGroupOrder));
            }
            if (!entity.graphicGroups.empty()) {
                std::unordered_map<uint64_t, std::vector<uint64_t>> graphicGroups;
                std::unordered_set<uint64_t> activeGraphicGroups;
                for (const auto& grp : entity.graphicGroups) {
                    std::vector<uint64_t> members;
                    members.reserve(grp.nodes.size());
                    for (const auto& n : grp.nodes) members.push_back(n.raw_hash());
                    const uint64_t hash = grp.name.raw_hash();
                    if (grp.enabled) activeGraphicGroups.insert(hash);
                    graphicGroups[hash] = std::move(members);
                }
                unit->setGraphicGroups(std::move(graphicGroups), std::move(activeGraphicGroups));
            }
        }

        if (!entity.animationStateMachine.empty())
            unit->animStateMachine().setFileScope(Idstring(entity.animationStateMachine).raw_hash());

        // --- Meshes ---------------------------------------------------------------------------
        const core::package::ResourceResolveContext sceneContext =
            asset.resolvedSource.valid()
                ? core::package::ResourceResolveContext::from(asset.resolvedSource)
                : core::package::ResourceResolveContext{};
        for (const auto& mesh : entity.meshes) {
            SceneNode* node = nullptr;
            if (const auto it = nodeByName.find(mesh.node.raw_hash()); it != nodeByName.end())
                node = it->second;
            if (!mesh.enabled) {
                if (node) node->setVisible(false);
                else continue;
            }
            // Resolve a resource-path mesh through the neutral model-asset seam when the
            // descriptor does not embed inline geometry (for example built C# model assets).
            SceneAssetGeometry effectiveGeometry = mesh.geometry;
            SceneAssetTopology effectiveTopology = mesh.topology;
            std::vector<SceneAssetRenderAtom> effectiveRenderAtoms = mesh.renderAtoms;
            core::package::ResourceResolveContext meshContext = sceneContext;
            if ((effectiveGeometry.positions.empty() || effectiveTopology.faces.empty()) &&
                !mesh.resource.empty()) {
                auto resolved = render::model::resolveModelAssetWithSource(
                    mesh.resource, "model", sceneContext);
                if (resolved && resolved->source.valid())
                    meshContext = core::package::ResourceResolveContext::from(resolved->source);
                if (resolved) {
                    const auto& resolvedModel = resolved->asset;
                    const render::model::ModelSectionData* resolvedSection = nullptr;
                    if (const auto sit = resolvedModel.models.find(mesh.sectionIndex);
                        sit != resolvedModel.models.end()) {
                        resolvedSection = &sit->second;
                    } else if (!resolvedModel.models.empty()) {
                        resolvedSection = &resolvedModel.models.begin()->second;
                    }
                    const render::model::GeometryData* resolvedGeometry = nullptr;
                    const render::model::TopologyData* resolvedTopology = nullptr;
                    if (resolvedSection) {
                        if (const auto pit = resolvedModel.passthroughs.find(
                                resolvedSection->passthroughGPId);
                            pit != resolvedModel.passthroughs.end()) {
                            const auto git = resolvedModel.geometries.find(pit->second.geometryId);
                            const auto tit = resolvedModel.topologies.find(pit->second.topologyId);
                            if (git != resolvedModel.geometries.end() &&
                                tit != resolvedModel.topologies.end()) {
                                resolvedGeometry = &git->second;
                                resolvedTopology = &tit->second;
                            }
                        }
                    } else if (!resolvedModel.geometries.empty() &&
                               !resolvedModel.topologies.empty()) {
                        resolvedGeometry = &resolvedModel.geometries.begin()->second;
                        resolvedTopology = &resolvedModel.topologies.begin()->second;
                    }
                    if (resolvedGeometry && resolvedTopology) {
                        effectiveGeometry.vertexCount = resolvedGeometry->vertexCount;
                        effectiveGeometry.positions = resolvedGeometry->positions;
                        effectiveGeometry.normals = resolvedGeometry->normals;
                        effectiveGeometry.uvs = resolvedGeometry->uvs;
                        effectiveGeometry.uv1 = resolvedGeometry->uv1;
                        effectiveGeometry.colors = resolvedGeometry->colors;
                        effectiveGeometry.binormals = resolvedGeometry->binormals;
                        effectiveGeometry.tangents = resolvedGeometry->tangents;
                        effectiveGeometry.blendIndices = resolvedGeometry->blendIndices;
                        effectiveGeometry.blendWeights = resolvedGeometry->blendWeights;
                        effectiveGeometry.hasBones = resolvedGeometry->hasBones;
                        effectiveTopology.faces.clear();
                        effectiveTopology.faces.reserve(resolvedTopology->faces.size());
                        for (const auto& f : resolvedTopology->faces)
                            effectiveTopology.faces.push_back({f.a, f.b, f.c});
                        if (effectiveRenderAtoms.empty() && resolvedSection &&
                            !resolvedSection->renderAtoms.empty()) {
                            effectiveRenderAtoms.reserve(resolvedSection->renderAtoms.size());
                            for (const auto& atom : resolvedSection->renderAtoms) {
                                effectiveRenderAtoms.push_back(
                                    {atom.baseVertex, atom.triangleCount, atom.baseIndex,
                                     atom.geometrySliceLength, atom.materialId});
                            }
                        }
                    }
                }
            }
            if (effectiveGeometry.positions.empty() || effectiveTopology.faces.empty()) continue;

            render::model::GeometryData geometry;
            geometry.vertexCount = effectiveGeometry.vertexCount != 0
                                       ? effectiveGeometry.vertexCount
                                       : static_cast<uint32_t>(effectiveGeometry.positions.size());
            geometry.positions = effectiveGeometry.positions;
            geometry.normals = effectiveGeometry.normals;
            geometry.uvs = effectiveGeometry.uvs;
            geometry.uv1 = effectiveGeometry.uv1;
            geometry.colors = effectiveGeometry.colors;
            geometry.binormals = effectiveGeometry.binormals;
            geometry.tangents = effectiveGeometry.tangents;
            geometry.blendIndices = effectiveGeometry.blendIndices;
            geometry.blendWeights = effectiveGeometry.blendWeights;
            geometry.hasBones = effectiveGeometry.hasBones;

            render::model::TopologyData topology;
            topology.faces.reserve(effectiveTopology.faces.size());
            for (const auto& f : effectiveTopology.faces)
                topology.faces.push_back({f.a, f.b, f.c});

            render::model::ModelAsset model;
            render::model::ModelSectionData section;
            constexpr uint32_t kPassthroughId = 1u;
            model.passthroughs[kPassthroughId] =
                render::model::PassthroughGPData{kPassthroughId, kPassthroughId};
            model.geometries.emplace(kPassthroughId, std::move(geometry));
            model.topologies.emplace(kPassthroughId, std::move(topology));
            section.passthroughGPId = kPassthroughId;
            if (!effectiveRenderAtoms.empty()) {
                section.renderAtoms.reserve(effectiveRenderAtoms.size());
                for (const auto& ra : effectiveRenderAtoms) {
                    render::model::RenderAtom out;
                    out.baseVertex = ra.baseVertex;
                    out.triangleCount = ra.triangleCount;
                    out.baseIndex = ra.baseIndex;
                    out.geometrySliceLength = ra.geometrySliceLength;
                    out.materialId = ra.materialId;
                    section.renderAtoms.push_back(out);
                }
            } else {
                render::model::RenderAtom wholeMesh;
                wholeMesh.baseVertex = 0;
                wholeMesh.triangleCount = static_cast<uint32_t>(effectiveTopology.faces.size());
                wholeMesh.baseIndex = 0;
                wholeMesh.geometrySliceLength = 0;
                wholeMesh.materialId = 0;
                section.renderAtoms.push_back(wholeMesh);
            }

            // Per-atom materials: resource paths resolve through the neutral material provider
            // first, otherwise the descriptor's inline entries are used at the same index.
            std::vector<SceneAssetMaterial> effectiveAtomMaterials;
            std::vector<core::package::ResourceResolveContext> effectiveMaterialContexts;
            const size_t atomMaterialCount =
                std::max(mesh.atomMaterials.size(), mesh.materialResources.size());
            effectiveAtomMaterials.reserve(atomMaterialCount);
            effectiveMaterialContexts.reserve(atomMaterialCount);
            for (size_t i = 0; i < atomMaterialCount; ++i) {
                std::optional<core::ResolvedMaterialAsset> resolved;
                if (i < mesh.materialResources.size() && !mesh.materialResources[i].empty()) {
                    resolved = resolveMaterialAssetWithSource(
                        mesh.materialResources[i], "material", meshContext);
                }
                core::package::ResourceResolveContext materialContext = meshContext;
                if (resolved) {
                    if (resolved->source.valid())
                        materialContext = core::package::ResourceResolveContext::from(resolved->source);
                    effectiveAtomMaterials.push_back(std::move(resolved->asset));
                } else if (i < mesh.atomMaterials.size()) {
                    effectiveAtomMaterials.push_back(mesh.atomMaterials[i]);
                    if (mesh.atomMaterials[i].resolvedSource.valid())
                        materialContext = core::package::ResourceResolveContext::from(
                            mesh.atomMaterials[i].resolvedSource);
                } else {
                    effectiveAtomMaterials.emplace_back(); // preserve slot index for later atoms
                }
                effectiveMaterialContexts.push_back(std::move(materialContext));
            }

            std::vector<MeshInstance::AtomMaterial> atomMaterials;
            atomMaterials.reserve(effectiveAtomMaterials.size());
            for (size_t i = 0; i < effectiveAtomMaterials.size(); ++i) {
                const auto& am = effectiveAtomMaterials[i];
                const auto& materialContext = effectiveMaterialContexts[i];
                MeshInstance::AtomMaterial out;
                out.templateHash = am.templateHash;
                out.shader = am.shader;
                out.flags = am.flags;
                out.params = am.params;
                out.textures = am.textures;
                out.intensity = am.intensity;
                out.alphaRef = am.alphaRef;
                out.colorPass = am.colorPass;
                out.materialNameHash = am.name.raw_hash();
                out.dependencyContext = materialContext;
                out.textureSources.reserve(am.textures.size());
                for (const auto& [textureName, path] : am.textures) {
                    core::package::ResourceIdentity identity;
                    if (!path.empty()) {
                        if (m_renderer) {
                            identity = m_renderer->ensureTexture(path, materialContext);
                        } else if (auto resolved = core::package::resolveActiveResource(
                                       path, "texture", materialContext);
                                   resolved.found()) {
                            identity = resolved.identity;
                        }
                    }
                    out.textureSources.emplace_back(textureName, std::move(identity));
                }
                atomMaterials.push_back(std::move(out));
            }

            if (!addMeshToUnit(*unit, model, section, mesh.local.position, mesh.local.rotation,
                               mesh.local.scale, std::move(atomMaterials), nullptr))
                continue;

            auto& mi = unit->getMeshes().back();
            if (node) {
                if (mesh.linkNode) mi.node = node;
                node->setLocalBounds(mi.boundsMin, mi.boundsMax);
            }
            mi.inGraphics = entity.hasGraphics;
            mi.shadowCaster = mesh.shadowCaster;
            mi.lodGroup = mesh.lodGroup;
            mi.lodIndex = mesh.lodIndex;
            mi.lodMaxDistance = mesh.maxDistance;
            if (mesh.skin.active) {
                mi.inverseBindPoses.reserve(mesh.skin.inverseBindPoses.size());
                for (const auto& pose : mesh.skin.inverseBindPoses)
                    mi.inverseBindPoses.push_back(matrix4x4FromArray(pose));
                mi.globalSkinTransform = matrix4x4FromArray(mesh.skin.globalSkinTransform);
                mi.boneMappings = mesh.skin.boneMappings;
                mi.skinBlend = mesh.skin.skinBlend;
                mi.boneNodes.assign(mesh.skin.boneNodes.size(), nullptr);
                for (size_t b = 0; b < mesh.skin.boneNodes.size(); ++b) {
                    const uint64_t boneHash = mesh.skin.boneNodes[b].raw_hash();
                    if (boneHash == 0) continue;
                    if (const auto it = nodeByName.find(boneHash); it != nodeByName.end())
                        mi.boneNodes[b] = it->second;
                }
                if (mesh.skin.rootBoneNode.raw_hash() != 0) {
                    if (const auto rit = nodeByName.find(mesh.skin.rootBoneNode.raw_hash());
                        rit != nodeByName.end()) {
                        mi.rootBoneNode = rit->second;
                        const auto uP0 = unit->getPosition();
                        const auto invU0 = unit->getRotation().inverse();
                        const auto p0 = invU0.rotate(mi.rootBoneNode->getPosition() - uP0);
                        const auto r0 = invU0 * mi.rootBoneNode->getRotation();
                        const auto x0 = r0.xAxis(), y0 = r0.yAxis(), z0 = r0.zAxis();
                        mi.rootBoneBindLocal = render::Matrix4x4::fromAxes(
                            x0.x, x0.y, x0.z, y0.x, y0.y, y0.z,
                            z0.x, z0.y, z0.z, p0.x, p0.y, p0.z);
                    }
                }
            }
        }

        if (entity.visualSuppressed) unit->getMeshes().clear();

        // --- Static/runtime colliders via PhysicsWorld ---------------------------------------
        if (!entity.colliders.empty()) {
            auto& phys = physics::PhysicsWorld::instance();
            auto nodeByHash = [&](const Idstring& id) -> SceneNode* {
                const auto it = nodeByName.find(id.raw_hash());
                return it != nodeByName.end() ? it->second : nullptr;
            };
            const uint64_t ownerUnit = static_cast<uint64_t>(static_cast<uint32_t>(unit->id())) + 1ull;
            for (const auto& collider : entity.colliders) {
                const std::string bodyName = collider.name.s();
                SceneNode* refNode = nodeByHash(collider.attachNode);
                const bool hasAttach = collider.hasAttachNode || refNode != nullptr;
                const uint64_t attachNodeHash = hasAttach ? collider.attachNode.raw_hash() : 0;
                const math::Vector3 refPos = refNode ? refNode->getPosition() : unit->getPosition();
                const math::Quaternion refRot = refNode ? refNode->getRotation() : unit->getRotation();
                const physics::MotionType motion = collider.keyframed
                                                       ? physics::MotionType::Kinematic
                                                       : collider.dynamic
                                                             ? physics::MotionType::Dynamic
                                                             : physics::MotionType::Static;
                const physics::Layer layer =
                    (motion == physics::MotionType::Dynamic || !collider.collidesWithMover)
                        ? physics::Layer::Moving
                        : physics::Layer::NonMoving;

                const size_t shapeCount = std::max<size_t>(1, collider.shapes.size());
                for (size_t si = 0; si < shapeCount; ++si) {
                    const SceneAssetColliderShapeDesc* shape =
                        collider.shapes.empty() ? nullptr : &collider.shapes[si];
                    SceneNode* shapeNode = (shape && shape->geometryNode.raw_hash() != 0)
                                               ? nodeByHash(shape->geometryNode)
                                               : nullptr;
                    const math::Vector3 basePos = shapeNode ? shapeNode->getPosition() : refPos;
                    const math::Quaternion baseRot = shapeNode ? shapeNode->getRotation() : refRot;
                    math::Vector3 physPos = basePos;
                    math::Quaternion physRot = baseRot;
                    physics::BodyId bodyId = physics::INVALID_BODY;
                    bool meshShapeCreated = false;

                    if (phys.ready() && shape && !collider.editorOnly &&
                        shape->shape != SceneAssetColliderShape::Unsupported) {
                        const math::Vector3 shapePos = basePos + baseRot.rotate(shape->center);
                        const math::Quaternion shapeRot = baseRot * shape->rotation;
                        physPos = shapePos;
                        physRot = shapeRot;
                        switch (shape->shape) {
                            case SceneAssetColliderShape::Box:
                                bodyId = phys.createBox(shape->halfExtents, shapePos, shapeRot,
                                                        motion, layer, collider.isTrigger);
                                break;
                            case SceneAssetColliderShape::Sphere: {
                                const float radius = shape->radius > 0.f
                                                         ? shape->radius
                                                         : std::max(shape->halfExtents.x,
                                                                    std::max(shape->halfExtents.y,
                                                                             shape->halfExtents.z));
                                bodyId = phys.createSphere(radius, shapePos, shapeRot, motion, layer,
                                                           collider.isTrigger);
                                break;
                            }
                            case SceneAssetColliderShape::Capsule:
                                bodyId = phys.createCapsule(shape->radius, shape->halfHeight,
                                                            shapePos, shapeRot, motion, layer,
                                                            collider.isTrigger);
                                break;
                            case SceneAssetColliderShape::TriangleMesh:
                            case SceneAssetColliderShape::ConvexHull: {
                                const SceneAssetGeometry* geom = nullptr;
                                const SceneAssetTopology* topo = nullptr;
                                math::Vector3 scale = shape->geometryScale;
                                if (!shape->geometry.positions.empty() &&
                                    !shape->topology.faces.empty()) {
                                    geom = &shape->geometry;
                                    topo = &shape->topology;
                                } else {
                                    const SceneAssetMesh* geomMesh =
                                        findSceneAssetMeshByNode(entity, shape->geometryNode);
                                    if (geomMesh && !geomMesh->geometry.positions.empty() &&
                                        !geomMesh->topology.faces.empty()) {
                                        geom = &geomMesh->geometry;
                                        topo = &geomMesh->topology;
                                        scale = geomMesh->local.scale;
                                    }
                                }
                                if (geom && topo) {
                                    std::vector<float> verts;
                                    verts.reserve(geom->positions.size() * 3);
                                    for (const auto& p : geom->positions) {
                                        verts.push_back(p.x * scale.x);
                                        verts.push_back(p.y * scale.y);
                                        verts.push_back(p.z * scale.z);
                                    }
                                    std::vector<uint32_t> indices;
                                    indices.reserve(topo->faces.size() * 3);
                                    for (const auto& f : topo->faces) {
                                        indices.push_back(f.a);
                                        indices.push_back(f.b);
                                        indices.push_back(f.c);
                                    }
                                    physPos = basePos;
                                    physRot = baseRot;
                                    if (shape->shape == SceneAssetColliderShape::ConvexHull) {
                                        bodyId = phys.createConvexHullBody(
                                            verts.data(), geom->positions.size(),
                                            basePos, baseRot, motion, layer, collider.isTrigger);
                                    } else {
                                        bodyId = phys.createMeshBody(
                                            verts.data(), geom->positions.size(),
                                            indices.data(), indices.size(), basePos, baseRot, layer,
                                            collider.isTrigger);
                                    }
                                    if (bodyId != physics::INVALID_BODY) meshShapeCreated = true;
                                    if (Scene::collisionDebugEnabled() && m_renderer &&
                                        bodyId != physics::INVALID_BODY) {
                                        render::model::GeometryData gd;
                                        copyGeometryToModel(*geom, gd, scale);
                                        render::model::TopologyData td;
                                        td.faces.reserve(topo->faces.size());
                                        for (const auto& f : topo->faces)
                                            td.faces.push_back({f.a, f.b, f.c});
                                        addCollisionDebugMesh(m_renderer->createMesh(gd, td), bodyId,
                                                              layer == physics::Layer::Moving);
                                    }
                                }
                                break;
                            }
                            case SceneAssetColliderShape::FromMeshBounds: {
                                const SceneAssetMesh* geomMesh =
                                    findSceneAssetMeshByNode(entity, shape->geometryNode);
                                if (geomMesh && !geomMesh->geometry.positions.empty()) {
                                    const math::Vector3& scale = geomMesh->local.scale;
                                    math::Vector3 mn(1e9f, 1e9f, 1e9f);
                                    math::Vector3 mx(-1e9f, -1e9f, -1e9f);
                                    for (const auto& p : geomMesh->geometry.positions) {
                                        const math::Vector3 pScaled(p.x * scale.x, p.y * scale.y,
                                                                     p.z * scale.z);
                                        mn.x = std::min(mn.x, pScaled.x);
                                        mn.y = std::min(mn.y, pScaled.y);
                                        mn.z = std::min(mn.z, pScaled.z);
                                        mx.x = std::max(mx.x, pScaled.x);
                                        mx.y = std::max(mx.y, pScaled.y);
                                        mx.z = std::max(mx.z, pScaled.z);
                                    }
                                    const math::Vector3 center = (mn + mx) * 0.5f;
                                    const math::Vector3 half = (mx - mn) * 0.5f;
                                    const math::Vector3 boxPos = basePos + baseRot.rotate(center);
                                    bodyId = phys.createBox({std::max(half.x, 1.f),
                                                             std::max(half.y, 1.f),
                                                             std::max(half.z, 1.f)},
                                                            boxPos, shapeRot, motion, layer,
                                                            collider.isTrigger);
                                    physPos = boxPos;
                                }
                                break;
                            }
                            default:
                                break;
                        }
                        // A mesh/convex shape with no usable geometry falls back to the fitted
                        // primitive box, like the legacy loader.
                        if (bodyId == physics::INVALID_BODY &&
                            (shape->shape == SceneAssetColliderShape::TriangleMesh ||
                             shape->shape == SceneAssetColliderShape::ConvexHull)) {
                            const math::Vector3 boxPos = basePos + baseRot.rotate(shape->center);
                            physPos = boxPos;
                            physRot = baseRot;
                            bodyId = phys.createBox(shape->halfExtents, boxPos, baseRot,
                                                    motion, layer, collider.isTrigger);
                            if (Scene::collisionDebugEnabled() && m_renderer &&
                                bodyId != physics::INVALID_BODY)
                                addCollisionDebugBox(shape->halfExtents, bodyId,
                                                     layer == physics::Layer::Moving);
                        }
                    }

                    if (bodyId != physics::INVALID_BODY) {
                        if (!meshShapeCreated && shape &&
                            (shape->shape == SceneAssetColliderShape::Box ||
                             shape->shape == SceneAssetColliderShape::Sphere ||
                             shape->shape == SceneAssetColliderShape::Capsule) &&
                            Scene::collisionDebugEnabled() && m_renderer) {
                            addCollisionDebugBox(shape->halfExtents, bodyId,
                                                 layer == physics::Layer::Moving);
                        }
                        phys.setBodyCollisionFilter(
                            bodyId, makeBodyCollisionFilter(physicsSettings(),
                                                           collider.collisionClass,
                                                           entity.categoryIndex(),
                                                           collider.collisionGroup,
                                                           collider.collidesWithMask,
                                                           collider.hasCollisionGroups, ownerUnit));
                        if (!collider.enabled) phys.setBodyEnabled(bodyId, false);
                        if (collider.noCollision) phys.setBodyCollisionResponse(bodyId, false);
                        if (!collider.collidesWithMover) phys.setBodyMoverCollision(bodyId, false);
                        const float shapeMass = shape ? shape->mass : 0.f;
                        if (shapeMass > 0.f) phys.setBodyMass(bodyId, shapeMass);
                        {
                            const auto& defaults = physicsSettings().defaults;
                            phys.setBodyMaterial(
                                bodyId,
                                collider.friction >= 0.f ? collider.friction : defaults.friction,
                                collider.restitution >= 0.f ? collider.restitution
                                                            : defaults.restitution,
                                collider.linearDamping >= 0.f ? collider.linearDamping
                                                              : defaults.linearDamping,
                                collider.angularDamping >= 0.f ? collider.angularDamping
                                                               : defaults.angularDamping);
                        }
                        if (collider.moverCallback) {
                            // Callback movers resolve penetration themselves; the body must not be
                            // pushed, carried or treated as a mover-force target.
                            phys.setBodyMoverDepenetrationEnabled(bodyId, false);
                            phys.setBodyTakesMoverForce(bodyId, false);
                            phys.setBodyGivesStandingVelocity(bodyId, false);
                            phys.setBodyMoverContactForce(bodyId, false);
                        } else {
                            if (collider.givesStandingVelocity)
                                phys.setBodyGivesStandingVelocity(bodyId, true);
                            if (collider.pushedByMover)
                                phys.setBodyTakesMoverForce(bodyId, true);
                            if (collider.takesMoverForce)
                                phys.setBodyMoverContactForce(bodyId, true);
                            if (collider.kickVelocity > 0.f)
                                phys.setBodyMoverKickVelocity(bodyId, collider.kickVelocity);
                        }
                    }

                    unit->addPhysicsBody(collider.name.raw_hash(), bodyName, bodyId,
                                         attachNodeHash, collider.keyframed);
                    auto& body = unit->physicsBodies().back();
                    body.enabled = collider.enabled;
                    world::physicsMetadata().applyCollider(*unit, bodyId, collider);
                    if (bodyId != physics::INVALID_BODY) {
                        if (hasAttach)
                            unit->setBodyAttachOffset(bodyId, physPos, physRot);
                        unit->setBodyUnitLocal(bodyId, physPos, physRot);
                    }
                }
            }
        }

        // --- Joint definitions ---------------------------------------------------------------
        for (const auto& desc : entity.constraints) {
            if (desc.type.empty() || desc.name.s().empty()) continue;
            const uint64_t hash = desc.name.raw_hash();
            world::physicsMetadata().addConstraint(*unit, desc);
            unit->addConstraint(hash);
            if (desc.enabled) unit->enableConstraint(hash);
        }

        if (asset.kind == SceneAssetKind::Unit) {
            notifyAssetData(entity.id, entity.sequenceManagerResource,
                            entity.materialConfigResource);
            notifyAssetResourceLoaded(Idstring("unit"), entity.id);
        }

        if (registerObjectTree) {
            for (const auto& child : unit->children())
                registerObject3DTree(child.get());
        }

        addGameObject(unit);
        return unit.get();
    }

    void Scene::registerObject3DTree(SceneNode* obj) const {
        if (!obj) return;
        m_objects[obj->getName().raw_hash()] = obj;
        for (auto& child : obj->children())
            registerObject3DTree(child.get());
    }

    SceneNode* Scene::getObject(const Idstring& id) const {
        auto it = m_objects.find(id.raw_hash());
        if (it != m_objects.end()) {
            return it->second;
        }
        return nullptr;
    }

    GameObject* Scene::findGameObjectByBody(physics::BodyId bodyId) const {
        if (bodyId == physics::INVALID_BODY) return nullptr;
        GameObject* unit = GameObject::byBody(bodyId);
        if (!unit || unit->isDead() || !GameObject::isLive(unit)) return nullptr;
        return unit;
    }

    Scene::Scene() : m_units(std::make_unique<manager::UnitManager>()) {
    }

    void Scene::init(render::DiligentRenderer *renderer) {
        m_renderer = renderer;
        // Wire the scripted TextureCache to the renderer's load-once decode so
        // retrieve/request warm the same TextureManager the renderer samples.
        render::manager::TextureCache::instance()->setLoader(
            [this](const std::string &path) {
                if (m_renderer) m_renderer->loadTexture(path);
            });
    }

    render::manager::EffectManager &Scene::effectManager() {
        return m_effectManager;
    }

    GameObject *Scene::spawnUnit(Idstring hash, math::Vector3 position, math::Quaternion rotation) const {
        if (const auto* loader = SceneAssetLoaderRegistry::instance().findUnitAssetLoader()) {
            if (auto asset = loader->loadUnitAsset(*this, hash, position, rotation)) {
                if (!asset->entities.empty())
                    return applySceneAssetEntity(asset->entities.front(), *asset, false);
                // A descriptor callback may legitimately describe an empty placeholder unit.
                auto unit = std::make_shared<GameObject>(rotation, position, hash);
                m_units->addUnit(unit);
                return unit.get();
            }
        }
        // Neutral fallback: runtimes without a scene-asset loader (or a declining descriptor
        // loader) can still create an empty object.
        auto unit = std::make_shared<GameObject>(rotation, position, hash);
        m_units->addUnit(unit);
        return unit.get();
    }

    GameObject *Scene::spawnAsset(Idstring id, math::Vector3 position, math::Quaternion rotation) const {
        const auto* loader = SceneAssetLoaderRegistry::instance().findAssetLoader(*this, id);
        if (!loader) return nullptr;
        if (loader->spawnAsset) {
            auto* unit = loader->spawnAsset(*this, id, position, rotation);
            return unit && !unit->isDead() ? unit : nullptr;
        }
        if (loader->loadUnitAsset) {
            if (auto asset = loader->loadUnitAsset(*this, id, position, rotation)) {
                if (!asset->entities.empty())
                    return applySceneAssetEntity(asset->entities.front(), *asset, false);
                // A descriptor callback may legitimately describe an empty placeholder unit.
                auto unit = std::make_shared<GameObject>(rotation, position, id);
                m_units->addUnit(unit);
                return unit.get();
            }
        }
        return nullptr;
    }

    GameObject* Scene::spawnAsset(const std::string& path, math::Vector3 position,
                                  math::Quaternion rotation) const {
        if (path.empty()) return nullptr;
        if (const auto* pathLoader =
                SceneAssetLoaderRegistry::instance().findPathUnitAssetLoader()) {
            if (auto asset = (*pathLoader)(*this, path, position, rotation)) {
                if (!asset->resolvedSource.valid()) {
                    const char* extension = asset->kind == SceneAssetKind::Scene ? "scene"
                        : asset->kind == SceneAssetKind::Prefab ? "prefab" : "model";
                    auto resolved = core::package::resolveActiveResource(path, extension, {});
                    if (resolved.found()) asset->resolvedSource = resolved.identity;
                }
                if (!asset->entities.empty())
                    return applySceneAssetEntity(asset->entities.front(), *asset, false);
                auto unit = std::make_shared<GameObject>(rotation, position, Idstring(path));
                m_units->addUnit(unit);
                return unit.get();
            }
        }
        // Explicit URIs must not be hashed as legacy paths: a missing resource is a
        // controlled miss, not a lookup of the full URI string.
        if (core::package::hasMountScheme(path)) return nullptr;
        return spawnAsset(Idstring(path), position, rotation);
    }

    void Scene::applyMaterialOverride(GameObject& unit, uint64_t overridePathHash) const {
        if (overridePathHash == 0 || unit.lastMaterialOverride() == overridePathHash) return;
        const auto matByName = parseMaterialConfig(overridePathHash);
        if (matByName.empty()) return;
        unit.setLastMaterialOverride(overridePathHash);
        for (auto& mi : unit.getMeshes()) {
            for (auto& am : mi.atomMaterials) {
                const auto it = matByName.find(am.materialNameHash);
                if (it == matByName.end()) continue;
                am.templateHash = it->second.templateHash;
                am.shader = it->second.shader;
                am.flags = it->second.flags;
                am.params = it->second.params;
                am.textures = it->second.textures;
                am.intensity = it->second.intensity;
                am.alphaRef = it->second.alphaRef;
                am.colorPass = it->second.colorPass;
                am.dependencyContext = core::package::ResourceResolveContext{};
                am.textureSources.clear();
                for (const auto& [textureName, path] : am.textures) {
                    core::package::ResourceIdentity identity;
                    if (!path.empty()) {
                        if (m_renderer) identity = m_renderer->ensureTexture(path, {});
                        else if (auto resolved = core::package::resolveActiveResource(
                                     path, "texture", {});
                                 resolved.found())
                            identity = resolved.identity;
                    }
                    am.textureSources.emplace_back(textureName, std::move(identity));
                }
            }
        }
    }

    void Scene::load(const std::string &path, bool b) const {
        if (const auto* loader = SceneAssetLoaderRegistry::instance().findSceneAssetLoader()) {
            if (auto asset = resolveSceneAsset(path, b)) {
                applySceneAsset(*asset, asset->kind == SceneAssetKind::Scene);
                return;
            }
            std::cerr << "[Scene] load: scene-asset loader declined '" << path << "'\n";
            return;
        }
        std::cerr << "[Scene] load: no scene-asset loader registered for '" << path << "'\n";
    }

    void Scene::deleteUnit(GameObject *unit) const {
        // Flip alive() now, not when the last holder lets go. Lua may still hold a strong reference
        // (units are handed over as shared_ptr so a recycled address can never resurrect a stale
        // one), and the original engine likewise answers alive() from a dead flag on the object
        // rather than from whether the memory is still there.
        if (!unit || unit->isDead()) return; // idempotent (membership policy sweep may race callbacks)
        unit->markDead();
        unit->prepareForLogicalDeletion();
        world::gameObjectLifecycle().notify(unit, world::GameObjectLifecycleEvent::LogicalDeletion);
        m_units->removeUnit(unit);
    }

    std::vector<std::shared_ptr<GameObject> > Scene::getUnits() const {
        return m_units->getUnits();
    }

    void Scene::refreshUnitRegistration(GameObject& unit) const {
        if (m_units) m_units->refreshActive(&unit);
    }

    void Scene::update(float dt) const {
        if (!m_units) return;
        m_timeSeconds += static_cast<double>(dt);
        // Only enabled/live units registered in the active update list are ticked/posed.
        // Runtime membership policies run at the end of this frame via the neutral hook below.
        auto units = m_units->getActiveUnits();
        // Advance skeletal animations (poses bone SceneNode nodes).
        {
            PETROL_PROFILE_SCOPE("World::updateAnimation");
            for (auto &u : units)
                if (u) u->updateAnimation(dt);
        }

        // Physics: keyframed bodies (characters, animated door leaves) follow their attach node (now
        // posed by the animation above), then step the simulation. Dynamic bodies (ragdolls, props)
        // simulate freely; syncing their results back onto nodes is a later phase.
        std::vector<physics::TriggerEvent> triggerEvents;
        {
        PETROL_PROFILE_SCOPE("World::physics");
        if (auto &phys = physics::PhysicsWorld::instance(); phys.ready()) {
            for (auto &u : units) {
                if (!u) continue;
                for (auto &b : u->physicsBodies()) {
                    if (b.bodyId == physics::INVALID_BODY) continue;
                    // Disabled dynamic parts are not in the simulation while the actor is
                    // alive; keep their body transforms riding the animated bones so the switch to
                    // dynamic at death starts from the pose/location where the unit actually died
                    // instead of the spawn pose captured when the body was built.
                    const bool inactive = !phys.isBodyActive(b.bodyId);
                    const bool disabledDynamic =
                        inactive && phys.getBodyMotionType(b.bodyId) == physics::MotionType::Dynamic;
                    if (!b.keyframed && !disabledDynamic && !b.needsPoseSync) continue;
                    // Re-compose the shape's build-time offset onto the node's current frame.
                    // Active keyframed bodies move via kinematic target; disabled dynamic bodies
                    // sample current/previous pose+dt for the enable-time velocity transfer.
                    u->syncBodyToAttachNode(b, dt);
                }
            }
            phys.step(dt);

            // Sensor (isTrigger) transitions are drained right after the physics step and
            // dispatched to the managed scene runtime (components implementing ITriggerListener).
            // Dispatch happens after the body readback below so callbacks can safely destroy units.
            triggerEvents = phys.drainTriggerEvents();

            // ...and then the OTHER direction: a DYNAMIC body drives its unit.
            //
            // The pass above pushes unit -> body for keyframed bodies. Nothing ever read the result
            // back, so a thrown bag's body fell inside Jolt while the visible unit stayed exactly
            // where it was released — reported as "the bag doesn't move when you throw it" and then
            // "the bag doesn't fall". Both are this: the simulation was running and nobody was
            // listening. The comment above used to call this "a later phase".
            //
            // The first dynamic body drives the unit, through the shape's UNIT-LOCAL pose captured
            // at build time:
            //     forward:  bodyRot = unitRot * unitLocalRot
            //               bodyPos = unitPos + unitRot * unitLocalPos
            //     inverse:  unitRot = bodyRot * inverse(unitLocalRot)
            //               unitPos = bodyPos - unitRot * unitLocalPos
            // Using the *attach* offset here instead was wrong twice over: it is measured against a
            // node that is usually not the root, and simulated bodies never record one — so the
            // branch that ran put every dynamic-bodied unit at its first shape's origin the moment
            // the level loaded. That is "some units are not in their places", and it moved the
            // player too, which is what broke aiming.
            //
            // Three kinds of unit are NOT driven by their bodies, because something else already
            // owns their transform and a readback only fights it:
            //   - an object with an active external controller: the controller owns it;
            //   - a LINKED object: its parent owns it (attachments linked with no bone are still
            //     owned by the parent link; the link pass below needs a bone, so without this
            //     exclusion the readback would be the only thing writing their transform);
            //   - an object whose body is asleep: it is resting exactly where it was placed, so
            //     writing it back is pure noise.
            for (auto &u : units) {
                if (!u) continue;
                // Ragdoll parts (collision_class="ragdoll") pose their own attach bone directly
                // from the simulated body. The skinned mesh builds its palette from those
                // SceneNode nodes, so this lets the body follow the physics instead of staying
                // frozen in its last animation pose. The object ROOT is not moved for a ragdoll:
                // picking one body as root teleported the whole actor onto that limb.
                std::unordered_map<SceneNode*, std::pair<math::Vector3, math::Quaternion>> boneTargets;
                for (auto &b : u->physicsBodies()) {
                    if (b.keyframed || b.bodyId == physics::INVALID_BODY) continue;
                    if (!world::physicsMetadata().drivesAttachNode(*u, b.bodyId)) continue;
                    if (!b.hasAttachOffset || !b.attachNodeHash) continue;
                    if (!phys.isBodyActive(b.bodyId)) continue;
                    if (phys.getBodyMotionType(b.bodyId) == physics::MotionType::Kinematic) continue;
                    SceneNode* node = u->getObject(Idstring(b.attachNodeHash));
                    if (!node) continue;
                    math::Vector3 bp;
                    math::Quaternion br;
                    phys.getBodyTransform(b.bodyId, bp, br);
                    // body = bone * attachLocal  =>  bone = body * inverse(attachLocal)
                    const math::Quaternion nodeRot = br * b.attachLocalRot.inverse();
                    const math::Vector3 nodePos = bp - nodeRot.rotate(b.attachLocalPos);
                    boneTargets[node] = {nodePos, nodeRot};
                }
                if (!boneTargets.empty()) {
                    // Apply in hierarchy order: each bone's local transform is derived from its
                    // parent's FINAL world frame (the parent may itself be a driven bone).
                    std::function<void(SceneNode*, const math::Vector3&, const math::Quaternion&)> visit =
                        [&](SceneNode* node, const math::Vector3& parentPos,
                            const math::Quaternion& parentRot) {
                            math::Vector3 worldPos = parentPos + parentRot.rotate(node->getLocalPosition());
                            math::Quaternion worldRot = parentRot * node->getLocalRotation();
                            if (const auto it = boneTargets.find(node); it != boneTargets.end()) {
                                worldPos = it->second.first;
                                worldRot = it->second.second;
                            }
                            const math::Quaternion invParentRot = parentRot.inverse();
                            node->setPosition(invParentRot.rotate(worldPos - parentPos));
                            node->setRotation(invParentRot * worldRot);
                            for (const auto& child : node->children())
                                visit(child.get(), worldPos, worldRot);
                        };
                    for (const auto& child : u->children()) {
                        SceneNode* node = child.get();
                        SceneNode* par = node->getParent();
                        // Linked roots are parented under another GameObject's bone; start their local
                        // recomputation from that actual parent's world, not the GameObject root.
                        if (par && par != u) {
                            visit(node, par->getPosition(), par->getRotation());
                        } else {
                            visit(node, u->getPosition(), u->getRotation());
                        }
                    }
                    continue;
                }
                // hasActiveController(), NOT the asset's declared controller-component list. An
                // asset declaring a controller does not mean one is driving the object: some
                // actors declare one and never activate it (they kill it and switch to script
                // driving), so testing the declaration excluded such actors from this readback
                // permanently. The live flag ensures a dynamically simulated body carries its
                // simulated pose back onto the object when nothing else owns it.
                if (!u || u->hasActiveController() || u->linkedParent()) continue;
                // Orientation-object driving: the object's public/root transform is owned by its
                // orientation node (script movement writes it every tick for a ragdoll), and this
                // mode snaps the object cache to that node rather than to an arbitrary physics
                // body. Do not let a non-ragdoll dynamic body readback fight that ownership.
                if (u->drivingMode() == world::DrivingMode::OrientationObject) continue;
                for (auto &b : u->physicsBodies()) {
                    if (b.keyframed || b.bodyId == physics::INVALID_BODY) continue;
                    if (world::physicsMetadata().drivesAttachNode(*u, b.bodyId))
                        continue; // handled bone-by-bone above
                    if (!b.hasUnitLocal) continue;
                    if (phys.getBodyMotionType(b.bodyId) != physics::MotionType::Dynamic) continue;
                    if (!phys.isBodyActive(b.bodyId)) continue;
                    math::Vector3 bp;
                    math::Quaternion br;
                    phys.getBodyTransform(b.bodyId, bp, br);
                    const math::Quaternion urot = br * b.unitLocalRot.inverse();
                    const math::Vector3 upos = bp - urot.rotate(b.unitLocalPos);
                    u->setPosition(upos);
                    u->setRotation(urot);
                    break;      // one body drives the unit; the rest are extra shapes on it
                }
            }
        }
        }
        // Dispatch drained trigger transitions through the managed scene runtime after all
        // physics readback work is complete, so callbacks may destroy objects safely.
        if (!triggerEvents.empty()) {
            auto& managed = core::managedSceneRuntime();
            if (managed.hasTriggerSink()) {
                for (const auto& event : triggerEvents)
                    managed.dispatchTriggerEvent(event.triggerBody, event.otherBody, event.entered);
            }
        }
        // Unit:link reparents SceneNode root/branch at link time; linked nodes follow their
        // parent bone through the ordinary SceneNode parent chain, so there is no post-physics
        // follow pass here.
        // Runtime-installed membership policies: migrate pending category changes between buckets,
        // then enforce their limits (may request deferred unit deletion).
        world::objectMembership().notifySceneUpdated(*const_cast<Scene*>(this),
                                                       static_cast<float>(m_timeSeconds));
    }

    void Scene::render(float aspect) const {
        if (!m_renderer) return;
        for (auto* cam: m_renderCameras)
            if (cam) renderWithCamera(*cam, aspect);
    }

    void Scene::renderWithCamera(const render::Camera& cam, float aspect) const {
        auto camPos = cam.position();
        auto camRot = cam.rotation();
        if (m_renderer) {
            m_renderer->setSceneFrameInfo(camPos.x, camPos.y, camPos.z,
                                          static_cast<float>(m_timeSeconds));
        }

        auto right = camRot.xAxis();
        auto forward = camRot.yAxis();
        auto up = camRot.zAxis();

        float dotR = right.x * camPos.x + right.y * camPos.y + right.z * camPos.z;
        float dotU = up.x * camPos.x + up.y * camPos.y + up.z * camPos.z;
        float dotF = forward.x * camPos.x + forward.y * camPos.y + forward.z * camPos.z;

        Diligent::float4x4 view{
            right.x, up.x, forward.x, 0,
            right.y, up.y, forward.y, 0,
            right.z, up.z, forward.z, 0,
            -dotR, -dotU, -dotF, 1
        };

        // Perspective projection (left-handed, Z in [0,1]), built field-for-field rather
        // than via Diligent::Projection:
        //   m00 = cot(fov/2) / width_multiplier   (width_multiplier set by CoreScriptViewport)
        //   m11 = aspect_ratio * cot(fov/2)        (camera default aspect_ratio = 4/3)
        //   m22 = far/(far-near), m23 = 1, m32 = -near*far/(far-near)
        // Diligent::Projection hardcodes m11 = cot(fov/2) (aspect_ratio = 1), which squashes
        // the frame vertically by 4/3 and drops everything toward screen centre. With
        // aspect_ratio = 4/3 and width_mul = 0.75*pixel_aspect (CoreMath.width_mul) the two
        // cancel, so the net frustum aspect = pixel_aspect (undistorted 16:9).
        float widthMultiplier = cam.widthMultiplier();
        // C# GameMode cameras use the default Camera settings and never receive the old
        // CoreScriptViewport width_mul update. Derive it from the render-target pixel aspect
        // when it is still at the default so a 16:9 window is not stretched horizontally.
        if (aspect > 0.f && std::abs(widthMultiplier - 1.f) < 1e-5f)
            widthMultiplier = aspect / std::max(cam.aspectRatio(), 1e-6f);
        float fovRad = cam.fov() * Diligent::PI_F / 180.f;
        float t = std::tan(fovRad * 0.5f);
        float nr = cam.nearRange();
        float fr = cam.farRange();
        float m00 = 1.f / (widthMultiplier * t);
        float m11 = cam.aspectRatio() / t;
        Diligent::float4x4 proj{
            m00, 0,   0,             0,
            0,   m11, 0,             0,
            0,   0,   fr / (fr - nr), 1,
            0,   0,   -nr * fr / (fr - nr), 0
        };
        auto viewProj = view * proj;

        // Frustum culling: extract the 6 clip planes from viewProj (row-vector convention, clip = v·M,
        // D3D z in [0,1]). Each unit is tested as a bounding sphere; off-screen units are skipped
        // entirely, which is the dominant cost on large levels (thousands of units, no other culling).
        struct Plane { float a, b, c, d; };
        Plane planes[6];
        {
            const float* M = viewProj.Data();
            auto col = [&](int k, int i) { return M[i * 4 + k]; };
            auto setPlane = [&](Plane& pl, float a, float b, float c, float d) {
                float len = std::sqrt(a * a + b * b + c * c);
                if (len < 1e-8f) len = 1.0f;
                pl = { a / len, b / len, c / len, d / len };
            };
            // left=c3+c0 right=c3-c0 bottom=c3+c1 top=c3-c1 near=c2 far=c3-c2
            setPlane(planes[0], col(3,0)+col(0,0), col(3,1)+col(0,1), col(3,2)+col(0,2), col(3,3)+col(0,3));
            setPlane(planes[1], col(3,0)-col(0,0), col(3,1)-col(0,1), col(3,2)-col(0,2), col(3,3)-col(0,3));
            setPlane(planes[2], col(3,0)+col(1,0), col(3,1)+col(1,1), col(3,2)+col(1,2), col(3,3)+col(1,3));
            setPlane(planes[3], col(3,0)-col(1,0), col(3,1)-col(1,1), col(3,2)-col(1,2), col(3,3)-col(1,3));
            setPlane(planes[4], col(2,0),          col(2,1),          col(2,2),          col(2,3));
            setPlane(planes[5], col(3,0)-col(2,0), col(3,1)-col(2,1), col(3,2)-col(2,2), col(3,3)-col(2,3));
        }
        auto sphereOutsideFrustum = [&](const math::Vector3& center, float radius) {
            for (const auto& pl : planes)
                if (pl.a * center.x + pl.b * center.y + pl.c * center.z + pl.d < -radius)
                    return true;
            return false;
        };

        // Rendering is independent of the active update list: per-unit graphics
        // registration draws static/disabled props without ticking them. Runtime membership
        // policies must not gate rendering; the gates below decide visibility.
        static std::vector<GameObject*> renderUnits;
        renderUnits.clear();
        for (const auto& sp : m_units->getUnits())
            if (sp) renderUnits.push_back(sp.get());
        const auto& units = renderUnits;

        // Frustum culling pass. The sphere must sit where the geometry actually
        // DRAWS, and a mesh draws by its node's world transform (resolveModelTransform), not
        // by the unit transform. For almost every unit those coincide, so the fast path stays:
        // a sphere at the unit origin with the cached, rotation-invariant radius.
        //
        // Three-object Unit:link() is the exception. It reparents the child's node branch into
        // the parent's tree and then deliberately never updates the child's unit root (see the
        // hasLinkedObjectBranch() early-out in Scene::update). That is how EVERY equipped
        // weapon is attached — PlayerInventory:_link_weapon does
        // parent_unit:link(obj3d_name, unit, orientation_object) — along with masks and
        // attachments. Their geometry rides the parent's bone while getPosition() stays at the
        // spawn point forever, so a sphere there culled the whole weapon the moment that stale
        // point left the frustum: a pure function of camera angle. For those units the sphere
        // is rebuilt from the same node transforms the draw uses.
        // Units with no geometry (radius 0, logical/dummy) are never culled (they draw nothing
        // anyway). A small margin keeps animated/skinned characters from popping at frame edges.
        static std::vector<GameObject*> visibleUnits;
        visibleUnits.clear();
        {
            PETROL_PROFILE_SCOPE("World::renderCull");
            for (auto &u : units) {
                // set_enabled/set_visible are per-unit; linked children (masks/weapons)
                // stay hidden while any linked ancestor is disabled/invisible, and
                // disable_rendering_permanent removes a unit regardless of later visibility.
                // Rendering itself is not filtered by runtime membership categories.
                if (!u || !u->isRenderVisibleThroughLinkedAncestors()) continue;

                auto unitPos = u->getPosition();
                auto unitRot = u->getRotation();
                {
                    math::Vector3 cullCenter = unitPos;
                    float r = u->cullRadius();
                    if (u->hasExternallyParentedRoots() || u->geometryDetachedFromRoot()) {
                        std::vector<world::CullMeshBounds> bounds;
                        bounds.reserve(u->getMeshes().size());
                        for (const auto &mi : u->getMeshes()) {
                            const world::ModelTransform mt = world::resolveModelTransform(
                                mi.node, unitPos, unitRot, mi.localPos, mi.localRot);
                            bounds.push_back({mt.position, mt.rotation, mi.localScale,
                                              mi.boundsMin, mi.boundsMax});
                        }
                        const world::CullSphere s = world::cullSphereFromMeshes(bounds);
                        cullCenter = s.center;
                        r = s.radius;
                    }
                    if (r > 0.0f && sphereOutsideFrustum(cullCenter, r * 1.15f)) continue;
                }
                visibleUnits.push_back(u);
            }
        }

        // Collect per-atom draws, then sort by material (templateHash + skinned) before issuing, so
        // runs of the same material share pipeline state (the renderer skips redundant
        // SetPipelineState). Each atom in a section can carry a different materialId (and therefore
        // a different template/PSO), matching the reference engine's per-atom material resolution.
        struct DrawCmd {
            render::Mesh* mesh;
            Diligent::float4x4 mvp, model;
            render::MaterialDrawData material;
            std::string sortKey;
            bool skinned;
            bool blended;
            std::vector<render::SkinBoneMatrix> skinPalette;
            // Atom index range for a per-atom draw (numIndices 0 = draw the whole mesh).
            //
            // Only the INDEX range is needed. A render atom also carries baseVertex, but the
            // topology's indices are ABSOLUTE — they already index the section's whole vertex
            // array. Checked across the shipped models: of every atom with baseVertex > 0, all had
            // their indices inside [baseVertex, baseVertex + geometrySliceLength) and none inside
            // [0, geometrySliceLength). Feeding baseVertex to DrawIndexed on top of that shifts
            // every atom by its own offset a second time.
            uint32_t baseIndex = 0;
            uint32_t numIndices = 0;
        };
        // Reused across frames/cameras (cleared each pass) so the queue's backing array isn't
        // reallocated every frame.
        static std::vector<DrawCmd> drawQueue;
        {
            PETROL_PROFILE_SCOPE("World::renderCollect");
            drawQueue.clear();
            for (GameObject* u : visibleUnits) {
                auto unitPos = u->getPosition();
                auto unitRot = u->getRotation();

            // For objects whose asset declared a graphics/LOD block, pick one detail level per
            // lod_object by camera distance: the most detailed child (smallest
            // lodIndex) whose max_distance still covers this distance. Shadow-only
            // and non-graphics sections are dropped from the color pass below.
            std::unordered_map<int, int> winnerLod; // lodGroup -> chosen lodIndex
            if (u->hasGraphics()) {
                const auto d = unitPos - camPos;
                const float dist = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
                for (auto &mi: u->getMeshes()) {
                    if (!isColorPassGraphicsMesh(mi.inGraphics, mi.shadowCaster) || mi.lodGroup < 0) continue;
                    if (mi.node && (!mi.node->isVisible()
                                    || !u->isNodeGroupVisible(mi.node->getName().raw_hash())))
                        continue; // sequence/enabled-hidden, or its graphic_group is off
                    if (mi.lodMaxDistance < dist) continue; // this detail level is too coarse-range
                    auto it = winnerLod.find(mi.lodGroup);
                    if (it == winnerLod.end() || mi.lodIndex < it->second)
                        winnerLod[mi.lodGroup] = mi.lodIndex;
                }
            }

            for (auto &mi: u->getMeshes()) {
                // Skip meshes with no atoms at all (no material data).
                if (mi.atomMaterials.empty()) continue;

                if (u->hasGraphics()) {
                    if (!isColorPassGraphicsMesh(mi.inGraphics, mi.shadowCaster)) continue;
                    // Two independent gates, as in the original: the node's own visibility and the
                    // visibility of every <graphic_group> listing it. Folding the group into the
                    // node flag is what let one group toggle erase a character's per-object state.
                    if (mi.node && (!mi.node->isVisible()
                                    || !u->isNodeGroupVisible(mi.node->getName().raw_hash()))) continue;
                    if (mi.lodGroup >= 0) {
                        const auto it = winnerLod.find(mi.lodGroup);
                        if (it == winnerLod.end()) {
                            int fallback = mi.lodIndex;
                            for (auto &o: u->getMeshes())
                                if (o.lodGroup == mi.lodGroup && o.lodIndex > fallback) fallback = o.lodIndex;
                            if (mi.lodIndex != fallback) continue;
                        } else if (mi.lodIndex != it->second) continue;
                    }
                }

                // Compute the mesh world transform once — all atoms share the same geometry.
                const world::ModelTransform meshTransform = world::resolveModelTransform(
                    mi.node, unitPos, unitRot, mi.localPos, mi.localRot);
                const math::Vector3 meshWorldPos = meshTransform.position;
                const math::Quaternion meshWorldRot = meshTransform.rotation;

                auto rx = meshWorldRot.xAxis() * mi.localScale.x;
                auto ry = meshWorldRot.yAxis() * mi.localScale.y;
                auto rz = meshWorldRot.zAxis() * mi.localScale.z;

                Diligent::float4x4 model{
                    rx.x, rx.y, rx.z, 0,
                    ry.x, ry.y, ry.z, 0,
                    rz.x, rz.y, rz.z, 0,
                    meshWorldPos.x, meshWorldPos.y, meshWorldPos.z, 1
                };

                std::vector<render::SkinBoneMatrix>* skinPalPtr = nullptr;
                std::vector<render::SkinBoneMatrix> skinPalette;
                if (mi.mesh.isSkinned() && !mi.inverseBindPoses.empty()) {
                    const math::Quaternion invUnitRot = unitRot.inverse();
                    auto boneLocalMatrix = [&](SceneNode* bn) {
                        const auto p = invUnitRot.rotate(bn->getPosition() - unitPos);
                        const auto r = invUnitRot * bn->getRotation();
                        const auto x = r.xAxis(), y = r.yAxis(), z = r.zAxis();
                        return render::Matrix4x4::fromAxes(x.x, x.y, x.z,
                                                           y.x, y.y, y.z,
                                                           z.x, z.y, z.z,
                                                           p.x, p.y, p.z);
                    };
                    using M = render::Matrix4x4;
                    // The original cancels globalSkinTransform against the root bone's live
                    // frame on every palette build.
                    const M liveRoot = mi.rootBoneNode ? boneLocalMatrix(mi.rootBoneNode) : M::identity();
                    const M rootRel = render::rootRelativeSkin(liveRoot, mi.globalSkinTransform);
                    skinPalette.resize(mi.inverseBindPoses.size());
                    for (size_t b = 0; b < mi.inverseBindPoses.size(); b++) {
                        SceneNode* bn = b < mi.boneNodes.size() ? mi.boneNodes[b] : nullptr;
                        if (!bn) { skinPalette[b] = M::identity(); continue; }
                        skinPalette[b] = render::skinBoneMatrix(mi.inverseBindPoses[b],
                                                               boneLocalMatrix(bn), rootRel, mi.skinBlend);
                    }
                    skinPalPtr = &skinPalette;
                }
                const auto mvp = model * viewProj;

                // Issue per-atom draw commands, one per atom with a valid material.
                // Do not make templateHash==0 atoms draw with DiligentRenderer's white-fallback
                // PSO: a distinct `occluder`/`occluders` concept exists in the source asset schema, so
                // at least some templateHash==0 atoms are occlusion-culling helper geometry that
                // is NEVER meant to render at all, by design, not a resolution failure — exactly
                // the kind of coarse room/building-sized proxy that would paint the whole view
                // white if drawn opaque. Keep skipping until occluder-only atoms can be told
                // apart from genuinely-missing-material atoms.
                const size_t numAtoms = std::min(mi.atomMaterials.size(), mi.renderAtoms.size());
                for (size_t ai = 0; ai < numAtoms; ai++) {
                    const auto &am = mi.atomMaterials[ai];
                    if (!am.colorPass)
                        continue; // shadow_caster_only participates only in the shadow pass
                    if (am.shader.empty() && am.templateHash == 0) continue;
                    const auto &ra = mi.renderAtoms[ai];
                    std::vector<render::SkinBoneMatrix> atomPalette;
                    if (skinPalPtr) {
                        if (ai < mi.boneMappings.size() && !mi.boneMappings[ai].empty())
                            atomPalette = render::atomSkinPalette(skinPalette, mi.boneMappings[ai]);
                        else
                            atomPalette = skinPalette;
                    }
                    render::MaterialDrawData material;
                    material.shader = am.shader;
                    material.flags = &am.flags;
                    material.legacyTemplateHash = am.templateHash;
                    material.textures = &am.textures;
                    material.textureSources = &am.textureSources;
                    material.dependencyContext = am.dependencyContext;
                    material.params = &am.params;
                    material.intensity = am.intensity;
                    material.alphaRef = am.alphaRef;
                    material.colorPass = am.colorPass;
                    std::string sortKey = am.shader;
                    sortKey += '|';
                    sortKey += std::to_string(am.templateHash);
                    for (const auto& flag : am.flags) {
                        sortKey += '|';
                        sortKey += flag;
                    }
                    drawQueue.push_back(DrawCmd{
                        &mi.mesh, mvp, model, material, std::move(sortKey),
                        skinPalPtr != nullptr,
                        m_renderer->isMaterialBlended(material),
                        std::move(atomPalette),
                        ra.baseIndex, ra.triangleCount * 3u
                    });
                }
            }
            }
        }

        {
            PETROL_PROFILE_SCOPE("World::renderDraw");
        // Opaque draws: sort by material (adjacent same-material → shared pipeline state).
        // Blended draws: keep their original submission order and draw AFTER all opaque, so
        // alpha blending stays correct (it's draw-order dependent). stable_sort preserves the
        // submission order among blended (equal keys).
        std::stable_sort(drawQueue.begin(), drawQueue.end(),
                  [](const DrawCmd& a, const DrawCmd& b) {
                      if (a.blended != b.blended) return !a.blended; // opaque first
                      if (a.blended) return false;                   // both blended: keep order
                      if (a.sortKey != b.sortKey) return a.sortKey < b.sortKey;
                      return a.skinned < b.skinned;
                  });
        m_renderer->resetDrawState();
        for (auto& c : drawQueue) {
            const bool useRange = c.numIndices > 0;
            m_renderer->drawMesh(*c.mesh, c.mvp, c.model, c.material,
                                 c.skinned ? &c.skinPalette : nullptr,
                                 useRange ? &c.baseIndex : nullptr,
                                 useRange ? &c.numIndices : nullptr);
        }

        // Collision debug pass: draw every physics shape with the flat builtin shader so the world
        // character-controller queries can be compared against the world you see.
        if (collisionDebugEnabled()) {
            static const std::vector<std::pair<std::string, std::string>> noTextures;
            auto& phys = physics::PhysicsWorld::instance();
            for (auto& d : g_debugShapes) {
                // A body switched off with setBodyEnabled is out of the broadphase and stops the
                // character no more than empty air does. Drawing it would put solid-looking shapes
                // where nothing is solid — the exact kind of lie this overlay exists to prevent.
                if (!phys.isBodyActive(d.bodyId)) continue;
                // Where the body REALLY is this frame, straight from the physics world — the whole
                // point of the overlay is to be evidence, so it must never render our intent.
                math::Vector3 bp; math::Quaternion br;
                phys.getBodyTransform(d.bodyId, bp, br);
                const auto x = br.xAxis(), y = br.yAxis(), z = br.zAxis();
                const Diligent::float4x4 model{
                    x.x, x.y, x.z, 0,
                    y.x, y.y, y.z, 0,
                    z.x, z.y, z.z, 0,
                    bp.x, bp.y, bp.z, 1
                };
                // Static level geometry (the layer character-controller queries hit) is drawn bright;
                // bodies on the Moving layer — dynamic actors, ragdolls, and bodies transparent to
                // controllers — are dimmed, so "why am I stopped here" and "why did I walk through
                // that" can be told apart without reading any log.
                const float intensity = d.moving ? 0.4f : 1.0f;
                m_renderer->drawMesh(d.mesh, model * viewProj, model, 0, noTextures, intensity, 0.5f, nullptr);
            }
        }

        // Scene-anchored GUI (infamy card, etc.): map each linked panel onto its quad
        // with this camera's view-projection. Drawn after geometry so it depth-tests
        // against the scene.
        if (m_sceneGui)
            m_sceneGui->drawLinked(*m_renderer, viewProj.Data());
        drawQueue.clear();
        }
    }
}
