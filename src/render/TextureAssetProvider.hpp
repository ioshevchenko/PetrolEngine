#pragma once

#include "core/Package/ResourceIdentity.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace render {
    // Canonical CPU texture payload supplied by a resource module (for example a
    // mounted script-built texture). Formats match Petrol.TextureBuilder:
    // "rgba8", "bgra8", "rgb8", "r8" and "rgba32f". The renderer validates and
    // uploads the bytes to the GPU through the ordinary loadTexture() path.
    // `generation` identifies the provider/source epoch and lets GPU caches drop
    // stale textures after a provider or mount is replaced.
    struct TextureAsset {
        uint32_t width = 0;
        uint32_t height = 0;
        std::string format;
        std::vector<uint8_t> pixels;
        uint64_t generation = 0;
    };

    using TextureAssetProvider = std::optional<TextureAsset> (*)(
        std::string_view path, std::string_view extension);

    struct ResolvedTextureAsset {
        TextureAsset asset;
        core::package::ResourceIdentity source;
    };
    using TextureAssetContextProvider = std::optional<ResolvedTextureAsset> (*)(
        std::string_view path,
        std::string_view extension,
        const core::package::ResourceResolveContext& context);

    // Provider registry storage lives in PetrolEngine.Render.dll so external C++
    // modules and the renderer share one registry.
    void registerTextureAssetProvider(std::string_view id, TextureAssetProvider provider,
                                      int priority = 0);
    void registerTextureAssetProvider(std::string_view id, TextureAssetContextProvider provider,
                                      int priority = 0);
    bool unregisterTextureAssetProvider(std::string_view id);

    // Marks all provider-backed GPU textures stale (for example when a mounted source
    // is attached/replaced/detached while the provider id itself stays registered).
    void notifyTextureAssetProviderChanged();

    [[nodiscard]] uint64_t textureAssetProviderGeneration();

    // Resolves a canonical CPU texture for `path`/`extension` through the registered providers
    // in priority order. Returns std::nullopt when no provider claims the path.
    std::optional<TextureAsset> resolveTextureAsset(
        std::string_view path, std::string_view extension = "texture",
        const core::package::ResourceResolveContext& context = {});
    std::optional<ResolvedTextureAsset> resolveTextureAssetWithSource(
        std::string_view path, std::string_view extension = "texture",
        const core::package::ResourceResolveContext& context = {});
} // namespace render
