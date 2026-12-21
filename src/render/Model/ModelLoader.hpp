#ifndef PETROLENGINE_MODEL_LOADER_HPP
#define PETROLENGINE_MODEL_LOADER_HPP

#include "ModelAsset.hpp"
#include "core/Package/ResourceIdentity.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace render::model {

// Importer seam: core owns the neutral ModelAsset; external modules can register
// process-wide decoders for their binary formats.
// Decoders are tried in descending priority order; a decoder returns std::nullopt
// when the bytes do not belong to its format.
using ModelDecoder = std::optional<ModelAsset> (*)(std::span<const uint8_t>);
using ExternalModelDecoder = ModelDecoder;

// Registers (or replaces) a decoder under `id`. Higher priority is tried first.
void registerModelDecoder(std::string_view id, ModelDecoder decoder, int priority = 0);

// Removes the decoder registered under `id`. Returns true when one was removed.
bool unregisterModelDecoder(std::string_view id);

// Decodes model bytes through the registered decoders in priority order. Returns
// the first successful result, or std::nullopt when none accepts the bytes.
std::optional<ModelAsset> decodeModelBytes(std::span<const uint8_t> bytes);

// Resource-path model seam: a package layer that already owns a canonical
// ModelAsset (for example a mounted script-built resource) can publish it here so
// engine loaders consume it without raw on-disk bytes. Providers are tried in
// descending priority order and return std::nullopt to decline a path/extension.
using ModelAssetProvider = std::optional<ModelAsset> (*)(std::string_view path, std::string_view extension);

// Context-aware variant. The returned ResourceIdentity records the actual source
// (mount id + generation + local hashes) so downstream materials/textures inherit
// the right mount context and caches distinguish same-named mounted resources.
struct ResolvedModelAsset {
    ModelAsset asset;
    core::package::ResourceIdentity source;
};
using ModelAssetContextProvider = std::optional<ResolvedModelAsset> (*)(
    std::string_view path,
    std::string_view extension,
    const core::package::ResourceResolveContext& context);

// Registers (or replaces) a provider under `id`. Higher priority is tried first.
void registerModelAssetProvider(std::string_view id, ModelAssetProvider provider, int priority = 0);
void registerModelAssetProvider(std::string_view id, ModelAssetContextProvider provider, int priority = 0);

// Removes the provider registered under `id`. Returns true when one was removed.
bool unregisterModelAssetProvider(std::string_view id);

// Resolves a canonical ModelAsset for `path`/`extension` through the registered
// providers in priority order. Returns std::nullopt when no provider claims it.
std::optional<ModelAsset> resolveModelAsset(std::string_view path, std::string_view extension = "model",
                                            const core::package::ResourceResolveContext& context = {});
std::optional<ResolvedModelAsset> resolveModelAssetWithSource(
    std::string_view path, std::string_view extension = "model",
    const core::package::ResourceResolveContext& context = {});

} // namespace render::model

#endif
