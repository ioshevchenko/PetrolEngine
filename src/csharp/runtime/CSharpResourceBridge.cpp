#include "CSharpResourceBridge.hpp"

#include <algorithm>
#include <mutex>
#include <utility>
#include <vector>

#include "core/Math/Hash64.hpp"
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
            default:
                return std::nullopt;
            }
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

        std::optional<render::model::ModelAsset> provideBuiltModel(std::string_view path,
                                                                   std::string_view extension) {
            return CSharpResourceBridge::instance().resolveModel(path, extension);
        }

        std::optional<core::SceneAssetMaterial> provideBuiltMaterial(std::string_view path,
                                                                     std::string_view extension) {
            auto resource = CSharpResourceBridge::instance().resolve(
                path, extension, ResourceType::Material);
            if (!resource || !resource->material) return std::nullopt;
            return *resource->material;
        }

        std::optional<render::TextureAsset> provideBuiltTexture(std::string_view path,
                                                                std::string_view extension) {
            auto resource = CSharpResourceBridge::instance().resolve(
                path, extension, ResourceType::Texture);
            if (!resource || !resource->texture) return std::nullopt;
            render::TextureAsset asset;
            asset.width = resource->texture->width;
            asset.height = resource->texture->height;
            asset.format = resource->texture->format;
            asset.pixels = resource->texture->pixels;
            return asset;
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

        std::optional<core::SceneAssetMaterial> resolveMaterialByNameInSource(
            CSharpPackageSource& source, uint64_t nameHash) {
            if (nameHash == 0) return std::nullopt;
            const uint64_t extHash = core::math::Hash64::hashString("material", 0);
            for (const auto& ref : source.findByExtension(extHash)) {
                auto resource = source.readResource(ref.path_hash, extHash);
                if (resource && resource->type == ResourceType::Material &&
                    resource->material && resource->material->name.raw_hash() == nameHash)
                    return *resource->material;
            }
            return std::nullopt;
        }

        std::optional<core::SceneAsset> makeModelUnitAsset(
            CSharpPackageSource& source, core::Idstring id,
            const render::model::ModelAsset& model, core::math::Vector3 position,
            core::math::Quaternion rotation) {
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
                // Dependencies are resolved from the mount that supplied the model first (and
                // only), so an identically named material from another mount cannot win and
                // unrelated mounts' lazy material loaders are not invoked.
                if (auto resolved = resolveMaterialByNameInSource(source, nameHash))
                    material = std::move(*resolved);
                else if (nameHash != 0)
                    material.name = core::Idstring(nameHash);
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
                // The neutral apply path synthesizes one whole-mesh render atom when no
                // explicit atoms exist; keep the material array aligned with it.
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
    }

    struct CSharpResourceBridge::Impl {
        struct Entry {
            std::weak_ptr<CSharpPackageSource> source;
        };

        mutable std::mutex mutex;
        std::vector<Entry> entries;
        bool loaderRegistered = false;

        std::vector<std::shared_ptr<CSharpPackageSource>> activeSources() const {
            std::lock_guard lock(mutex);
            std::vector<std::shared_ptr<CSharpPackageSource>> sources;
            sources.reserve(entries.size());
            for (const auto& entry : entries) {
                if (auto source = entry.source.lock()) sources.push_back(std::move(source));
            }
            return sources;
        }

        std::size_t sourceCount() const {
            std::lock_guard lock(mutex);
            std::size_t count = 0;
            for (const auto& entry : entries) {
                if (!entry.source.expired()) ++count;
            }
            return count;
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
            if (auto asset = CSharpResourceBridge::instance().resolveScene(path)) return asset;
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
        const auto extension = extensionFor(type);
        if (!extension) return std::nullopt;
        return resolve(path, *extension, type);
    }

    std::optional<BuiltResource> CSharpResourceBridge::resolve(std::string_view path,
                                                               std::string_view extension,
                                                               ResourceType expectedType) {
        if (path.empty() || extension.empty()) return std::nullopt;
        const uint64_t pathHash = core::math::Hash64::hashString(std::string(path), 0);
        const uint64_t extHash = core::math::Hash64::hashString(std::string(extension), 0);
        for (const auto& source : m_impl->activeSources()) {
            if (!source->exists(pathHash, extHash)) continue;
            auto resource = source->readResource(pathHash, extHash);
            if (!resource || resource->type != expectedType) continue;
            return resource;
        }
        return std::nullopt;
    }

    std::optional<render::model::ModelAsset> CSharpResourceBridge::resolveModel(std::string_view path) {
        return resolveModel(path, "model");
    }

    std::optional<render::model::ModelAsset> CSharpResourceBridge::resolveModel(std::string_view path,
                                                                                 std::string_view extension) {
        auto resource = resolve(path, extension, ResourceType::Model);
        if (!resource || !resource->model) return std::nullopt;
        return *resource->model;
    }

    std::optional<BuiltTexture> CSharpResourceBridge::resolveTexture(std::string_view path) {
        auto resource = resolve(path, ResourceType::Texture);
        if (!resource || !resource->texture) return std::nullopt;
        return *resource->texture;
    }

    std::optional<core::SceneAssetMaterial>
    CSharpResourceBridge::resolveMaterial(std::string_view path) {
        auto resource = resolve(path, ResourceType::Material);
        if (!resource || !resource->material) return std::nullopt;
        return *resource->material;
    }

    std::optional<core::SceneAsset> CSharpResourceBridge::resolveScene(std::string_view path) {
        auto resource = resolve(path, ResourceType::Scene);
        if (!resource || !resource->scene) return std::nullopt;
        return *resource->scene;
    }

    std::optional<core::SceneAsset> CSharpResourceBridge::resolveSceneByHash(uint64_t pathHash) {
        if (pathHash == 0) return std::nullopt;
        const uint64_t extHash = core::math::Hash64::hashString("scene", 0);
        for (const auto& source : m_impl->activeSources()) {
            if (!source->exists(pathHash, extHash)) continue;
            auto resource = source->readResource(pathHash, extHash);
            if (!resource || resource->type != ResourceType::Scene || !resource->scene) continue;
            return *resource->scene;
        }
        return std::nullopt;
    }

    std::optional<core::SceneAsset> CSharpResourceBridge::resolveModelUnitByHash(
            uint64_t pathHash, core::Idstring id, core::math::Vector3 position,
            core::math::Quaternion rotation) {
        if (pathHash == 0) return std::nullopt;
        const uint64_t extHash = core::math::Hash64::hashString("model", 0);
        for (const auto& source : m_impl->activeSources()) {
            if (!source->hasBuiltResource(pathHash, extHash, ResourceType::Model)) continue;
            auto resource = source->readResource(pathHash, extHash);
            if (!resource || resource->type != ResourceType::Model || !resource->model) continue;
            return makeModelUnitAsset(*source, id, *resource->model, position, rotation);
        }
        return std::nullopt;
    }

    bool CSharpResourceBridge::hasSceneByHash(uint64_t pathHash) const {
        if (pathHash == 0) return false;
        const uint64_t extHash = core::math::Hash64::hashString("scene", 0);
        for (const auto& source : m_impl->activeSources()) {
            if (source->hasBuiltResource(pathHash, extHash, ResourceType::Scene)) return true;
        }
        return false;
    }

    bool CSharpResourceBridge::hasModelByHash(uint64_t pathHash) const {
        if (pathHash == 0) return false;
        const uint64_t extHash = core::math::Hash64::hashString("model", 0);
        for (const auto& source : m_impl->activeSources()) {
            if (source->hasBuiltResource(pathHash, extHash, ResourceType::Model)) return true;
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
