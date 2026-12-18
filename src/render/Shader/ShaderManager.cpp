#include "ShaderManager.hpp"
#include "SwapChain.h"
#include "core/Math/Hash64.hpp"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <vector>

namespace render::shader {

    ShaderManager::ShaderManager(Diligent::IRenderDevice* device,
                                 Diligent::ISwapChain* swapChain,
                                 const std::filesystem::path& shaderDir,
                                 const std::filesystem::path& cacheDir)
        : m_device(device)
        , m_swapChain(swapChain)
        , m_shaderDir(shaderDir)
        , m_compiler(shaderDir.string())
        , m_cache(cacheDir)
        , m_sourceFingerprint(computeSourceFingerprint(shaderDir))
    {
        m_cache.loadFromDisk();
    }

    bool ShaderManager::loadConfig(const std::filesystem::path& configPath) {
        return m_config.load(configPath);
    }

    bool ShaderManager::loadTemplateDB(std::span<const uint8_t> data) {
        return decodeRenderTemplateData(data, m_templateDB);
    }

    // --- Slang compilation (Slang → DXBC bytecode) ---

    std::string ShaderManager::computeSourceFingerprint(const std::filesystem::path& dir) {
        std::vector<std::filesystem::path> files;
        std::error_code ec;
        for (auto& e : std::filesystem::recursive_directory_iterator(dir, ec)) {
            if (!e.is_regular_file()) continue;
            auto ext = e.path().extension().string();
            if (ext == ".slang" || ext == ".h")
                files.push_back(e.path());
        }
        std::sort(files.begin(), files.end());

        std::string blob;
        for (auto& f : files) {
            blob += f.filename().string();
            blob += '\0';
            std::ifstream in(f, std::ios::binary | std::ios::ate);
            if (in) {
                auto size = in.tellg();
                in.seekg(0);
                std::string content(static_cast<size_t>(size), '\0');
                in.read(content.data(), size);
                blob += content;
            }
            blob += '\0';
        }

        uint64_t h = core::math::Hash64::hash(
            reinterpret_cast<const uint8_t*>(blob.data()), blob.size(), 0);
        char buf[17];
        std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
        return buf;
    }

    static SlangCompileTarget slangTargetForDevice(Diligent::RENDER_DEVICE_TYPE type) {
        switch (type) {
            case Diligent::RENDER_DEVICE_TYPE_D3D12: return SLANG_DXIL;
            case Diligent::RENDER_DEVICE_TYPE_VULKAN: return SLANG_SPIRV;
            default: return SLANG_DXBC;
        }
    }

    uint64_t ShaderManager::cacheKey(const std::string& module, const std::string& entry,
                                     SlangStage stage, SlangCompileTarget target,
                                     const std::vector<TypeSpecialization>& specs) const {
        std::string identity = m_sourceFingerprint;
        identity += '|'; identity += module;
        identity += '|'; identity += entry;
        identity += '|'; identity += std::to_string(static_cast<int>(stage));
        identity += '|'; identity += std::to_string(static_cast<int>(target));

        auto sorted = specs;
        std::sort(sorted.begin(), sorted.end(),
                  [](const TypeSpecialization& a, const TypeSpecialization& b) {
                      return a.typeParamName < b.typeParamName;
                  });
        for (auto& s : sorted) {
            identity += '|'; identity += s.typeParamName;
            identity += '='; identity += s.concreteType;
        }
        return ShaderCache::computeKey(identity);
    }

    Diligent::RefCntAutoPtr<Diligent::IShader> ShaderManager::compileShader(
        const std::string& module, const std::string& entry,
        Diligent::SHADER_TYPE shaderType,
        const std::vector<TypeSpecialization>& specs)
    {
        SlangStage stage = (shaderType == Diligent::SHADER_TYPE_VERTEX)
            ? SLANG_STAGE_VERTEX : SLANG_STAGE_FRAGMENT;
        const SlangCompileTarget target = slangTargetForDevice(m_device->GetDeviceInfo().Type);

        uint64_t key = cacheKey(module, entry, stage, target, specs);

        // Serve from the on-disk bytecode cache when present; only invoke Slang on a miss.
        std::vector<uint8_t> storage;
        const std::vector<uint8_t>* bytecode = m_cache.lookup(key);
        if (!bytecode) {
            auto compiled = m_compiler.compile(module, entry, stage, specs, {}, target);
            if (!compiled.success) {
                std::printf("[ShaderManager] Slang compile failed (%s::%s): %s\n",
                            module.c_str(), entry.c_str(), compiled.errorLog.c_str());
                return {};
            }
            m_cache.store(key, compiled.bytecode);
            storage = std::move(compiled.bytecode);
            bytecode = &storage;
        }

        std::string name = module + "::" + entry;
        Diligent::ShaderCreateInfo ci;
        ci.Desc.ShaderType = shaderType;
        ci.Desc.Name = name.c_str();
        ci.Desc.UseCombinedTextureSamplers = false;
        ci.ByteCode = bytecode->data();
        ci.ByteCodeSize = bytecode->size();

        Diligent::RefCntAutoPtr<Diligent::IShader> shader;
        m_device->CreateShader(ci, &shader);
        return shader;
    }

    Diligent::RefCntAutoPtr<Diligent::IShader> ShaderManager::compileSlang(
        const std::string& module, const std::string& entry,
        Diligent::SHADER_TYPE shaderType)
    {
        return compileShader(module, entry, shaderType, {});
    }

    Diligent::RefCntAutoPtr<Diligent::IShader> ShaderManager::compileSlangSpecialized(
        const std::string& module, const std::string& entry,
        Diligent::SHADER_TYPE shaderType,
        const std::vector<TypeSpecialization>& specs)
    {
        return compileShader(module, entry, shaderType, specs);
    }

    std::optional<BuiltinPSO> ShaderManager::createMaterialPSO(const RenderTemplate& tmpl, bool skinned) {
        auto* cat = m_config.category(tmpl.category);
        if (!cat) {
            std::printf("[ShaderManager] No category config for '%s'\n", tmpl.category.c_str());
            return std::nullopt;
        }

        auto specs = resolveSpecializations(tmpl.category, tmpl.featureFlags);
        auto* rs = resolveStatesForTemplate(tmpl);
        if (!rs) {
            std::printf("[ShaderManager] No render states for '%s'\n", tmpl.fullName.c_str());
            return std::nullopt;
        }

        auto vs = compileSlangSpecialized(cat->module, "vertexMain",
                                          Diligent::SHADER_TYPE_VERTEX, specs);
        auto ps = compileSlangSpecialized(cat->module, "fragmentMain",
                                          Diligent::SHADER_TYPE_PIXEL, specs);
        if (!vs || !ps) {
            std::printf("[ShaderManager] Failed to compile material '%s'\n", tmpl.fullName.c_str());
            return std::nullopt;
        }

        auto ci = basePSOCreateInfo();
        std::string psoName = "mat:" + tmpl.fullName;
        ci.PSODesc.Name = psoName.c_str();
        ci.pVS = vs;
        ci.pPS = ps;
        ci.GraphicsPipeline.PrimitiveTopology = Diligent::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        applyRenderStates(ci, *rs);

        // Input layout: position(3) + normal(3) + uv0(2) + boneIndices(4) + boneWeights(4)
        // Always 5 elements — non-skinned meshes get identity bone data (index=0, weight=1,0,0,0)
        // ATTRIB3 (bone indices) is 4×UINT8 = 4 bytes: Mesh packs the four bone indices into a
        // single uint32 (bi0 | bi1<<8 | bi2<<16 | bi3<<24), which is exactly an RGBA8_UINT vector
        // unpacked to uint4 in the shader. Declaring it as 4×UINT32 (16 bytes) would desync the
        // vertex stride (64 vs the real 52) and read every later attribute from garbage.
        Diligent::LayoutElement layoutElements[5];
        layoutElements[0] = {0, 0, 3, Diligent::VT_FLOAT32, Diligent::False};
        layoutElements[1] = {1, 0, 3, Diligent::VT_FLOAT32, Diligent::False};
        layoutElements[2] = {2, 0, 2, Diligent::VT_FLOAT32, Diligent::False};
        layoutElements[3] = {3, 0, 4, Diligent::VT_UINT8,   Diligent::False};
        layoutElements[4] = {4, 0, 4, Diligent::VT_FLOAT32, Diligent::False};
        ci.GraphicsPipeline.InputLayout.LayoutElements = layoutElements;
        ci.GraphicsPipeline.InputLayout.NumElements = 5;

        // Slang flattens the generic material resources to mangled names
        // (gMaterial_diffuseTexture_0, gMaterial_diffuseSampler_0, ...) that don't match
        // the semantic config/template names. Rather than declare each by name, make ALL
        // shader resources DYNAMIC so they can be bound by reflection at draw time
        // (textures by semantic role, samplers to a shared default). PerFrame is set per
        // draw too. This keeps the generic shaders and respects the untouchable template DB.
        ci.PSODesc.ResourceLayout.DefaultVariableType =
            Diligent::SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC;

        BuiltinPSO result;
        m_device->CreateGraphicsPipelineState(ci, &result.pso);
        if (!result.pso) {
            std::printf("[ShaderManager] Failed to create material PSO '%s'\n",
                        tmpl.fullName.c_str());
            return std::nullopt;
        }

        result.pso->CreateShaderResourceBinding(&result.srb, true);
        std::printf("[ShaderManager] Created material PSO '%s'\n", tmpl.fullName.c_str());
        return result;
    }

    // --- Render state application ---

    static Diligent::COMPARISON_FUNCTION parseDepthFunc(const std::string& s) {
        if (s == "less")          return Diligent::COMPARISON_FUNC_LESS;
        if (s == "less_equal")    return Diligent::COMPARISON_FUNC_LESS_EQUAL;
        if (s == "equal")         return Diligent::COMPARISON_FUNC_EQUAL;
        if (s == "greater")       return Diligent::COMPARISON_FUNC_GREATER;
        if (s == "greater_equal") return Diligent::COMPARISON_FUNC_GREATER_EQUAL;
        if (s == "always")        return Diligent::COMPARISON_FUNC_ALWAYS;
        return Diligent::COMPARISON_FUNC_LESS_EQUAL;
    }

    static Diligent::CULL_MODE parseCullMode(const std::string& s) {
        if (s == "none")  return Diligent::CULL_MODE_NONE;
        if (s == "front") return Diligent::CULL_MODE_FRONT;
        if (s == "back")  return Diligent::CULL_MODE_BACK;
        return Diligent::CULL_MODE_BACK;
    }

    static Diligent::BLEND_FACTOR parseBlendFactor(const std::string& s) {
        if (s == "zero")          return Diligent::BLEND_FACTOR_ZERO;
        if (s == "one")           return Diligent::BLEND_FACTOR_ONE;
        if (s == "src_alpha")     return Diligent::BLEND_FACTOR_SRC_ALPHA;
        if (s == "inv_src_alpha") return Diligent::BLEND_FACTOR_INV_SRC_ALPHA;
        if (s == "dst_alpha")     return Diligent::BLEND_FACTOR_DEST_ALPHA;
        if (s == "inv_dst_alpha") return Diligent::BLEND_FACTOR_INV_DEST_ALPHA;
        if (s == "src_color")     return Diligent::BLEND_FACTOR_SRC_COLOR;
        if (s == "inv_src_color") return Diligent::BLEND_FACTOR_INV_SRC_COLOR;
        if (s == "dest_color" || s == "dst_color") return Diligent::BLEND_FACTOR_DEST_COLOR;
        if (s == "inv_dest_color" || s == "inv_dst_color") return Diligent::BLEND_FACTOR_INV_DEST_COLOR;
        return Diligent::BLEND_FACTOR_ONE;
    }

    static Diligent::FILTER_TYPE parseFilter(const std::string& s) {
        if (s == "point")       return Diligent::FILTER_TYPE_POINT;
        if (s == "linear")      return Diligent::FILTER_TYPE_LINEAR;
        if (s == "anisotropic") return Diligent::FILTER_TYPE_ANISOTROPIC;
        return Diligent::FILTER_TYPE_LINEAR;
    }

    static Diligent::TEXTURE_ADDRESS_MODE parseAddressMode(const std::string& s) {
        if (s == "wrap")   return Diligent::TEXTURE_ADDRESS_WRAP;
        if (s == "clamp")  return Diligent::TEXTURE_ADDRESS_CLAMP;
        if (s == "mirror") return Diligent::TEXTURE_ADDRESS_MIRROR;
        return Diligent::TEXTURE_ADDRESS_CLAMP;
    }

    static Diligent::PRIMITIVE_TOPOLOGY parseTopology(const std::string& s) {
        if (s == "triangle_list")  return Diligent::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        if (s == "triangle_strip") return Diligent::PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        if (s == "line_list")      return Diligent::PRIMITIVE_TOPOLOGY_LINE_LIST;
        if (s == "line_strip")     return Diligent::PRIMITIVE_TOPOLOGY_LINE_STRIP;
        if (s == "point_list")     return Diligent::PRIMITIVE_TOPOLOGY_POINT_LIST;
        return Diligent::PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    }

    void ShaderManager::applyRenderStates(
        Diligent::GraphicsPipelineStateCreateInfo& ci,
        const RenderStatePreset& rs) const
    {
        auto& gp = ci.GraphicsPipeline;

        gp.DepthStencilDesc.DepthEnable = rs.depthEnable ? Diligent::True : Diligent::False;
        gp.DepthStencilDesc.DepthWriteEnable = rs.depthWrite ? Diligent::True : Diligent::False;
        gp.DepthStencilDesc.DepthFunc = parseDepthFunc(rs.depthFunc);

        gp.RasterizerDesc.CullMode = parseCullMode(rs.cullMode);
        gp.RasterizerDesc.FillMode = Diligent::FILL_MODE_SOLID;
        // Authored meshes wind front faces clockwise; with our view+projection the visible
        // faces come out counter-clockwise in screen space, so cull=back was culling the
        // FRONT faces (the model looked see-through, showing its far/inner side). Mark CCW
        // as front so back-face culling removes the true back faces.
        gp.RasterizerDesc.FrontCounterClockwise = Diligent::True;

        if (rs.depthBias != 0.f || rs.slopeBias != 0.f) {
            gp.RasterizerDesc.DepthBias = static_cast<Diligent::Int32>(rs.depthBias);
            gp.RasterizerDesc.SlopeScaledDepthBias = rs.slopeBias;
        }

        auto& rt0 = gp.BlendDesc.RenderTargets[0];
        rt0.BlendEnable = rs.blendEnable ? Diligent::True : Diligent::False;
        if (rs.blendEnable) {
            rt0.SrcBlend  = parseBlendFactor(rs.srcBlend);
            rt0.DestBlend = parseBlendFactor(rs.dstBlend);
        }

        if (!rs.colorWrite)
            rt0.RenderTargetWriteMask = Diligent::COLOR_MASK_NONE;
    }

    void ShaderManager::applySamplerPreset(
        Diligent::SamplerDesc& desc, const SamplerPreset& preset) const
    {
        desc.MinFilter = parseFilter(preset.minFilter);
        desc.MagFilter = parseFilter(preset.magFilter);
        desc.MipFilter = parseFilter(preset.mipFilter);
        // D3D requires all three filters to be anisotropic together; coerce so a
        // partial "anisotropic" preset can't trip FilterTypeToD3DFilter's assert.
        if (desc.MinFilter == Diligent::FILTER_TYPE_ANISOTROPIC ||
            desc.MagFilter == Diligent::FILTER_TYPE_ANISOTROPIC ||
            desc.MipFilter == Diligent::FILTER_TYPE_ANISOTROPIC) {
            desc.MinFilter = desc.MagFilter = desc.MipFilter = Diligent::FILTER_TYPE_ANISOTROPIC;
        }
        desc.AddressU  = parseAddressMode(preset.addressU);
        desc.AddressV  = parseAddressMode(preset.addressV);
        desc.AddressW  = Diligent::TEXTURE_ADDRESS_CLAMP;
        desc.MaxAnisotropy = static_cast<Diligent::Uint32>(preset.maxAnisotropy);
    }

    Diligent::GraphicsPipelineStateCreateInfo ShaderManager::basePSOCreateInfo() const {
        Diligent::GraphicsPipelineStateCreateInfo ci;
        ci.PSODesc.PipelineType = Diligent::PIPELINE_TYPE_GRAPHICS;
        auto& gp = ci.GraphicsPipeline;
        gp.PrimitiveTopology = Diligent::PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
        gp.NumRenderTargets = 1;
        gp.RTVFormats[0] = m_swapChain->GetDesc().ColorBufferFormat;
        gp.DSVFormat = m_swapChain->GetDesc().DepthBufferFormat;
        gp.RasterizerDesc.FillMode = Diligent::FILL_MODE_SOLID;
        gp.RasterizerDesc.CullMode = Diligent::CULL_MODE_NONE;
        gp.RasterizerDesc.ScissorEnable = Diligent::True;
        gp.DepthStencilDesc.DepthEnable = Diligent::False;
        return ci;
    }

    // --- Builtin PSO creation from pipelines.xml ---

    void ShaderManager::createBuiltinPSOs() {
        for (auto& [name, desc] : m_config.pipelines()) {
            auto ci = basePSOCreateInfo();
            ci.PSODesc.Name = name.c_str();

            auto* rsPreset = m_config.renderStatePreset(desc.renderStates);
            if (rsPreset)
                applyRenderStates(ci, *rsPreset);

            ci.GraphicsPipeline.PrimitiveTopology = parseTopology(desc.topology);

            auto vs = compileSlang(desc.module, desc.vsEntry, Diligent::SHADER_TYPE_VERTEX);
            auto ps = compileSlang(desc.module, desc.psEntry, Diligent::SHADER_TYPE_PIXEL);
            if (!vs || !ps) {
                std::printf("[ShaderManager] Failed to compile builtin '%s'\n", name.c_str());
                continue;
            }
            ci.pVS = vs;
            ci.pPS = ps;

            std::vector<std::string> varNameStorage;
            varNameStorage.reserve(desc.variables.size());
            for (auto& [resName, varType] : desc.variables) {
                varNameStorage.push_back(resName);
            }

            std::vector<Diligent::ShaderResourceVariableDesc> vars;
            size_t nameIdx = 0;
            for (auto& [resName, varType] : desc.variables) {
                auto varTy = (varType == "dynamic")
                    ? Diligent::SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC
                    : Diligent::SHADER_RESOURCE_VARIABLE_TYPE_STATIC;

                Diligent::ShaderResourceVariableDesc v;
                v.ShaderStages = Diligent::SHADER_TYPE_PIXEL;
                v.Name = varNameStorage[nameIdx++].c_str();
                v.Type = varTy;
                vars.push_back(v);
            }
            if (!vars.empty()) {
                ci.PSODesc.ResourceLayout.Variables = vars.data();
                ci.PSODesc.ResourceLayout.NumVariables = static_cast<Diligent::Uint32>(vars.size());
            }

            std::vector<std::string> samplerNameStorage;
            samplerNameStorage.reserve(desc.samplers.size());
            std::vector<Diligent::ImmutableSamplerDesc> samplers;
            for (auto& [resName, presetName] : desc.samplers) {
                auto* sp = m_config.samplerPreset(presetName);
                if (!sp) continue;
                Diligent::SamplerDesc sd;
                applySamplerPreset(sd, *sp);
                samplerNameStorage.push_back(resName + "_sampler");
                Diligent::ImmutableSamplerDesc isd;
                isd.ShaderStages = Diligent::SHADER_TYPE_PIXEL;
                isd.SamplerOrTextureName = samplerNameStorage.back().c_str();
                isd.Desc = sd;
                samplers.push_back(isd);
            }
            if (!samplers.empty()) {
                ci.PSODesc.ResourceLayout.ImmutableSamplers = samplers.data();
                ci.PSODesc.ResourceLayout.NumImmutableSamplers =
                    static_cast<Diligent::Uint32>(samplers.size());
            }

            std::vector<Diligent::LayoutElement> layoutElements;
            for (auto& ie : desc.inputLayout) {
                Diligent::LayoutElement le;
                le.InputIndex = static_cast<Diligent::Uint32>(ie.index);
                le.BufferSlot = 0;
                le.NumComponents = static_cast<Diligent::Uint32>(ie.components);
                le.ValueType = Diligent::VT_FLOAT32;
                le.IsNormalized = Diligent::False;
                layoutElements.push_back(le);
            }
            if (!layoutElements.empty()) {
                ci.GraphicsPipeline.InputLayout.LayoutElements = layoutElements.data();
                ci.GraphicsPipeline.InputLayout.NumElements =
                    static_cast<Diligent::Uint32>(layoutElements.size());
            }

            BuiltinPSO bpso;
            m_device->CreateGraphicsPipelineState(ci, &bpso.pso);
            if (!bpso.pso) {
                std::printf("[ShaderManager] Failed to create PSO '%s'\n", name.c_str());
                continue;
            }
            m_builtinPSOs[name] = std::move(bpso);

            std::printf("[ShaderManager] Created builtin PSO '%s'\n", name.c_str());
        }
    }

    BuiltinPSO* ShaderManager::builtinPSO(const std::string& name) {
        auto it = m_builtinPSOs.find(name);
        return it != m_builtinPSOs.end() ? &it->second : nullptr;
    }

    // --- Template → render states resolution ---

    const RenderStatePreset* ShaderManager::resolveStatesForTemplate(
        const RenderTemplate& tmpl, const std::string& technique) const
    {
        auto* cat = m_config.category(tmpl.category);
        if (!cat) return m_config.renderStatePreset("opaque");

        std::string statesName;
        auto techIt = cat->techniques.find(technique);
        if (techIt != cat->techniques.end())
            statesName = techIt->second.renderStates;
        else
            statesName = "opaque";

        for (auto& flag : tmpl.featureFlags) {
            auto ovIt = cat->flagOverrides.find(flag);
            if (ovIt != cat->flagOverrides.end() && !ovIt->second.renderStates.empty())
                statesName = ovIt->second.renderStates;
        }

        return m_config.renderStatePreset(statesName);
    }

    // --- Specialization resolution (existing logic) ---

    std::string ShaderManager::resolveMaterialType(const std::vector<std::string>& flags) {
        // Category shaders spell the diffuse flag either "DIFFUSE_TEXTURE" (generic) or
        // "DIFFUSE0_TEXTURE" (effect/particle); accept both so the latter doesn't fall
        // through to the untextured FlatMaterial.
        bool hasDiffuse   = std::find(flags.begin(), flags.end(), "DIFFUSE_TEXTURE") != flags.end()
                         || std::find(flags.begin(), flags.end(), "DIFFUSE0_TEXTURE") != flags.end();
        bool hasNormal    = std::find(flags.begin(), flags.end(), "NORMALMAP") != flags.end();
        bool hasOpacity   = std::find(flags.begin(), flags.end(), "OPACITY_TEXTURE") != flags.end();
        bool hasGSMA      = std::find(flags.begin(), flags.end(), "GSMA_TEXTURE") != flags.end();
        bool hasTint      = std::find(flags.begin(), flags.end(), "SIMPLE_TINT") != flags.end();
        bool hasSelfIllum = std::find(flags.begin(), flags.end(), "SELF_ILLUMINATION") != flags.end();

        if (hasSelfIllum && hasDiffuse) return "EmissiveMaterial";
        if (hasTint && hasDiffuse)      return "TintedDiffuseMaterial";
        if (hasGSMA && hasNormal && hasDiffuse) return "PBRMaterial";
        if (hasOpacity && hasNormal && hasDiffuse) return "DiffuseNormalOpacityMaterial";
        // Opacity is independent of normal mapping — requiring both sent the drill's
        // contour material (ALPHA_MASKED:CONTOUR:DIFFUSE_TEXTURE:OPACITY_TEXTURE, no
        // NORMALMAP) down to plain DiffuseMaterial, which never samples opacity at all.
        if (hasOpacity && hasDiffuse) return "DiffuseOpacityMaterial";
        if (hasNormal && hasDiffuse) return "DiffuseNormalMaterial";
        if (hasDiffuse) return "DiffuseMaterial";
        return "FlatMaterial";
    }

    std::string ShaderManager::resolveLightingType(const std::vector<std::string>& flags) {
        bool hasGSMA  = std::find(flags.begin(), flags.end(), "GSMA_TEXTURE") != flags.end();
        bool hasGloss = std::find(flags.begin(), flags.end(), "GLOSS_FROM_SPEC") != flags.end();
        return (hasGSMA || hasGloss) ? "SpecularLighting" : "SimpleLighting";
    }

    std::string ShaderManager::resolveTransformType(const std::vector<std::string>& flags) {
        if (std::find(flags.begin(), flags.end(), "VEGETATION_BENDING") != flags.end())
            return "VegetationTransform";
        if (std::find(flags.begin(), flags.end(), "CAMERA_FACING_BILLBOARD") != flags.end())
            return "BillboardTransform";
        return "StandardTransform";
    }

    std::vector<TypeSpecialization> ShaderManager::resolveSpecializations(
        const std::string& category,
        const std::vector<std::string>& featureFlags)
    {
        std::vector<TypeSpecialization> specs;
        specs.push_back({"TMaterial", resolveMaterialType(featureFlags)});

        if (category == "generic") {
            specs.push_back({"TLighting", resolveLightingType(featureFlags)});
            specs.push_back({"TTransform", resolveTransformType(featureFlags)});
            // AlphaMask/AlphaMaskDefault existed in opacity_modifiers.slang but nothing ever
            // selected them, which is the same loose end as RenderStates setting rs.alphaMask
            // and no one reading it. generic.slang now takes TOpacity, so every generic
            // pipeline must name one.
            specs.push_back({"TOpacity",
                std::find(featureFlags.begin(), featureFlags.end(), "ALPHA_MASKED")
                    != featureFlags.end() ? "AlphaMaskDefault" : "NoOpacity"});
        } else if (category == "opacity" || category == "generic_customizable" || category == "landscape") {
            specs.push_back({"TLighting", resolveLightingType(featureFlags)});
        }

        return specs;
    }

}
