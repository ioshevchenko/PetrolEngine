#ifndef PETROLENGINE_RENDERTEMPLATETABLE_HPP
#define PETROLENGINE_RENDERTEMPLATETABLE_HPP

#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace render::shader {

    struct ShaderVariable {
        std::string name;
        std::string type;       // "texture", "scalar", "vector3"
        std::string uiName;
        std::string defaultVal;
        bool expectsGammaCorrected = false;
    };

    struct RenderMethod {
        std::string name;
        std::string platforms;
        std::string requiredCaps;
    };

    struct RenderTechnique {
        std::string name;       // "default", "shadow_caster"
        std::vector<RenderMethod> methods;
    };

    struct RenderTemplate {
        std::string fullName;
        std::string category;                    // "generic", "decal", "effect", ...
        std::vector<std::string> featureFlags;   // ["DIFFUSE_TEXTURE", "NORMALMAP", ...]
        std::vector<ShaderVariable> variables;
        std::vector<RenderTechnique> techniques;
    };

    // Neutral render-template table. External format decoders populate this table
    // through the decoder seam below.
    class RenderTemplateTable {
    public:
        void add(RenderTemplate tmpl);
        const RenderTemplate* find(uint64_t nameHash) const;
        const RenderTemplate* find(const std::string& name) const;
        const auto& templates() const { return m_templates; }
        size_t count() const { return m_templates.size(); }
        void clear() { m_templates.clear(); }

    private:
        std::unordered_map<uint64_t, RenderTemplate> m_templates;
    };

    using ExternalRenderTemplateDecoder = bool (*)(std::span<const uint8_t>, RenderTemplateTable&);

    // Registers (or clears with nullptr) the external parser. Returns the previous one.
    ExternalRenderTemplateDecoder registerExternalRenderTemplateDecoder(ExternalRenderTemplateDecoder decoder);

    // Decodes render-template bytes into `out`. Returns false when no decoder is
    // registered or the decoder rejects the bytes.
    bool decodeRenderTemplateData(std::span<const uint8_t> data, RenderTemplateTable& out);

} // namespace render::shader

#endif
