#ifndef PETROLENGINE_RENDERSTATES_HPP
#define PETROLENGINE_RENDERSTATES_HPP

#include <algorithm>
#include <string>
#include <vector>

namespace render::shader {

    enum class BlendMode {
        Opaque,
        AlphaBlend,
        Additive,
        Multiply
    };

    enum class CullMode {
        Back,
        None
    };

    struct RenderStates {
        bool depthEnable = true;
        bool depthWrite = true;
        bool alphaMask = false;
        float alphaRef = 0.5f;
        BlendMode blendMode = BlendMode::Opaque;
        CullMode cullMode = CullMode::Back;
        bool colorWriteAlpha = true;
    };

    inline bool hasFlag(const std::vector<std::string>& flags, const std::string& flag) {
        return std::find(flags.begin(), flags.end(), flag) != flags.end();
    }

    inline RenderStates resolveRenderStates(const std::string& category,
                                            const std::vector<std::string>& flags) {
        RenderStates rs;

        if (category == "gui") {
            rs.depthEnable = false;
            rs.depthWrite = false;
            rs.blendMode = BlendMode::AlphaBlend;
        } else if (category == "effect") {
            rs.depthWrite = false;
            if (hasFlag(flags, "BLEND_ADD"))
                rs.blendMode = BlendMode::Additive;
            else if (hasFlag(flags, "BLEND_MUL"))
                rs.blendMode = BlendMode::Multiply;
            else
                rs.blendMode = BlendMode::AlphaBlend;
        } else if (category == "opacity") {
            rs.depthWrite = false;
            rs.blendMode = BlendMode::AlphaBlend;
        } else if (category == "decal") {
            rs.depthWrite = false;
            rs.blendMode = BlendMode::AlphaBlend;
        }

        if (hasFlag(flags, "TRANSPARENT")) {
            rs.depthWrite = false;
            rs.blendMode = BlendMode::AlphaBlend;
        }

        if (hasFlag(flags, "ALPHA_MASKED"))
            rs.alphaMask = true;

        if (hasFlag(flags, "DOUBLE_SIDED"))
            rs.cullMode = CullMode::None;

        return rs;
    }

}

#endif
