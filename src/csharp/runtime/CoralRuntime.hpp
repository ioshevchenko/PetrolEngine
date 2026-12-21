#pragma once

#include <filesystem>
#include <memory>

#include <Coral/HostInstance.hpp>

namespace csharp {
    // One CoreCLR/Coral bootstrap per process: Coral's managed dispatch tables are global,
    // so every C# consumer (game modes, mounts) shares this runtime instance.
    struct CoralRuntime {
        explicit CoralRuntime(const std::filesystem::path& directory);
        ~CoralRuntime();

        CoralRuntime(const CoralRuntime&) = delete;
        CoralRuntime& operator=(const CoralRuntime&) = delete;

        const std::filesystem::path directory;
        Coral::HostInstance host;
    };

    [[nodiscard]] std::shared_ptr<CoralRuntime> acquireCoralRuntime(const std::filesystem::path& directory);

    // Canonicalizes and validates a managed assembly path before passing it to CoreCLR:
    // verifies it exists, is a regular .dll file, and (when allowedRoot is non-empty)
    // stays within allowedRoot after resolving symlinks and relative segments.
    [[nodiscard]] std::filesystem::path validateManagedAssemblyPath(
        const std::filesystem::path& path,
        const std::filesystem::path& allowedRoot = {});
}
