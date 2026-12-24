#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <Coral/Assembly.hpp>
#include <Coral/HostInstance.hpp>

#include "ManagedPaths.hpp"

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

    // One shared non-collectible Petrol.Api load context per process. Every mode/mount
    // collectible context resolves Petrol.Api from here, so managed component factories,
    // SceneInstance state and the Scene API share one identity across mounts and modes.
    struct SharedPetrolApi {
        std::filesystem::path runtimeDirectory;
        std::shared_ptr<CoralRuntime> runtime;
        Coral::AssemblyLoadContext context;
        Coral::ManagedAssembly* assembly = nullptr;
        Coral::Type* modeHostType = nullptr;
        Coral::Type* mountHostType = nullptr;
        Coral::Type* sceneType = nullptr;
        ~SharedPetrolApi();
    };

    [[nodiscard]] std::shared_ptr<SharedPetrolApi> acquireSharedPetrolApi(
        const std::filesystem::path& runtimeDirectory);

    // Canonicalizes and validates a managed assembly path before passing it to CoreCLR:
    // verifies it exists, is a regular .dll file, and (when allowedRoot is non-empty)
    // stays within allowedRoot after resolving symlinks and relative segments.
    [[nodiscard]] std::filesystem::path validateManagedAssemblyPath(
        const std::filesystem::path& path,
        const std::filesystem::path& allowedRoot = {});
}
