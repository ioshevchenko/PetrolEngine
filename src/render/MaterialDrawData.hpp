#pragma once

#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

#include "core/MaterialParam.hpp"

namespace render {
    // Non-owning per-draw material view. Pointers reference the owning
    // MeshInstance::AtomMaterial and stay valid for the duration of the render pass.
    struct MaterialDrawData {
        std::string_view shader;       // explicit neutral shader id, or empty for legacy
        const std::vector<std::string>* flags = nullptr;
        uint64_t legacyTemplateHash = 0;
        const std::vector<std::pair<std::string, std::string>>* textures = nullptr;
        const std::vector<core::MaterialParamValue>* params = nullptr;
        float intensity = 1.0f;
        float alphaRef = 0.5f;
        bool colorPass = true;

        [[nodiscard]] bool hasShader() const {
            return !shader.empty() || legacyTemplateHash != 0;
        }
    };
}
