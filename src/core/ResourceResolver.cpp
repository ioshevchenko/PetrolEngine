#include "ResourceResolver.hpp"

#include "manager/PackageManager.hpp"
#include "Package/MountManager.hpp"

namespace core::package {
    ResolvedResource resolveActiveResource(std::string_view pathOrUri,
                                           std::string_view extension,
                                           const ResourceResolveContext& context) {
        if (auto* packages = manager::PackageManager::instance()) {
            if (auto* mounts = packages->mountManager())
                return mounts->resolve(pathOrUri, extension, context);
        }
        ResolvedResource result;
        result.status = ResourceResolveStatus::NotFound;
        return result;
    }

    ResolvedResource resolveActiveResourceByHash(uint64_t pathHash,
                                                 uint64_t extHash,
                                                 const ResourceResolveContext& context) {
        if (auto* packages = manager::PackageManager::instance()) {
            if (auto* mounts = packages->mountManager())
                return mounts->resolveHash(pathHash, extHash, context);
        }
        ResolvedResource result;
        result.status = ResourceResolveStatus::NotFound;
        return result;
    }
} // namespace core::package
