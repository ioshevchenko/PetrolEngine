#ifndef PETROLENGINE_SCENE_HPP
#define PETROLENGINE_SCENE_HPP

#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <core/Package/ResourceIdentity.hpp>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/Singleton.hpp"
#include "core/Idstring.hpp"
#include "core/Math/Vector3.hpp"
#include "Manager/UnitManager.h"
#include "Navigation/NavigationSystem.hpp"
#include "SceneNode.hpp"
#include "InViewQuery.hpp"
#include "render/Camera.hpp"
#include "render/DiligentRenderer.hpp"
#include "render/Manager/EffectManager.hpp"
#include "physics/PhysicsWorld.hpp"

namespace core {
    class ISceneGui;
    struct SceneAsset;
    struct SceneAssetEntity;

    class Scene : public Singleton<Scene> {
        using AssetMetadataHook = std::function<void(const Idstring&, const std::string&, const std::string&)>;
        using AssetResourceLoadedHook = std::function<void(const Idstring&, const Idstring&)>;
        using AssetSpecsHook = std::function<void(const Idstring&, std::span<const uint8_t>)>;
        void (*m_unitDeletionHandler)(Scene&, GameObject*) = nullptr;
        AssetMetadataHook m_assetMetadataHook;
        AssetResourceLoadedHook m_assetResourceLoadedHook;
        AssetSpecsHook m_assetSpecsHook;
        std::unique_ptr<manager::UnitManager> m_units;
        // Навигационное/AI-состояние движка. Живёт со Scene; сбрасывается на
        // exec/level swap через navigation().reset(), потому что привязано к скриптовому состоянию.
        std::unique_ptr<world::navigation::NavigationSystem> m_navigation =
            std::make_unique<world::navigation::NavigationSystem>();
        render::manager::EffectManager m_effectManager;
        render::DiligentRenderer* m_renderer = nullptr;
        // World3D GUI: runtime-owned scene GUI (neutral interface) drawn in the
        // scene pass (renderWithCamera), unlike the screen overlay GUI.
        ISceneGui* m_sceneGui = nullptr;
        std::vector<render::Camera*> m_renderCameras;
        core::InViewOptions m_inViewOptions;
        mutable std::unordered_map<uint64_t, SceneNode*> m_objects;
        // Shared simulation clock for timed membership policies (advances by dt each Scene::update).
        mutable double m_timeSeconds = 0.0;

        void renderWithCamera(const render::Camera& cam, float aspect) const;

    public:
        Scene();
        void init(render::DiligentRenderer *renderer);

        // Neutral building blocks used by external scene-asset loaders.
        void registerObject3DTree(SceneNode* obj) const;
        bool addMeshToUnit(GameObject &unit, render::model::ModelAsset &model,
                           const render::model::ModelSectionData &modelSection,
                           math::Vector3 localPos, math::Quaternion localRot,
                           math::Vector3 localScale = {1.f, 1.f, 1.f},
                           std::vector<MeshInstance::AtomMaterial> atomMaterials = {},
                           const std::unordered_map<uint32_t, SceneNode*>* sectionNodes = nullptr) const;
        void buildObject3DTree(GameObject &unit, const render::model::ModelAsset &model,
                               std::unordered_map<uint32_t, SceneNode*>* sectionNodes = nullptr) const;
        // Neutral SceneAsset application path: build runtime GameObjects/SceneNode trees/meshes/
        // lights/colliders from CPU-only descriptors without runtime-format knowledge.
        // `registerObjectTrees` mirrors the world-load path's scene-object registration (asset
        // spawn deliberately leaves nodes out of Scene::getObject()).
        // Optional `outLocalIds` receives entity.localId -> created object entries. Legacy
        // assets with localId == 0 are not inserted into the map.
        std::vector<GameObject*> applySceneAsset(
            const SceneAsset& asset, bool registerObjectTrees = false,
            std::unordered_map<uint32_t, GameObject*>* outLocalIds = nullptr) const;
        // Resolves a scene descriptor through the loader registry without applying it.
        std::optional<SceneAsset> resolveSceneAsset(const std::string& path,
                                                    bool loadObjects) const;
        GameObject* applySceneAssetEntity(const SceneAssetEntity& entity,
                                          const SceneAsset& asset,
                                          bool registerObjectTree = false) const;
        void addGameObject(std::shared_ptr<GameObject> unit) const {
            if (m_units) m_units->addUnit(std::move(unit));
        }
        [[nodiscard]] render::DiligentRenderer* renderer() const { return m_renderer; }
        static bool collisionDebugEnabled();
        void addCollisionDebugMesh(render::Mesh&& mesh, physics::BodyId bodyId, bool moving) const;
        void addCollisionDebugBox(const math::Vector3& halfExtents, physics::BodyId bodyId,
                                  bool moving) const;
        void applyAssetSpecs(const Idstring& name, std::span<const uint8_t> assetData) const {
            if (m_assetSpecsHook) m_assetSpecsHook(name, assetData);
        }
        void notifyAssetData(const Idstring& name, const std::string& sequenceResource,
                             const std::string& materialResource) const {
            if (m_assetMetadataHook) m_assetMetadataHook(name, sequenceResource, materialResource);
        }
        void notifyAssetResourceLoaded(const Idstring& type, const Idstring& name) const {
            if (m_assetResourceLoadedHook) m_assetResourceLoadedHook(type, name);
        }

        // Draw every physics shape the world actually contains, at the transform the physics world
        // reports for it. Enabled by `-collision-debug` or PETROL_COLLISION_DEBUG=1; the launch flag
        // is the reliable one, since an IDE run configuration does not always pass its environment
        // through to the process. Must be set before units spawn — the overlay's meshes are built
        // alongside the bodies.
        static void setCollisionDebugEnabled(bool on);

        render::manager::EffectManager& effectManager();
        manager::UnitManager* unitManager() const { return m_units.get(); }
        world::navigation::NavigationSystem& navigation() const { return *m_navigation; }

        // Spawns a unit through the highest-priority descriptor loader; when no loader claims the
        // unit or its descriptor callback declines, the neutral empty placeholder object is created.
        GameObject* spawnUnit(Idstring hash, math::Vector3 position, math::Quaternion rotation) const;
        // Neutral asset spawn entry: dispatches through SceneAssetLoaderRegistry and returns null
        // when no registered loader claims the asset as available. The chosen loader's generic
        // spawnAsset callback is used when present, otherwise its descriptor loadUnitAsset callback.
        GameObject* spawnAsset(Idstring id, math::Vector3 position, math::Quaternion rotation) const;
        // String-path entry preserving mount URIs ("mount://<id>/<path>"). Plain legacy
        // strings fall back to the Idstring dispatch when no path loader claims them.
        GameObject* spawnAsset(const std::string& path, math::Vector3 position,
                               math::Quaternion rotation) const;

        void setRaycastBounds(const math::Vector3&, const math::Vector3&) {
            std::cerr << "[World] setRaycastBounds" << std::endl;
        }
        void load(const std::string& path, bool b) const;
        void deleteUnit(GameObject* unit) const;
        // Neutral sink injected by the active game runtime for asset metadata/resource
        // notifications. Keeps Scene independent of runtime-specific metadata registries.
        void setAssetMetadataHooks(AssetMetadataHook onData,
                                   AssetResourceLoadedHook onResourceLoaded) {
            m_assetMetadataHook = std::move(onData);
            m_assetResourceLoadedHook = std::move(onResourceLoaded);
        }
        // Parse/store runtime-specific asset specs from the raw asset bytes without
        // coupling core Scene to those types.
        void setAssetSpecsHook(AssetSpecsHook hook) { m_assetSpecsHook = std::move(hook); }
        void clearAssetMetadataHooks() {
            m_assetMetadataHook = nullptr;
            m_assetResourceLoadedHook = nullptr;
            m_assetSpecsHook = nullptr;
        }
        // Gameplay-initiated deletion may require runtime-owned teardown or replication.
        void setUnitDeletionHandler(void (*handler)(Scene&, GameObject*)) { m_unitDeletionHandler = handler; }
        void requestUnitDeletion(GameObject* unit) {
            if (m_unitDeletionHandler) m_unitDeletionHandler(*this, unit);
            else deleteUnit(unit);
        }

        // Re-resolve an object's mesh materials from a material override set identified by
        // its resource-path hash, matching each mesh by its stored material texture key.
        // The runtime owns the override-set parser through the MaterialConfig seam.
        void applyMaterialOverride(GameObject& unit, uint64_t overridePathHash) const;

        // Drop every spawned object and cached object node — the old level's C++ world content.
        // Called on a level/exec swap so the next level doesn't render on top of the previous one.
        void unloadAllUnits() {
            if (m_units) m_units->clear();
            m_objects.clear();
        }
        SceneNode* getObject(const Idstring& id) const;
        // Fast owner lookup for a physics body created by one of the scene's GameObjects.
        [[nodiscard]] GameObject* findGameObjectByBody(physics::BodyId bodyId) const;

        std::vector<std::shared_ptr<GameObject>> getUnits() const;
        // Re-evaluate an object's membership in the active-world registry after state changes.
        void refreshUnitRegistration(GameObject& unit) const;

        // Per-frame world tick: advances each object's active skeletal animation and
        // poses its bone nodes. Called from the engine frame loop. Currently the only
        // per-frame work is animation, so it is a no-op for units with none playing.
        void update(float dt) const;

        void render(float aspect) const;

        // Runtime-owned world-space scene GUI (linked workspaces).
        void setSceneGui(ISceneGui* gui) { m_sceneGui = gui; }
        [[nodiscard]] ISceneGui* sceneGui() const { return m_sceneGui; }

        // Rebuilt every frame from the active viewports: the world is rendered
        // once per camera, matching the original engine's per-viewport pass.
        void clearRenderCameras() { m_renderCameras.clear(); }
        void addRenderCamera(render::Camera* cam) { if (cam) m_renderCameras.push_back(cam); }
        void removeRenderCamera(render::Camera* cam) { std::erase(m_renderCameras, cam); }
        const std::vector<render::Camera*>& renderCameras() const { return m_renderCameras; }

        // Seam for the script layer's in-view options. No behaviour change here —
        // the store is read via core::inViewWithOptions.
        const core::InViewOptions& inViewOptions() const { return m_inViewOptions; }
        void setInViewOptions(const core::InViewOptions& o) { m_inViewOptions = o; }
    };
}

#endif
