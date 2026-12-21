#include "CSharpResourceBridge.hpp"

#include <algorithm>
#include <mutex>
#include <utility>
#include <vector>

#include "core/Math/Hash64.hpp"
#include "core/Package/MountManager.hpp"
#include "core/Package/ResourceUri.hpp"
#include "core/manager/PackageManager.hpp"
#include "render/Model/ModelLoader.hpp"
#include "render/TextureAssetProvider.hpp"
#include "world/MaterialAssetProvider.hpp"
#include "world/SceneAssetLoader.hpp"

namespace csharp {
    namespace {
        constexpr int BridgeLoaderPriority = 1000;

        std::optional<std::string_view> extensionFor(ResourceType type) {
            switch (type) {
            case ResourceType::Model:
                return "model";
            case ResourceType::Texture:
                return "texture";
            case ResourceType::Material:
                return "material";
            case ResourceType::Scene:
                return "scene";
            case ResourceType::Prefab:
                return "prefab";
            default:
                return std::nullopt;
            }
        }

        uint64_t textHash(std::string_view text) {
            return core::math::Hash64::hashString(std::string(text), 0);
        }

        std::optional<core::SceneAsset> tryOtherSceneAssetLoader(const core::Scene& scene,
                                                                 const std::string& path,
                                                                 bool loadObjects) {
            const auto& loaders = core::SceneAssetLoaderRegistry::instance().loaders();
            const core::SceneAssetLoader* best = nullptr;
            for (const auto& candidate : loaders) {
                if (std::string_view(candidate.id) == CSharpResourceBridge::LoaderId) continue;
                if (!candidate.loadSceneAsset) continue;
                if (!best || candidate.priority > best->priority) best = &candidate;
            }
            if (best) return best->loadSceneAsset(scene, path, loadObjects);
            return std::nullopt;
        }

        std::optional<core::SceneAsset> tryOtherUnitAssetLoader(const core::Scene& scene,
                                                                core::Idstring id,
                                                                core::math::Vector3 position,
                                                                core::math::Quaternion rotation) {
            const auto& loaders = core::SceneAssetLoaderRegistry::instance().loaders();
            const core::SceneAssetLoader* best = nullptr;
            for (const auto& candidate : loaders) {
                if (std::string_view(candidate.id) == CSharpResourceBridge::LoaderId) continue;
                if (!candidate.loadUnitAsset) continue;
                if (!best || candidate.priority > best->priority) best = &candidate;
            }
            if (best) return best->loadUnitAsset(scene, id, position, rotation);
            return std::nullopt;
        }

        std::optional<render::model::ResolvedModelAsset> provideBuiltModel(
            std::string_view path, std::string_view extension,
            const core::package::ResourceResolveContext& context) {
            auto resolved = CSharpResourceBridge::instance().resolveWithSource(
                path, extension, ResourceType::Model, context);
            if (!resolved || !resolved->resource.model) return std::nullopt;
            return render::model::ResolvedModelAsset{*resolved->resource.model, resolved->identity};
        }

        std::optional<core::ResolvedMaterialAsset> provideBuiltMaterial(
            std::string_view path, std::string_view extension,
            const core::package::ResourceResolveContext& context) {
            auto resolved = CSharpResourceBridge::instance().resolveWithSource(
                path, extension, ResourceType::Material, context);
            if (!resolved || !resolved->resource.material) return std::nullopt;
            core::ResolvedMaterialAsset result{*resolved->resource.material, resolved->identity};
            result.asset.resolvedSource = resolved->identity;
            return result;
        }

        std::optional<render::ResolvedTextureAsset> provideBuiltTexture(
            std::string_view path, std::string_view extension,
            const core::package::ResourceResolveContext& context) {
            auto resolved = CSharpResourceBridge::instance().resolveWithSource(
                path, extension, ResourceType::Texture, context);
            if (!resolved || !resolved->resource.texture) return std::nullopt;
            render::ResolvedTextureAsset result;
            result.asset.width = resolved->resource.texture->width;
            result.asset.height = resolved->resource.texture->height;
            result.asset.format = resolved->resource.texture->format;
            result.asset.pixels = resolved->resource.texture->pixels;
            result.source = resolved->identity;
            return result;
        }

        void applySpawnTransform(core::SceneAsset& asset, core::math::Vector3 position,
                                 core::math::Quaternion rotation) {
            for (auto& entity : asset.entities) {
                entity.position = position;
                entity.rotation = rotation;
                entity.root.position = position;
                entity.root.rotation = rotation;
            }
        }

        std::optional<core::SceneAsset> makeModelUnitAsset(
            CSharpResourceBridge& bridge, const render::model::ModelAsset& model,
            const core::package::ResourceIdentity& modelSource, core::Idstring id,
            core::math::Vector3 position, core::math::Quaternion rotation) {
            const render::model::ModelSectionData* section = nullptr;
            if (!model.models.empty()) section = &model.models.begin()->second;
            const render::model::GeometryData* geometry = nullptr;
            const render::model::TopologyData* topology = nullptr;
            if (section) {
                const auto pit = model.passthroughs.find(section->passthroughGPId);
                if (pit != model.passthroughs.end()) {
                    const auto git = model.geometries.find(pit->second.geometryId);
                    const auto tit = model.topologies.find(pit->second.topologyId);
                    if (git != model.geometries.end() && tit != model.topologies.end()) {
                        geometry = &git->second;
                        topology = &tit->second;
                    }
                }
            }
            if ((!geometry || !topology) && !model.geometries.empty() &&
                !model.topologies.empty()) {
                geometry = &model.geometries.begin()->second;
                topology = &model.topologies.begin()->second;
            }
            if (!geometry || !topology || geometry->positions.empty() || topology->faces.empty())
                return std::nullopt;

            core::SceneAsset asset;
            asset.kind = core::SceneAssetKind::Unit;
            asset.resolvedSource = modelSource;
            core::SceneAssetEntity entity;
            entity.id = id;
            entity.position = position;
            entity.rotation = rotation;
            entity.hasGraphics = true;
            entity.root.position = position;
            entity.root.rotation = rotation;

            core::SceneAssetMesh mesh;
            mesh.geometry.vertexCount = geometry->vertexCount;
            mesh.geometry.positions = geometry->positions;
            mesh.geometry.normals = geometry->normals;
            mesh.geometry.uvs = geometry->uvs;
            mesh.geometry.uv1 = geometry->uv1;
            mesh.geometry.colors = geometry->colors;
            mesh.geometry.binormals = geometry->binormals;
            mesh.geometry.tangents = geometry->tangents;
            mesh.geometry.blendIndices = geometry->blendIndices;
            mesh.geometry.blendWeights = geometry->blendWeights;
            mesh.geometry.hasBones = geometry->hasBones;
            mesh.topology.faces.reserve(topology->faces.size());
            for (const auto& f : topology->faces) mesh.topology.faces.push_back({f.a, f.b, f.c});
            auto materialNameForAtom = [&](uint32_t materialId) -> uint64_t {
                if (!section) return 0;
                const auto groupIt = model.materialGroups.find(section->materialGroupId);
                if (groupIt == model.materialGroups.end() ||
                    materialId >= groupIt->second.materialIds.size())
                    return 0;
                const uint32_t chunkId = groupIt->second.materialIds[materialId];
                if (chunkId == 0) return 0;
                const auto matIt = model.materials.find(chunkId);
                return matIt != model.materials.end() ? matIt->second.hashName : 0;
            };
            auto appendAtomMaterial = [&](uint64_t nameHash) {
                core::SceneAssetMaterial material;
                const auto context = core::package::ResourceResolveContext::from(modelSource);
                if (auto resolved = bridge.resolveMaterialByName(nameHash, context)) {
                    material = resolved->asset;
                    material.resolvedSource = resolved->source;
                } else if (nameHash != 0) {
                    material.name = core::Idstring(nameHash);
                }
                mesh.atomMaterials.push_back(std::move(material));
            };
            if (section) {
                mesh.renderAtoms.reserve(section->renderAtoms.size());
                for (const auto& atom : section->renderAtoms) {
                    mesh.renderAtoms.push_back({atom.baseVertex, atom.triangleCount,
                                                atom.baseIndex, atom.geometrySliceLength,
                                                atom.materialId});
                }
            }
            if (!mesh.renderAtoms.empty()) {
                const std::vector<render::model::RenderAtom> emptyAtoms;
                const auto& atoms = section ? section->renderAtoms : emptyAtoms;
                for (size_t i = 0; i < mesh.renderAtoms.size(); ++i) {
                    const uint32_t materialId = i < atoms.size() ? atoms[i].materialId
                                                                 : mesh.renderAtoms[i].materialId;
                    appendAtomMaterial(materialNameForAtom(materialId));
                }
            } else {
                uint64_t fallbackHash = 0;
                if (!section) {
                    const auto matIt = model.materials.begin();
                    if (matIt != model.materials.end()) fallbackHash = matIt->second.hashName;
                }
                appendAtomMaterial(fallbackHash);
            }
            entity.meshes.push_back(std::move(mesh));
            asset.entities.push_back(std::move(entity));
            return asset;
        }

        struct SourceView {
            std::shared_ptr<CSharpPackageSource> source;
            std::string mountId;
            uint64_t generation = 0;
            int priority = 0;
            uint64_t sequence = 0;
            bool enabled = true;
            bool hasMountEvent = false;
            size_t attachOrder = 0;
        };
    }

    struct CSharpResourceBridge::Impl {
        struct Entry {
            std::weak_ptr<CSharpPackageSource> source;
        };

        mutable std::mutex mutex;
        std::vector<Entry> entries;
        bool loaderRegistered = false;

        std::vector<SourceView> snapshotSources() const {
            std::vector<std::pair<std::shared_ptr<CSharpPackageSource>, size_t>> active;
            {
                std::lock_guard lock(mutex);
                active.reserve(entries.size());
                size_t order = 0;
                for (const auto& entry : entries) {
                    if (auto source = entry.source.lock())
                        active.emplace_back(std::move(source), order);
                    ++order;
                }
            }
            std::vector<SourceView> views;
            views.reserve(active.size());
            for (auto& [source, order] : active) {
                SourceView view;
                view.source = source;
                view.mountId = source->mountId();
                view.generation = source->mountGeneration();
                view.priority = source->mountPriority();
                view.sequence = source->mountSequence();
                view.enabled = source->mountEnabled();
                view.hasMountEvent = source->hasMountEvent();
                view.attachOrder = order;
                views.push_back(std::move(view));
            }
            return views;
        }

        std::vector<SourceView> orderedSources() const {
            auto views = snapshotSources();
            std::erase_if(views, [](const SourceView& view) { return !view.enabled; });
            std::stable_sort(views.begin(), views.end(),
                             [](const SourceView& a, const SourceView& b) {
                                 if (a.hasMountEvent && b.hasMountEvent) {
                                     if (a.priority != b.priority) return a.priority > b.priority;
                                     if (a.sequence != b.sequence) return a.sequence > b.sequence;
                                     return a.attachOrder < b.attachOrder;
                                 }
                                 if (a.hasMountEvent != b.hasMountEvent) return a.hasMountEvent;
                                 return a.attachOrder < b.attachOrder;
                             });
            return views;
        }

        std::size_t sourceCount() const {
            std::lock_guard lock(mutex);
            std::size_t count = 0;
            for (const auto& entry : entries) {
                if (!entry.source.expired()) ++count;
            }
            return count;
        }

        struct Outcome {
            bool found = false;
            bool claimedFailure = false;
            BuiltResource resource;
            core::package::ResourceIdentity identity;
        };

        Outcome resolvePath(std::string_view path, std::string_view extension,
                            ResourceType expectedType,
                            const core::package::ResourceResolveContext& context) const {
            Outcome outcome;
            bool explicitMount = false;
            std::string localPath;
            std::string mountId;
            if (core::package::hasMountScheme(path)) {
                const auto parsed = core::package::parseResourceUri(path);
                if (!parsed.ok()) {
                    outcome.claimedFailure = true;
                    return outcome;
                }
                explicitMount = true;
                mountId = parsed.uri->mountId;
                localPath = parsed.uri->path;
            } else {
                localPath.assign(path);
            }
            if (localPath.empty() || extension.empty()) return outcome;

            const uint64_t pathHash = textHash(localPath);
            const uint64_t extHash = textHash(extension);

            // When a real MountManager owns the active PackageManager, consult its
            // global priority resolution first. This keeps C# providers consistent
            // with raw/directory overlays mounted at a higher priority. Standalone
            // bridge tests without PackageManager use the C# source ordering below.
            std::optional<std::string> requiredMountId;
            if (auto* packages = core::manager::PackageManager::instance()) {
                if (auto* activeMounts = packages->mountManager()) {
                    const auto globalResolution = activeMounts->resolve(path, extension, context);
                    if (!globalResolution.found()) {
                        if (globalResolution.status != core::package::ResourceResolveStatus::NotFound)
                            outcome.claimedFailure = true;
                        return outcome;
                    }
                    requiredMountId = globalResolution.identity.mountId;
                }
            }

            auto trySource = [&](const SourceView& view) -> bool {
                if (!view.enabled || !view.source) return false;
                if (requiredMountId && view.mountId != *requiredMountId) return false;
                if (!view.source->exists(pathHash, extHash)) return false;
                if (!view.source->hasBuiltResource(pathHash, extHash, expectedType)) return false;
                auto resource = view.source->readResource(pathHash, extHash);
                if (!resource || resource->type != expectedType) {
                    // The mount claimed the resource but decode/loading failed; do not
                    // substitute an identically named resource from another mount.
                    outcome.claimedFailure = true;
                    return true;
                }
                outcome.found = true;
                outcome.resource = std::move(*resource);
                outcome.identity = core::package::ResourceIdentity{
                    view.mountId, view.generation, localPath, pathHash, extHash, {}};
                return true;
            };

            if (explicitMount) {
                const auto views = snapshotSources();
                const auto it = std::find_if(views.begin(), views.end(),
                                             [&](const SourceView& view) {
                                                 return view.mountId == (requiredMountId
                                                     ? *requiredMountId : mountId);
                                             });
                if (it == views.end() || !it->enabled) {
                    outcome.claimedFailure = true;
                    return outcome;
                }
                (void)trySource(*it);
                return outcome;
            }

            const auto views = orderedSources();
            const std::string& parentMountId = context.parent.mountId;
            const SourceView* parentView = nullptr;
            if (!parentMountId.empty()) {
                const auto it = std::find_if(views.begin(), views.end(),
                                             [&](const SourceView& view) {
                                                 return view.mountId == parentMountId;
                                             });
                if (it != views.end()) parentView = &*it;
            }
            if (parentView && trySource(*parentView)) return outcome;
            for (const auto& view : views) {
                if (parentView && &view == parentView) continue;
                if (!parentMountId.empty() && view.mountId == parentMountId) continue;
                if (trySource(view)) return outcome;
            }
            return outcome;
        }

        Outcome resolveByHash(uint64_t pathHash, uint64_t extHash, ResourceType expectedType,
                              const core::package::ResourceResolveContext& context) const {
            Outcome outcome;
            if (pathHash == 0) return outcome;
            const auto views = orderedSources();
            auto tryView = [&](const SourceView& view) -> bool {
                if (!view.enabled || !view.source) return false;
                if (!view.source->hasBuiltResource(pathHash, extHash, expectedType)) return false;
                auto resource = view.source->readResource(pathHash, extHash);
                if (!resource || resource->type != expectedType) {
                    outcome.claimedFailure = true;
                    return true;
                }
                outcome.found = true;
                outcome.resource = std::move(*resource);
                outcome.identity = core::package::ResourceIdentity{
                    view.mountId, view.generation, {}, pathHash, extHash, {}};
                return true;
            };
            const std::string& parentMountId = context.parent.mountId;
            const SourceView* parentView = nullptr;
            if (!parentMountId.empty()) {
                const auto it = std::find_if(views.begin(), views.end(),
                                             [&](const SourceView& view) {
                                                 return view.mountId == parentMountId;
                                             });
                if (it != views.end()) parentView = &*it;
            }
            if (parentView && tryView(*parentView)) return outcome;
            for (const auto& view : views) {
                if (parentView && &view == parentView) continue;
                if (!parentMountId.empty() && view.mountId == parentMountId) continue;
                if (tryView(view)) return outcome;
            }
            return outcome;
        }
    };

    CSharpResourceBridge::CSharpResourceBridge() : m_impl(std::make_unique<Impl>()) {}

    CSharpResourceBridge::~CSharpResourceBridge() {
        std::lock_guard lock(m_impl->mutex);
        if (m_impl->loaderRegistered) {
            core::SceneAssetLoaderRegistry::instance().unregisterLoader(LoaderId);
            render::model::unregisterModelAssetProvider(LoaderId);
            render::unregisterTextureAssetProvider(LoaderId);
            core::unregisterMaterialAssetProvider(LoaderId);
            m_impl->loaderRegistered = false;
        }
    }

    CSharpResourceBridge& CSharpResourceBridge::instance() {
        // Immortal storage avoids static destruction-order issues with the scene loader registry.
        static auto* bridge = new CSharpResourceBridge();
        return *bridge;
    }

    void CSharpResourceBridge::attachSource(std::shared_ptr<CSharpPackageSource> source) {
        if (!source) return;
        std::lock_guard lock(m_impl->mutex);
        for (const auto& entry : m_impl->entries) {
            if (entry.source.lock() == source) return;
        }
        m_impl->entries.push_back({std::move(source)});
        if (m_impl->loaderRegistered) {
            render::notifyTextureAssetProviderChanged();
            return;
        }

        core::SceneAssetLoader loader;
        loader.id = std::string(LoaderId);
        loader.priority = BridgeLoaderPriority;
        loader.assetExists = [](const core::Scene&, core::Idstring id) {
            return CSharpResourceBridge::instance().hasSpawnableByHash(id.raw_hash());
        };
        loader.loadSceneAsset = [](const core::Scene& scene, const std::string& path, bool loadObjects)
            -> std::optional<core::SceneAsset> {
            if (auto asset = CSharpResourceBridge::instance().resolveSceneAsset(path)) return asset;
            return tryOtherSceneAssetLoader(scene, path, loadObjects);
        };
        loader.loadUnitAsset = [](const core::Scene& scene, core::Idstring id,
                                  core::math::Vector3 position, core::math::Quaternion rotation)
            -> std::optional<core::SceneAsset> {
            if (auto asset = CSharpResourceBridge::instance().resolveSceneByHash(id.raw_hash())) {
                applySpawnTransform(*asset, position, rotation);
                return asset;
            }
            if (auto asset = CSharpResourceBridge::instance().resolveModelUnitByHash(
                    id.raw_hash(), id, position, rotation))
                return asset;
            return tryOtherUnitAssetLoader(scene, id, position, rotation);
        };
        core::SceneAssetLoaderRegistry::instance().registerLoader(std::move(loader));
        core::SceneAssetLoaderRegistry::instance().registerPathUnitAssetLoader(
            LoaderId,
            [](const core::Scene&, const std::string& path, core::math::Vector3 position,
               core::math::Quaternion rotation) -> std::optional<core::SceneAsset> {
                auto asset = CSharpResourceBridge::instance().resolveUnitByPath(path);
                if (!asset) return std::nullopt;
                applySpawnTransform(*asset, position, rotation);
                return asset;
            },
            BridgeLoaderPriority);
        render::model::registerModelAssetProvider(LoaderId, &provideBuiltModel,
                                                  BridgeLoaderPriority);
        render::registerTextureAssetProvider(LoaderId, &provideBuiltTexture, BridgeLoaderPriority);
        core::registerMaterialAssetProvider(LoaderId, &provideBuiltMaterial, BridgeLoaderPriority);
        m_impl->loaderRegistered = true;
    }

    void CSharpResourceBridge::detachSource(const std::shared_ptr<CSharpPackageSource>& source) {
        std::lock_guard lock(m_impl->mutex);
        std::erase_if(m_impl->entries, [&](const Impl::Entry& entry) {
            const auto active = entry.source.lock();
            return !active || active == source;
        });
        if (m_impl->loaderRegistered) render::notifyTextureAssetProviderChanged();
        if (!m_impl->entries.empty() || !m_impl->loaderRegistered) return;
        core::SceneAssetLoaderRegistry::instance().unregisterLoader(LoaderId);
        render::model::unregisterModelAssetProvider(LoaderId);
        render::unregisterTextureAssetProvider(LoaderId);
        core::unregisterMaterialAssetProvider(LoaderId);
        m_impl->loaderRegistered = false;
    }

    std::optional<BuiltResource> CSharpResourceBridge::resolve(std::string_view path,
                                                               ResourceType type) {
        return resolve(path, type, {});
    }

    std::optional<BuiltResource> CSharpResourceBridge::resolve(
        std::string_view path, ResourceType type,
        const core::package::ResourceResolveContext& context) {
        const auto extension = extensionFor(type);
        if (!extension) return std::nullopt;
        return resolve(path, *extension, type, context);
    }

    std::optional<BuiltResource> CSharpResourceBridge::resolve(
        std::string_view path, std::string_view extension, ResourceType expectedType) {
        return resolve(path, extension, expectedType, {});
    }

    std::optional<BuiltResource> CSharpResourceBridge::resolve(
        std::string_view path, std::string_view extension, ResourceType expectedType,
        const core::package::ResourceResolveContext& context) {
        auto resolved = resolveWithSource(path, extension, expectedType, context);
        if (!resolved) return std::nullopt;
        return std::move(resolved->resource);
    }

    std::optional<ResolvedBuiltResource> CSharpResourceBridge::resolveWithSource(
        std::string_view path, std::string_view extension, ResourceType expectedType,
        const core::package::ResourceResolveContext& context) {
        if (path.empty() || extension.empty()) return std::nullopt;
        auto outcome = m_impl->resolvePath(path, extension, expectedType, context);
        if (!outcome.found) return std::nullopt;
        return ResolvedBuiltResource{std::move(outcome.resource), std::move(outcome.identity)};
    }

    std::optional<render::model::ModelAsset> CSharpResourceBridge::resolveModel(std::string_view path) {
        return resolveModel(path, "model", {});
    }

    std::optional<render::model::ModelAsset> CSharpResourceBridge::resolveModel(
        std::string_view path, std::string_view extension) {
        return resolveModel(path, extension, {});
    }

    std::optional<render::model::ModelAsset> CSharpResourceBridge::resolveModel(
        std::string_view path, std::string_view extension,
        const core::package::ResourceResolveContext& context) {
        auto resolved = resolveWithSource(path, extension, ResourceType::Model, context);
        if (!resolved || !resolved->resource.model) return std::nullopt;
        return *resolved->resource.model;
    }

    std::optional<BuiltTexture> CSharpResourceBridge::resolveTexture(std::string_view path) {
        return resolveTexture(path, {});
    }

    std::optional<BuiltTexture> CSharpResourceBridge::resolveTexture(
        std::string_view path, const core::package::ResourceResolveContext& context) {
        auto resolved = resolveWithSource(path, "texture", ResourceType::Texture, context);
        if (!resolved || !resolved->resource.texture) return std::nullopt;
        return *resolved->resource.texture;
    }

    std::optional<core::SceneAssetMaterial> CSharpResourceBridge::resolveMaterial(std::string_view path) {
        return resolveMaterial(path, {});
    }

    std::optional<core::SceneAssetMaterial> CSharpResourceBridge::resolveMaterial(
        std::string_view path, const core::package::ResourceResolveContext& context) {
        auto resolved = resolveWithSource(path, "material", ResourceType::Material, context);
        if (!resolved || !resolved->resource.material) return std::nullopt;
        auto material = *resolved->resource.material;
        material.resolvedSource = resolved->identity;
        return material;
    }

    std::optional<core::SceneAsset> CSharpResourceBridge::resolveScene(std::string_view path) {
        return resolveScene(path, {});
    }

    std::optional<core::SceneAsset> CSharpResourceBridge::resolveScene(
        std::string_view path, const core::package::ResourceResolveContext& context) {
        auto resolved = resolveWithSource(path, "scene", ResourceType::Scene, context);
        if (!resolved || !resolved->resource.scene)
            return resolvePrefab(path, context);
        auto scene = *resolved->resource.scene;
        scene.resolvedSource = resolved->identity;
        return scene;
    }

    std::optional<core::SceneAsset> CSharpResourceBridge::resolvePrefab(std::string_view path) {
        return resolvePrefab(path, {});
    }

    std::optional<core::SceneAsset> CSharpResourceBridge::resolvePrefab(
        std::string_view path, const core::package::ResourceResolveContext& context) {
        auto resolved = resolveWithSource(path, "prefab", ResourceType::Prefab, context);
        if (!resolved || !resolved->resource.scene) return std::nullopt;
        auto prefab = *resolved->resource.scene;
        prefab.resolvedSource = resolved->identity;
        return prefab;
    }

    std::optional<core::SceneAsset> CSharpResourceBridge::resolveSceneAsset(std::string_view path) {
        return resolveSceneAsset(path, {});
    }

    std::optional<core::SceneAsset> CSharpResourceBridge::resolveSceneAsset(
        std::string_view path, const core::package::ResourceResolveContext& context) {
        if (auto scene = resolveScene(path, context)) return scene;
        return resolvePrefab(path, context);
    }

    std::optional<core::ResolvedMaterialAsset> CSharpResourceBridge::resolveMaterialByName(
        uint64_t nameHash, const core::package::ResourceResolveContext& context) {
        if (nameHash == 0) return std::nullopt;
        const uint64_t extHash = textHash("material");
        const auto views = m_impl->orderedSources();

        const std::string& parentMountId = context.parent.mountId;
        const SourceView* parentView = nullptr;
        if (!parentMountId.empty()) {
            const auto it = std::find_if(views.begin(), views.end(),
                                         [&](const SourceView& view) {
                                             return view.mountId == parentMountId;
                                         });
            if (it != views.end()) parentView = &*it;
        }
        std::optional<core::ResolvedMaterialAsset> found;
        auto search = [&](const SourceView& view) {
            if (found || !view.enabled || !view.source) return;
            for (const auto& ref : view.source->findByExtension(extHash)) {
                if (!view.source->hasBuiltResource(ref.path_hash, extHash, ResourceType::Material))
                    continue;
                auto resource = view.source->readResource(ref.path_hash, extHash);
                if (!resource || resource->type != ResourceType::Material ||
                    !resource->material)
                    continue;
                if (resource->material->name.raw_hash() != nameHash) continue;
                core::ResolvedMaterialAsset result{*resource->material, {}};
                result.source = core::package::ResourceIdentity{
                    view.mountId, view.generation, {}, ref.path_hash, extHash, {}};
                result.asset.resolvedSource = result.source;
                found = std::move(result);
                return;
            }
        };
        if (parentView) search(*parentView);
        for (const auto& view : views) {
            if (parentView && &view == parentView) continue;
            if (!parentMountId.empty() && view.mountId == parentMountId) continue;
            search(view);
            if (found) break;
        }
        return found;
    }

    std::optional<core::SceneAsset> CSharpResourceBridge::resolveSceneByHash(uint64_t pathHash) {
        if (pathHash == 0) return std::nullopt;
        const uint64_t extHash = textHash("scene");
        auto outcome = m_impl->resolveByHash(pathHash, extHash, ResourceType::Scene, {});
        if (!outcome.found || !outcome.resource.scene) return std::nullopt;
        auto scene = *outcome.resource.scene;
        scene.resolvedSource = outcome.identity;
        return scene;
    }

    std::optional<core::SceneAsset> CSharpResourceBridge::resolveModelUnitByHash(
            uint64_t pathHash, core::Idstring id, core::math::Vector3 position,
            core::math::Quaternion rotation) {
        if (pathHash == 0) return std::nullopt;
        const uint64_t extHash = textHash("model");
        auto outcome = m_impl->resolveByHash(pathHash, extHash, ResourceType::Model, {});
        if (!outcome.found || !outcome.resource.model) return std::nullopt;
        return makeModelUnitAsset(*this, *outcome.resource.model, outcome.identity, id,
                                  position, rotation);
    }

    std::optional<core::SceneAsset> CSharpResourceBridge::resolveUnitByPath(std::string_view path) {
        if (path.empty()) return std::nullopt;
        if (auto scene = resolveScene(path)) return scene;
        auto resolved = resolveWithSource(path, "model", ResourceType::Model, {});
        if (!resolved || !resolved->resource.model) return std::nullopt;
        return makeModelUnitAsset(*this, *resolved->resource.model, resolved->identity,
                                  core::Idstring(std::string(path)), {}, {});
    }

    bool CSharpResourceBridge::hasSceneByHash(uint64_t pathHash) const {
        if (pathHash == 0) return false;
        const uint64_t extHash = textHash("scene");
        for (const auto& view : m_impl->orderedSources()) {
            if (view.enabled && view.source &&
                view.source->hasBuiltResource(pathHash, extHash, ResourceType::Scene))
                return true;
        }
        return false;
    }

    bool CSharpResourceBridge::hasModelByHash(uint64_t pathHash) const {
        if (pathHash == 0) return false;
        const uint64_t extHash = textHash("model");
        for (const auto& view : m_impl->orderedSources()) {
            if (view.enabled && view.source &&
                view.source->hasBuiltResource(pathHash, extHash, ResourceType::Model))
                return true;
        }
        return false;
    }

    bool CSharpResourceBridge::hasSpawnableByHash(uint64_t pathHash) const {
        return hasSceneByHash(pathHash) || hasModelByHash(pathHash);
    }

    std::size_t CSharpResourceBridge::activeSourceCount() const {
        return m_impl->sourceCount();
    }
}
