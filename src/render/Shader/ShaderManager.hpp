#ifndef PETROLENGINE_SHADERMANAGER_HPP
#define PETROLENGINE_SHADERMANAGER_HPP

#include "PipelineConfig.hpp"
#include "RenderTemplateTable.hpp"
#include "ShaderCache.hpp"
#include "ShaderDesc.hpp"
#include "ShaderRoot.hpp"
#include "SlangCompiler.hpp"

#include "RefCntAutoPtr.hpp"
#include "RenderDevice.h"
#include "PipelineState.h"
#include "ShaderResourceBinding.h"

#include <filesystem>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>

namespace render::shader {

    struct BuiltinPSO {
        Diligent::RefCntAutoPtr<Diligent::IPipelineState> pso;
        Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> srb;
    };

    struct MaterialPSOResult {
        Diligent::RefCntAutoPtr<Diligent::IPipelineState> pso;
        Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> srb;
        uint32_t materialParamBufferSize = 0;
        bool hasMaterialParams = false;
    };

    class ShaderManager {
    public:
        ShaderManager(Diligent::IRenderDevice* device,
                      Diligent::ISwapChain* swapChain,
                      std::vector<ShaderRoot> roots,
                      const std::filesystem::path& cacheDir);

        bool loadConfig(const std::filesystem::path& configPath);
        bool loadTemplateDB(std::span<const uint8_t> data);
        bool loadShaderDescriptors();

        void createBuiltinPSOs();

        BuiltinPSO* builtinPSO(const std::string& name);
        const PipelineConfig& config() const { return m_config; }
        const RenderTemplateTable& templateDB() const { return m_templateDB; }
        SlangCompiler& compiler() { return m_compiler; }
        const std::vector<ShaderRoot>& roots() const { return m_roots; }
        const ShaderDescRegistry& descRegistry() const { return m_descRegistry; }

        Diligent::RefCntAutoPtr<Diligent::IShader> compileSlang(
            const std::string& module, const std::string& entry,
            Diligent::SHADER_TYPE shaderType);

        Diligent::RefCntAutoPtr<Diligent::IShader> compileSlangSpecialized(
            const std::string& module, const std::string& entry,
            Diligent::SHADER_TYPE shaderType,
            const std::vector<TypeSpecialization>& specs);

        // Resolves and caches a material shader descriptor. Explicit names use
        // shaders.json first and module name resolvers second; legacy template hashes use
        // module legacy resolvers and then the temporary Diesel RenderTemplateTable adapter.
        // Flags are applied to the returned descriptor (defines + render states).
        const MaterialShaderDesc* resolveMaterialShader(const ShaderDescQuery& query);

        std::optional<MaterialPSOResult> createMaterialPSO(const MaterialShaderDesc& desc,
                                                           bool skinned = false);

        // Legacy template entry point kept for compatibility with existing call sites.
        std::optional<MaterialPSOResult> createMaterialPSO(const RenderTemplate& tmpl,
                                                           bool skinned = false);

        const RenderStatePreset* resolveStatesForTemplate(
            const RenderTemplate& tmpl,
            const std::string& technique = "default") const;

        // Builds a Diligent sampler description from a pipelines.xml sampler preset.
        bool buildSamplerDesc(const std::string& presetName, Diligent::SamplerDesc& out) const;

    private:
        static std::vector<TypeSpecialization> resolveSpecializations(
            const std::string& category,
            const std::vector<std::string>& featureFlags);
        static std::string resolveMaterialType(const std::vector<std::string>& flags);
        static std::string resolveLightingType(const std::vector<std::string>& flags);
        static std::string resolveTransformType(const std::vector<std::string>& flags);

        Diligent::RefCntAutoPtr<Diligent::IShader> compileShader(
            const std::string& rootId,
            const std::string& module, const std::string& entry,
            Diligent::SHADER_TYPE shaderType,
            const std::vector<TypeSpecialization>& specs,
            const std::vector<std::string>& defines,
            bool loadConstantBufferReflection);

        static std::string descriptorCacheKey(const ShaderDescQuery& query);
        std::optional<MaterialShaderDesc> buildLegacyShaderDesc(uint64_t templateHash) const;

        bool validateMaterialParams(const MaterialShaderDesc& desc,
                                    Diligent::IShader* vs,
                                    Diligent::IShader* ps,
                                    uint32_t& outReflectedSize) const;

        void applyRenderStates(Diligent::GraphicsPipelineStateCreateInfo& ci,
                               const RenderStatePreset& rs) const;
        void applySamplerPreset(Diligent::SamplerDesc& desc,
                                const SamplerPreset& preset) const;

        Diligent::GraphicsPipelineStateCreateInfo basePSOCreateInfo() const;

        Diligent::IRenderDevice* m_device;
        Diligent::ISwapChain* m_swapChain;
        std::vector<ShaderRoot> m_roots;

        PipelineConfig m_config;
        RenderTemplateTable m_templateDB;
        ShaderDescRegistry m_descRegistry;
        SlangCompiler m_compiler;
        ShaderCache m_cache;
        // Hash over all source files under all roots; folded into every cache key.
        std::string m_sourceFingerprint;
        std::unordered_map<std::string, MaterialShaderDesc> m_descCache;
        std::unordered_set<std::string> m_missingShaderWarnings;

        std::unordered_map<std::string, BuiltinPSO> m_builtinPSOs;
    };

}

#endif
