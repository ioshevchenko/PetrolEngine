#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "PipelineConfig.hpp"
#include "core/MaterialParam.hpp"

namespace render::shader {

    struct TypeSpecialization {
        std::string typeParamName;   // "TMaterial"
        std::string concreteType;    // "DiffuseNormalMaterial"
    };

    enum class TextureFallback {
        White,
        Black,
        FlatNormal,
        Transparent
    };

    struct TextureSlotDesc {
        std::string slot;
        std::string resource;
        std::string sampler;
        TextureFallback fallback = TextureFallback::White;
    };

    enum class MaterialParamType {
        Float,
        Vec2,
        Vec3,
        Vec4
    };

    struct MaterialParamDesc {
        std::string name;
        MaterialParamType type = MaterialParamType::Float;
        uint32_t offset = 0;
        std::array<float, 4> defaultValue{0.f, 0.f, 0.f, 0.f};
    };

    struct MaterialParamsDesc {
        // Empty cbuffer name means the shader does not declare a PerMaterial cbuffer.
        std::string cbuffer;
        std::string registerName;
        std::vector<MaterialParamDesc> fields;

        [[nodiscard]] bool declared() const { return !cbuffer.empty(); }
        [[nodiscard]] uint32_t requiredSize() const;
    };

    struct RenderStatePatch {
        std::optional<bool> depthEnable;
        std::optional<bool> depthWrite;
        std::optional<std::string> depthFunc;
        std::optional<std::string> cullMode;
        std::optional<bool> blendEnable;
        std::optional<std::string> srcBlend;
        std::optional<std::string> dstBlend;
        std::optional<bool> colorWrite;
        std::optional<float> depthBias;
        std::optional<float> slopeBias;

        [[nodiscard]] bool empty() const;
        void applyTo(RenderStateDesc& desc) const;
    };

    struct ShaderVariantDesc {
        std::vector<std::string> when;
        std::vector<std::string> defines;
        bool overrideRenderStates = false;
        bool renderStatesIsPreset = false;
        std::string renderStatePreset;
        RenderStatePatch renderStatePatch;
    };

    struct MaterialShaderDesc {
        std::string name;
        std::string rootId;
        std::string module;
        std::string vertexEntry = "vertexMain";
        std::string fragmentEntry = "fragmentMain";
        std::string vertexLayout = "mesh";
        std::vector<std::string> defines;
        std::vector<TypeSpecialization> specializations;

        bool hasInlineRenderStates = false;
        RenderStateDesc inlineRenderStates;
        std::string renderStatePreset = "opaque";
        std::vector<ShaderVariantDesc> variants;

        std::vector<TextureSlotDesc> textures;
        MaterialParamsDesc materialParams;

        // Compatibility metadata for external legacy format resolvers. `legacy` selects
        // the legacy 240-byte MaterialConstants layout; `legacyKeywordFallback` selects
        // keyword-based texture binding; legacyBuiltinPipeline maps flat UI templates to
        // a builtin core PSO.
        bool legacy = false;
        bool legacyKeywordFallback = false;
        std::string legacyBuiltinPipeline;
    };

    struct ShaderDescQuery {
        std::string shaderName;
        uint64_t legacyTemplateHash = 0;
        std::vector<std::string> flags;
    };

    class IShaderDescResolver {
    public:
        virtual ~IShaderDescResolver() = default;
        virtual bool resolve(const ShaderDescQuery& query, MaterialShaderDesc& out) const = 0;
    };

    using ShaderDescResolverPtr = std::shared_ptr<const IShaderDescResolver>;

    // Parses one shaders.json document. `rootId` is "core" for the engine root and the
    // module id for modules/<id>/shaders. Returns false with a diagnostic on schema or
    // validation errors (including duplicate names within the document and engine/*
    // overrides from module roots).
    bool parseShaderDescDocument(std::string_view json,
                                 std::string_view rootId,
                                 std::vector<MaterialShaderDesc>& out,
                                 std::string* error = nullptr);

    class ShaderDescRegistry {
    public:
        bool add(MaterialShaderDesc desc, std::string* error = nullptr);
        [[nodiscard]] const MaterialShaderDesc* find(std::string_view name) const;
        [[nodiscard]] size_t count() const { return m_descriptors.size(); }
        void clear() { m_descriptors.clear(); }

    private:
        std::unordered_map<std::string, MaterialShaderDesc> m_descriptors;
    };

    void registerShaderDescResolver(std::string_view id,
                                    ShaderDescResolverPtr resolver,
                                    int priority = 0,
                                    std::string_view ownerModule = {});
    bool unregisterShaderDescResolver(std::string_view id);
    size_t removeShaderDescResolversForOwner(std::string_view ownerModule);
    bool resolveShaderDescFromResolvers(const ShaderDescQuery& query, MaterialShaderDesc& out);

    // Helpers shared with shader.json parsing and legacy adapters.
    RenderStateDesc resolveShaderRenderStates(const MaterialShaderDesc& desc,
                                              const std::vector<std::string>& flags,
                                              const PipelineConfig* config);
    std::vector<std::string> effectiveShaderDefines(const MaterialShaderDesc& desc,
                                                    const std::vector<std::string>& flags);

    [[nodiscard]] const char* textureFallbackName(TextureFallback fallback);
    [[nodiscard]] uint32_t materialParamComponents(MaterialParamType type);
}
