#ifndef PETROLENGINE_PIPELINECONFIG_HPP
#define PETROLENGINE_PIPELINECONFIG_HPP

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace render::shader {

    struct SamplerPreset {
        std::string minFilter = "linear";
        std::string magFilter = "linear";
        std::string mipFilter = "linear";
        std::string addressU  = "clamp";
        std::string addressV  = "clamp";
        int maxAnisotropy     = 1;
    };

    struct RenderStateDesc {
        bool depthEnable      = true;
        bool depthWrite       = true;
        std::string depthFunc = "less_equal";
        std::string cullMode  = "back";
        bool blendEnable      = false;
        std::string srcBlend  = "one";
        std::string dstBlend  = "zero";
        bool colorWrite       = true;
        float depthBias       = 0.f;
        float slopeBias       = 0.f;
    };

    // Legacy alias kept for pipelines.xml and the temporary Diesel category adapter.
    using RenderStatePreset = RenderStateDesc;

    struct InputElement {
        int index      = 0;
        int components = 3;
        std::string type = "float32";
    };

    struct PipelineDesc {
        std::string module;
        std::string vsEntry = "vertexMain";
        std::string psEntry = "fragmentMain";
        std::string renderStates;
        std::string topology = "triangle_strip";
        std::unordered_map<std::string, std::string> samplers;
        std::unordered_map<std::string, std::string> variables;
        std::vector<InputElement> inputLayout;
        std::string templateName;
        // "kind" classifies how the pipeline is driven so call sites can validate a
        // template-resolved pipeline is theirs to use ("gui_quad" = procedural 4-vertex
        // quad sharing the GUI Constants buffer; "vb" = needs a vertex buffer).
        std::string kind = "gui_quad";
        // Which shared constant buffer the renderer binds to this pipeline's static
        // "Constants"/"MeshCB" slot: "shared" (GUI quad CB), "ortho" (text), "mesh",
        // or "" (none — the pipeline gets a per-instance CB elsewhere).
        std::string cbuffer;
    };

    struct TechniqueDesc {
        std::string renderStates;
    };

    struct FlagOverride {
        std::string renderStates;
        std::string cullMode;
    };

    struct CategoryDesc {
        std::string module;
        std::unordered_map<std::string, TechniqueDesc> techniques;
        std::unordered_map<std::string, std::string> samplers;
        std::unordered_map<std::string, FlagOverride> flagOverrides;
    };

    class PipelineConfig {
    public:
        bool load(const std::filesystem::path& jsonPath);

        const SamplerPreset* samplerPreset(const std::string& name) const;
        const RenderStatePreset* renderStatePreset(const std::string& name) const;
        const PipelineDesc* pipeline(const std::string& name) const;
        const CategoryDesc* category(const std::string& name) const;

        const auto& pipelines() const { return m_pipelines; }
        const auto& categories() const { return m_categories; }

        const std::string* pipelineForTemplate(const std::string& templateName) const;

    private:
        std::unordered_map<std::string, SamplerPreset> m_samplerPresets;
        std::unordered_map<std::string, RenderStatePreset> m_renderStatePresets;
        std::unordered_map<std::string, PipelineDesc> m_pipelines;
        std::unordered_map<std::string, CategoryDesc> m_categories;
        std::unordered_map<std::string, std::string> m_templateToPipeline;
    };

}

#endif
