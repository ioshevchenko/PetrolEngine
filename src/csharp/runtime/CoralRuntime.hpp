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
}
