#pragma once

#include "SceneAsset.hpp"
#include "core/Package/ResourceIdentity.hpp"

#include <optional>
#include <string_view>

namespace core {
    // Resource-path material seam: package layers that already own a canonical
    // SceneAssetMaterial (for example a mounted script-built material) publish it here so
    // scene/asset loaders consume materials through the ordinary path.
    using MaterialAssetProvider = std::optional<SceneAssetMaterial> (*)(
        std::string_view path, std::string_view extension);

    struct ResolvedMaterialAsset {
        SceneAssetMaterial asset;
        core::package::ResourceIdentity source;
    };
    using MaterialAssetContextProvider = std::optional<ResolvedMaterialAsset> (*)(
        std::string_view path,
        std::string_view extension,
        const core::package::ResourceResolveContext& context);

    // Registers (or replaces) a provider under `id`. Higher priority is tried first.
    // Provider registry storage lives in PetrolEngine.dll so external C++ modules and
    // the shared Scene implementation observe the same registrations.
    void registerMaterialAssetProvider(std::string_view id, MaterialAssetProvider provider,
                                       int priority = 0);
    void registerMaterialAssetProvider(std::string_view id, MaterialAssetContextProvider provider,
                                       int priority = 0);
    bool unregisterMaterialAssetProvider(std::string_view id);

    // Resolves a canonical material for `path`/`extension` through the registered providers
    // in priority order. Returns std::nullopt when no provider claims the path.
    std::optional<SceneAssetMaterial> resolveMaterialAsset(
            std::string_view path, std::string_view extension = "material",
            const core::package::ResourceResolveContext& context = {});
    std::optional<ResolvedMaterialAsset> resolveMaterialAssetWithSource(
            std::string_view path, std::string_view extension = "material",
            const core::package::ResourceResolveContext& context = {});
}
