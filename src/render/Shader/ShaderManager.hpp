#ifndef PETROLENGINE_SHADERMANAGER_HPP
#define PETROLENGINE_SHADERMANAGER_HPP

#include "PipelineConfig.hpp"
#include "RenderTemplateTable.hpp"
#include "ShaderCache.hpp"
#include "SlangCompiler.hpp"

#include "RefCntAutoPtr.hpp"
#include "RenderDevice.h"
#include "PipelineState.h"
#include "ShaderResourceBinding.h"

#include <filesystem>
#include <optional>
#include <unordered_map>

namespace render::shader {

    struct BuiltinPSO {
        Diligent::RefCntAutoPtr<Diligent::IPipelineState> pso;
        Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> srb;
    };

    class ShaderManager {
    public:
        ShaderManager(Diligent::IRenderDevice* device,
                      Diligent::ISwapChain* swapChain,
                      const std::filesystem::path& shaderDir,
                      const std::filesystem::path& cacheDir);

        bool loadConfig(const std::filesystem::path& configPath);
        bool loadTemplateDB(std::span<const uint8_t> data);

        void createBuiltinPSOs();

        BuiltinPSO* builtinPSO(const std::string& name);
        const PipelineConfig& config() const { return m_config; }
        const RenderTemplateTable& templateDB() const { return m_templateDB; }
        SlangCompiler& compiler() { return m_compiler; }

        Diligent::RefCntAutoPtr<Diligent::IShader> compileSlang(
            const std::string& module, const std::string& entry,
            Diligent::SHADER_TYPE shaderType);

        Diligent::RefCntAutoPtr<Diligent::IShader> compileSlangSpecialized(
            const std::string& module, const std::string& entry,
            Diligent::SHADER_TYPE shaderType,
            const std::vector<TypeSpecialization>& specs);

        std::optional<BuiltinPSO> createMaterialPSO(const RenderTemplate& tmpl, bool skinned = false);

        const RenderStatePreset* resolveStatesForTemplate(
            const RenderTemplate& tmpl,
            const std::string& technique = "default") const;

    private:
        static std::vector<TypeSpecialization> resolveSpecializations(
            const std::string& category,
            const std::vector<std::string>& featureFlags);
        static std::string resolveMaterialType(const std::vector<std::string>& flags);
        static std::string resolveLightingType(const std::vector<std::string>& flags);
        static std::string resolveTransformType(const std::vector<std::string>& flags);

        // Compile (or fetch from the bytecode cache) a single Slang entry point and wrap
        // it in a Diligent shader. compileSlang / compileSlangSpecialized delegate here.
        Diligent::RefCntAutoPtr<Diligent::IShader> compileShader(
            const std::string& module, const std::string& entry,
            Diligent::SHADER_TYPE shaderType,
            const std::vector<TypeSpecialization>& specs);

        uint64_t cacheKey(const std::string& module, const std::string& entry,
                          SlangStage stage, SlangCompileTarget target,
                          const std::vector<TypeSpecialization>& specs) const;

        static std::string computeSourceFingerprint(const std::filesystem::path& dir);

        void applyRenderStates(Diligent::GraphicsPipelineStateCreateInfo& ci,
                               const RenderStatePreset& rs) const;
        void applySamplerPreset(Diligent::SamplerDesc& desc,
                                const SamplerPreset& preset) const;

        Diligent::GraphicsPipelineStateCreateInfo basePSOCreateInfo() const;

        Diligent::IRenderDevice* m_device;
        Diligent::ISwapChain* m_swapChain;
        std::filesystem::path m_shaderDir;

        PipelineConfig m_config;
        RenderTemplateTable m_templateDB;
        SlangCompiler m_compiler;
        ShaderCache m_cache;
        // Hash over all shader source files; folded into every cache key so editing any
        // .slang/.h invalidates the on-disk bytecode cache and forces a recompile.
        std::string m_sourceFingerprint;

        std::unordered_map<std::string, BuiltinPSO> m_builtinPSOs;
    };

}

#endif
