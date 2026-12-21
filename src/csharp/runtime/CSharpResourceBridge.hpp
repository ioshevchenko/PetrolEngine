#pragma once

#include "CSharpMount.hpp"
#include "core/Package/ResourceIdentity.hpp"
#include "render/Model/ModelAsset.hpp"
#include "render/TextureAssetProvider.hpp"
#include "world/MaterialAssetProvider.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

namespace csharp {
    struct ResolvedBuiltResource {
        BuiltResource resource;
        core::package::ResourceIdentity identity;
    };

    // Process-local bridge between mounted C# package sources and neutral engine loading.
    //
    // CSharpGameMount mounts/unmounts register their source with this bridge. While at least
    // one C# source is active, the bridge keeps a neutral SceneAssetLoader registered under
    // LoaderId in core::SceneAssetLoaderRegistry and neutral providers in
    // render::model / render / core. Normal loading paths consult the active C# sources in
    // MountManager order (priority, then newest-at-equal-priority) and honor explicit
    // mount://<id>/<path> URIs without falling back to another mount. Context-aware provider
    // seams propagate the parent resource mount so dependencies search their actual source
    // first and preserve fallback inheritance.
    //
    // Resolved resources are owned copies (the lazy cache stays inside CSharpPackageSource).
    // Unmount removes the source from the bridge; outstanding copies remain valid, while new
    // bridge resolutions after the last unmount return std::nullopt.
    class CSharpResourceBridge {
    public:
        static constexpr std::string_view LoaderId = "csharp-mounts";

        static CSharpResourceBridge& instance();

        CSharpResourceBridge(const CSharpResourceBridge&) = delete;
        CSharpResourceBridge& operator=(const CSharpResourceBridge&) = delete;

        // Canonical resource extension lookup: Model -> "model", Texture -> "texture",
        // Material -> "material", Scene -> "scene". Unsupported types return std::nullopt.
        [[nodiscard]] std::optional<BuiltResource> resolve(std::string_view path, ResourceType type);
        [[nodiscard]] std::optional<BuiltResource> resolve(
            std::string_view path, ResourceType type,
            const core::package::ResourceResolveContext& context);

        // Explicit-extension lookup; the returned resource must match expectedType.
        [[nodiscard]] std::optional<BuiltResource> resolve(std::string_view path,
                                                           std::string_view extension,
                                                           ResourceType expectedType);
        [[nodiscard]] std::optional<BuiltResource> resolve(
            std::string_view path, std::string_view extension, ResourceType expectedType,
            const core::package::ResourceResolveContext& context);

        [[nodiscard]] std::optional<ResolvedBuiltResource> resolveWithSource(
            std::string_view path, std::string_view extension, ResourceType expectedType,
            const core::package::ResourceResolveContext& context = {});

        [[nodiscard]] std::optional<render::model::ModelAsset> resolveModel(std::string_view path);
        [[nodiscard]] std::optional<render::model::ModelAsset>
            resolveModel(std::string_view path, std::string_view extension);
        [[nodiscard]] std::optional<render::model::ModelAsset> resolveModel(
            std::string_view path, std::string_view extension,
            const core::package::ResourceResolveContext& context);
        [[nodiscard]] std::optional<BuiltTexture> resolveTexture(std::string_view path);
        [[nodiscard]] std::optional<BuiltTexture> resolveTexture(
            std::string_view path, const core::package::ResourceResolveContext& context);
        [[nodiscard]] std::optional<core::SceneAssetMaterial> resolveMaterial(std::string_view path);
        [[nodiscard]] std::optional<core::SceneAssetMaterial> resolveMaterial(
            std::string_view path, const core::package::ResourceResolveContext& context);
        [[nodiscard]] std::optional<core::SceneAsset> resolveScene(std::string_view path);
        [[nodiscard]] std::optional<core::SceneAsset> resolveScene(
            std::string_view path, const core::package::ResourceResolveContext& context);
        [[nodiscard]] std::optional<core::SceneAsset> resolvePrefab(std::string_view path);
        [[nodiscard]] std::optional<core::SceneAsset> resolvePrefab(
            std::string_view path, const core::package::ResourceResolveContext& context);
        // Resolves either a Scene or Prefab resource (scene wins when both exist).
        [[nodiscard]] std::optional<core::SceneAsset> resolveSceneAsset(std::string_view path);
        [[nodiscard]] std::optional<core::SceneAsset> resolveSceneAsset(
            std::string_view path, const core::package::ResourceResolveContext& context);

        // Idstring-keyed scene/unit/model lookup (Scene::spawnUnit/spawnAsset pass hashed ids).
        [[nodiscard]] std::optional<core::SceneAsset> resolveSceneByHash(uint64_t pathHash);
        [[nodiscard]] std::optional<core::SceneAsset> resolveModelUnitByHash(
            uint64_t pathHash, core::Idstring id, core::math::Vector3 position,
            core::math::Quaternion rotation);
        [[nodiscard]] std::optional<core::SceneAsset> resolveUnitByPath(
            std::string_view path);
        [[nodiscard]] std::optional<core::ResolvedMaterialAsset> resolveMaterialByName(
            uint64_t nameHash, const core::package::ResourceResolveContext& context);
        [[nodiscard]] bool hasSceneByHash(uint64_t pathHash) const;
        [[nodiscard]] bool hasModelByHash(uint64_t pathHash) const;
        [[nodiscard]] bool hasSpawnableByHash(uint64_t pathHash) const;

        [[nodiscard]] std::size_t activeSourceCount() const;

    private:
        CSharpResourceBridge();
        ~CSharpResourceBridge();

        friend class CSharpGameMount;

        void attachSource(std::shared_ptr<CSharpPackageSource> source);
        void detachSource(const std::shared_ptr<CSharpPackageSource>& source);

        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };
}
