#pragma once

#include "CSharpMount.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>

namespace csharp {
    // Process-local bridge between mounted C# package sources and neutral engine loading.
    //
    // CSharpGameMount mounts/unmounts register their source with this bridge. While at least
    // one C# source is active, the bridge keeps a neutral SceneAssetLoader registered under
    // LoaderId in core::SceneAssetLoaderRegistry and a neutral model-asset provider in
    // render::model. Normal loading paths (Scene::load/spawnUnit/spawnAsset and
    // render::model::resolveModelAsset) consult the active C# sources for built resources
    // first and delegates to the next-highest loader/provider otherwise, so format-specific
    // loaders keep working.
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

        // Explicit-extension lookup; the returned resource must match expectedType.
        [[nodiscard]] std::optional<BuiltResource> resolve(std::string_view path,
                                                           std::string_view extension,
                                                           ResourceType expectedType);

        [[nodiscard]] std::optional<render::model::ModelAsset> resolveModel(std::string_view path);
        [[nodiscard]] std::optional<render::model::ModelAsset>
            resolveModel(std::string_view path, std::string_view extension);
        [[nodiscard]] std::optional<BuiltTexture> resolveTexture(std::string_view path);
        [[nodiscard]] std::optional<core::SceneAssetMaterial> resolveMaterial(std::string_view path);
        [[nodiscard]] std::optional<core::SceneAsset> resolveScene(std::string_view path);

        // Idstring-keyed scene/unit/model lookup (Scene::spawnUnit/spawnAsset pass hashed ids).
        [[nodiscard]] std::optional<core::SceneAsset> resolveSceneByHash(uint64_t pathHash);
        [[nodiscard]] std::optional<core::SceneAsset> resolveModelUnitByHash(
            uint64_t pathHash, core::Idstring id, core::math::Vector3 position,
            core::math::Quaternion rotation);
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
