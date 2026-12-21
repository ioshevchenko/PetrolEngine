#include "PipelineConfig.hpp"

#include <cstdio>
#include <cstring>
#include <pugixml.hpp>

namespace render::shader {

    static bool toBool(const char* s, bool def = false) {
        if (!s || !*s) return def;
        return std::strcmp(s, "true") == 0 || std::strcmp(s, "1") == 0;
    }

    bool PipelineConfig::load(const std::filesystem::path& xmlPath) {
        pugi::xml_document doc;
        auto result = doc.load_file(xmlPath.c_str());
        if (!result) {
            std::printf("[PipelineConfig] Cannot load %s: %s\n",
                        xmlPath.string().c_str(), result.description());
            return false;
        }

        auto root = doc.child("shader_system");
        if (!root) {
            std::printf("[PipelineConfig] Missing <shader_system> root\n");
            return false;
        }

        for (auto node : root.child("sampler_presets").children("sampler")) {
            SamplerPreset p;
            p.minFilter = node.attribute("min_filter").as_string("linear");
            p.magFilter = node.attribute("mag_filter").as_string("linear");
            p.mipFilter = node.attribute("mip_filter").as_string("linear");
            p.addressU  = node.attribute("address_u").as_string("clamp");
            p.addressV  = node.attribute("address_v").as_string("clamp");
            p.maxAnisotropy = node.attribute("max_anisotropy").as_int(1);
            m_samplerPresets[node.attribute("name").as_string()] = p;
        }

        for (auto node : root.child("render_state_presets").children("states")) {
            RenderStatePreset p;
            p.depthEnable = toBool(node.attribute("depth_enable").as_string(), true);
            p.depthWrite  = toBool(node.attribute("depth_write").as_string(), true);
            p.depthFunc   = node.attribute("depth_func").as_string("less_equal");
            p.cullMode    = node.attribute("cull_mode").as_string("back");
            p.blendEnable = toBool(node.attribute("blend_enable").as_string(), false);
            p.srcBlend    = node.attribute("src_blend").as_string("one");
            p.dstBlend    = node.attribute("dst_blend").as_string("zero");
            p.colorWrite  = toBool(node.attribute("color_write").as_string(), true);
            p.depthBias   = node.attribute("depth_bias").as_float(0.f);
            p.slopeBias   = node.attribute("slope_bias").as_float(0.f);
            m_renderStatePresets[node.attribute("name").as_string()] = p;
        }

        for (auto node : root.child("pipelines").children("pipeline")) {
            PipelineDesc p;
            p.module   = node.attribute("module").as_string();
            p.vsEntry  = node.attribute("vs_entry").as_string("vertexMain");
            p.psEntry  = node.attribute("ps_entry").as_string("fragmentMain");
            p.renderStates = node.attribute("render_states").as_string("opaque");
            p.topology = node.attribute("topology").as_string("triangle_strip");

            p.kind    = node.attribute("kind").as_string("gui_quad");
            p.cbuffer = node.attribute("cbuffer").as_string();

            for (auto s : node.children("sampler"))
                p.samplers[s.attribute("resource").as_string()] =
                    s.attribute("preset").as_string();

            for (auto v : node.children("variable"))
                p.variables[v.attribute("resource").as_string()] =
                    v.attribute("type").as_string("static");

            for (auto ie : node.children("input")) {
                InputElement e;
                e.index      = ie.attribute("index").as_int(0);
                e.components = ie.attribute("components").as_int(3);
                e.type       = ie.attribute("type").as_string("float32");
                p.inputLayout.push_back(e);
            }

            const std::string pipeName = node.attribute("name").as_string();
            m_pipelines[pipeName] = p;
        }

        std::printf("[PipelineConfig] Loaded %zu pipelines, "
                    "%zu render presets, %zu sampler presets\n",
                    m_pipelines.size(),
                    m_renderStatePresets.size(), m_samplerPresets.size());
        return true;
    }

    const SamplerPreset* PipelineConfig::samplerPreset(const std::string& name) const {
        auto it = m_samplerPresets.find(name);
        return it != m_samplerPresets.end() ? &it->second : nullptr;
    }

    const RenderStatePreset* PipelineConfig::renderStatePreset(const std::string& name) const {
        auto it = m_renderStatePresets.find(name);
        return it != m_renderStatePresets.end() ? &it->second : nullptr;
    }

    const PipelineDesc* PipelineConfig::pipeline(const std::string& name) const {
        auto it = m_pipelines.find(name);
        return it != m_pipelines.end() ? &it->second : nullptr;
    }

}
