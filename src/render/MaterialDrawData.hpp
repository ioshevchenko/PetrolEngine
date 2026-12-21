#pragma once

#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include "core/MaterialParam.hpp"
#include "core/Package/ResourceIdentity.hpp"

namespace render {
    // Non-owning per-draw material view. Pointers reference the owning
    // MeshInstance::AtomMaterial and stay valid for the duration of the render pass.
    struct MaterialDrawData {
        std::string_view shader;       // explicit neutral shader id, or empty for legacy
        const std::vector<std::string>* flags = nullptr;
        uint64_t legacyTemplateHash = 0;
        const std::vector<std::pair<std::string, std::string>>* textures = nullptr;
        // Optional resolved texture identities (slot -> actual source + generation + hashes).
        // Keeps same-named textures from different mounts distinct in material-instance and
        // GPU texture caches, while direct and fallback resolutions share one key.
        const std::vector<std::pair<std::string, core::package::ResourceIdentity>>* textureSources = nullptr;
        // Parent mount context used to resolve a relative texture path if no resolved
        // identity was supplied for a slot.
        core::package::ResourceResolveContext dependencyContext;
        const std::vector<core::MaterialParamValue>* params = nullptr;
        float intensity = 1.0f;
        float alphaRef = 0.5f;
        bool colorPass = true;

        [[nodiscard]] bool hasShader() const {
            return !shader.empty() || legacyTemplateHash != 0;
        }
    };
}
