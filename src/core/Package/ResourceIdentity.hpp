#pragma once

#include "ResourceUri.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace core::package {
    class IPackageSource;

    // Neutral identity of one resolved resource. The mount id and local resource
    // identity/hash stay separate: the original Diesel pathHash is never replaced
    // by a hash of the full URI. Generation changes when a source is remounted or
    // re-enabled, which keeps CPU/GPU caches from serving stale data.
    struct ResourceIdentity {
        std::string mountId;
        uint64_t generation = 0;
        std::string path;
        uint64_t pathHash = 0;
        uint64_t extHash = 0;
        // Optional variant discriminator (for example texture load parameters).
        std::string variant;

        [[nodiscard]] bool valid() const noexcept { return !mountId.empty(); }

        [[nodiscard]] bool operator==(const ResourceIdentity& other) const noexcept {
            return mountId == other.mountId &&
                   generation == other.generation &&
                   path == other.path &&
                   pathHash == other.pathHash &&
                   extHash == other.extHash &&
                   variant == other.variant;
        }
        [[nodiscard]] bool operator!=(const ResourceIdentity& other) const noexcept {
            return !(*this == other);
        }

        // Compact, collision-safe string usable as a cache key. It keeps mount id,
        // source generation, local path/hash, extension hash and variant distinct.
        [[nodiscard]] std::string cacheKey() const;
        [[nodiscard]] std::string canonicalUri() const;
    };

    struct ResourceIdentityHash {
        [[nodiscard]] std::size_t operator()(const ResourceIdentity& identity) const noexcept;
    };

    // Context propagated explicitly through dependency resolution (scene -> model
    // -> material -> texture). No global current-mount variable and no thread_local
    // is involved, so nested, parallel and deferred loads keep their own context.
    struct ResourceResolveContext {
        // Identity of the resource that referenced the dependency being resolved.
        // Its mount is searched first; fallback uses the regular mount order and
        // excludes the already tried source. An empty parent means legacy lookup.
        ResourceIdentity parent;

        [[nodiscard]] bool hasParent() const noexcept { return parent.valid(); }
        [[nodiscard]] static ResourceResolveContext from(const ResourceIdentity& identity) {
            return ResourceResolveContext{identity};
        }
    };

    enum class ResourceResolveStatus {
        Found,
        NotFound,
        InvalidUri,
        MountNotFound,
        MountDisabled,
        ReadError,
    };

    struct ResolvedResource {
        ResourceResolveStatus status = ResourceResolveStatus::NotFound;
        ResourceIdentity identity;
        std::shared_ptr<IPackageSource> source;
        std::string error;

        [[nodiscard]] bool found() const noexcept {
            return status == ResourceResolveStatus::Found && source && identity.valid();
        }
        [[nodiscard]] ResourceResolveContext asContext() const {
            return ResourceResolveContext::from(identity);
        }
    };

} // namespace core::package
