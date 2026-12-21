#pragma once

#include "Package/ResourceIdentity.hpp"

#include <cstdint>
#include <string_view>

namespace core::package {
    // Resolve through the active PackageManager's MountManager when present.
    // Returns NotFound when no MountManager is installed (legacy single-source
    // runtimes keep working through their existing path-hash reads).
    [[nodiscard]] ResolvedResource resolveActiveResource(
        std::string_view pathOrUri,
        std::string_view extension,
        const ResourceResolveContext& context = {});

    [[nodiscard]] ResolvedResource resolveActiveResourceByHash(
        uint64_t pathHash,
        uint64_t extHash,
        const ResourceResolveContext& context = {});
} // namespace core::package
