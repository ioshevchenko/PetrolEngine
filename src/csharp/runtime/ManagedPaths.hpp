#pragma once

#include <filesystem>
#include <string>

namespace csharp {
    // Resolves a managed runtime file in <root>/bin/managed/ with a fallback to <root>/
    // (legacy flat layout used by older tests).
    [[nodiscard]] std::filesystem::path resolveManagedAssemblyPath(
        const std::filesystem::path& runtimeDirectory,
        const std::string& fileName);
}
