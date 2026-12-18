#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ShaderDesc.hpp"
#include "ShaderRoot.hpp"

namespace render::shader {
    // Hashes rootId + relative path + content for every source file under all roots
    // (.slang, .h, .hpp, shaders.json, pipelines.xml). Independent of the render device
    // so tests can verify multi-root invalidation without creating a GPU device.
    std::string computeShaderSourceFingerprint(const std::vector<ShaderRoot>& roots);

    // Stable shader bytecode cache identity. Includes the cache format version, source
    // fingerprint, root, module, entry, stage, target, sorted specializations and sorted
    // defines (NAME and NAME=VALUE forms).
    uint64_t computeShaderCacheKey(const std::string& sourceFingerprint,
                                   const std::string& rootId,
                                   const std::string& module,
                                   const std::string& entry,
                                   int stage,
                                   int target,
                                   const std::vector<TypeSpecialization>& specializations,
                                   const std::vector<std::string>& defines = {});
}
