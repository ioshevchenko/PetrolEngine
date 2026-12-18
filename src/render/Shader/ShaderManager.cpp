#include "ShaderManager.hpp"
#include "ShaderIdentity.hpp"
#include "Shader.h"
#include "SwapChain.h"
#include "core/Math/Hash64.hpp"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <vector>

namespace render::shader {

    ShaderManager::ShaderManager(Diligent::IRenderDevice* device,
                                 Diligent::ISwapChain* swapChain,
                                 std::vector<ShaderRoot> roots,
                                 const std::filesystem::path& cacheDir)
        : m_device(device)
        , m_swapChain(swapChain)
        , m_roots(std::move(roots))
        , m_compiler(m_roots)
        , m_cache(cacheDir)
        , m_sourceFingerprint(computeShaderSourceFingerprint(m_roots))
    {
        m_cache.loadFromDisk();
        loadShaderDescriptors();
    }

    bool ShaderManager::loadConfig(const std::filesystem::path& configPath) {
        return m_config.load(configPath);
    }

    bool ShaderManager::loadTemplateDB(std::span<const uint8_t> data) {
        const bool loaded = decodeRenderTemplateData(data, m_templateDB);
        if (loaded) m_descCache.clear();
        return loaded;
    }

    bool ShaderManager::loadShaderDescriptors() {
        m_descRegistry.clear();
        m_descCache.clear();
        size_t loadedCount = 0;
        for (const auto& root : m_roots) {
            const auto path = root.directory / "shaders.json";
            std::error_code ec;
            if (!std::filesystem::is_regular_file(path, ec) || ec) continue;
            std::ifstream in(path, std::ios::binary | std::ios::ate);
            if (!in) {
                std::printf("[ShaderManager] Cannot open shader descriptor '%s'\n",
                            path.string().c_str());
                continue;
            }
            const auto size = in.tellg();
            in.seekg(0);
            std::string json(static_cast<size_t>(size), '\0');
            in.read(json.data(), size);
            std::vector<MaterialShaderDesc> parsed;
            std::string error;
            if (!parseShaderDescDocument(json, root.id, parsed, &error)) {
                std::printf("[ShaderManager] Invalid shader descriptor '%s': %s\n",
                            path.string().c_str(), error.c_str());
                continue;
            }
            for (auto& desc : parsed) {
                std::string addError;
                if (!m_descRegistry.add(std::move(desc), &addError)) {
                    std::printf("[ShaderManager] Shader descriptor collision in '%s': %s\n",
                                path.string().c_str(), addError.c_str());
                    continue;
                }
                ++loadedCount;
            }
        }
        if (!m_descRegistry.find("engine/standard")) {
            std::printf("[ShaderManager] Warning: core descriptor 'engine/standard' is missing\n");
        }
        std::printf("[ShaderManager] Loaded %zu material shader descriptor(s) from %zu root(s)\n",
                    loadedCount, m_roots.size());
        return loadedCount > 0;
    }

    // --- Slang compilation (Slang -> DXBC/SPIR-V/DXIL bytecode) ---

    Diligent::RefCntAutoPtr<Diligent::IShader> ShaderManager::compileShader(
        const std::string& rootId,
        const std::string& module, const std::string& entry,
        Diligent::SHADER_TYPE shaderType,
        const std::vector<TypeSpecialization>& specs,
        const std::vector<std::string>& defines,
        bool loadConstantBufferReflection)
    {
        const SlangStage stage = (shaderType == Diligent::SHADER_TYPE_VERTEX)
            ? SLANG_STAGE_VERTEX : SLANG_STAGE_FRAGMENT;
        const SlangCompileTarget target = [&]() {
            switch (m_device->GetDeviceInfo().Type) {
                case Diligent::RENDER_DEVICE_TYPE_D3D12: return SLANG_DXIL;
                case Diligent::RENDER_DEVICE_TYPE_VULKAN: return SLANG_SPIRV;
                default: return SLANG_DXBC;
            }
        }();

        const uint64_t key = computeShaderCacheKey(
            m_sourceFingerprint, rootId, module, entry,
            static_cast<int>(stage), static_cast<int>(target), specs, defines);

        // Serve from the on-disk bytecode cache when present; only invoke Slang on a miss.
        std::vector<uint8_t> storage;
        const std::vector<uint8_t>* bytecode = m_cache.lookup(key);
        if (!bytecode) {
            auto compiled = m_compiler.compile(rootId, module, entry, stage, specs, defines, target);
            if (!compiled.success) {
                std::printf("[ShaderManager] Slang compile failed (%s:%s::%s): %s\n",
                            rootId.c_str(), module.c_str(), entry.c_str(), compiled.errorLog.c_str());
                return {};
            }
            m_cache.store(key, compiled.bytecode);
            storage = std::move(compiled.bytecode);
            bytecode = &storage;
        }

        std::string name = rootId + ":" + module + "::" + entry;
        Diligent::ShaderCreateInfo ci;
        ci.Desc.ShaderType = shaderType;
        ci.Desc.Name = name.c_str();
        ci.Desc.UseCombinedTextureSamplers = false;
        ci.LoadConstantBufferReflection = loadConstantBufferReflection;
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
        return compileShader("core", module, entry, shaderType, {}, {}, false);
    }

    Diligent::RefCntAutoPtr<Diligent::IShader> ShaderManager::compileSlangSpecialized(
        const std::string& module, const std::string& entry,
        Diligent::SHADER_TYPE shaderType,
        const std::vector<TypeSpecialization>& specs)
    {
        return compileShader("core", module, entry, shaderType, specs, {}, false);
    }

    static std::string descriptorCacheKey(const ShaderDescQuery& query) {
        std::string key = query.shaderName;
        key += '|';
        char hashBuf[17];
        std::snprintf(hashBuf, sizeof(hashBuf), "%016llx",
                      static_cast<unsigned long long>(query.legacyTemplateHash));
        key += hashBuf;
        auto flags = query.flags;
        std::sort(flags.begin(), flags.end());
        flags.erase(std::unique(flags.begin(), flags.end()), flags.end());
        for (const auto& flag : flags) {
            key += '|';
            key += flag;
        }
        return key;
    }

    std::string ShaderManager::descriptorCacheKey(const ShaderDescQuery& query) {
        return ::render::shader::descriptorCacheKey(query);
    }

    std::optional<MaterialShaderDesc> ShaderManager::buildLegacyShaderDesc(uint64_t templateHash) const {
        const auto* tmpl = m_templateDB.find(templateHash);
        if (!tmpl) return std::nullopt;

        MaterialShaderDesc desc;
        desc.name = tmpl->fullName;
        desc.rootId = "core";
        desc.legacy = true;
        if (const auto* rs = resolveStatesForTemplate(*tmpl)) {
            desc.hasInlineRenderStates = true;
            desc.inlineRenderStates = *rs;
        }
        if (const auto* cat = m_config.category(tmpl->category)) {
            desc.module = cat->module;
            desc.vertexEntry = "vertexMain";
            desc.fragmentEntry = "fragmentMain";
            desc.specializations = resolveSpecializations(tmpl->category, tmpl->featureFlags);
            return desc;
        }
        if (const auto* pipeName = m_config.pipelineForTemplate(tmpl->category)) {
            desc.legacyBuiltinPipeline = *pipeName;
            return desc;
        }
        return std::nullopt;
    }

    const MaterialShaderDesc* ShaderManager::resolveMaterialShader(const ShaderDescQuery& query) {
        const std::string key = descriptorCacheKey(query);
        if (const auto it = m_descCache.find(key); it != m_descCache.end())
            return &it->second;

        MaterialShaderDesc desc;
        bool found = false;
        if (!query.shaderName.empty()) {
            if (const auto* registered = m_descRegistry.find(query.shaderName)) {
                desc = *registered;
                found = true;
            } else if (resolveShaderDescFromResolvers(query, desc)) {
                found = true;
            } else if (const auto* fallback = m_descRegistry.find("engine/standard")) {
                if (m_missingShaderWarnings.insert(query.shaderName).second) {
                    std::printf("[ShaderManager] Shader '%s' not found; falling back to 'engine/standard'\n",
                                query.shaderName.c_str());
                }
                desc = *fallback;
                found = true;
            }
        } else if (query.legacyTemplateHash != 0) {
            if (resolveShaderDescFromResolvers(query, desc)) {
                found = true;
            } else if (auto legacy = buildLegacyShaderDesc(query.legacyTemplateHash)) {
                desc = std::move(*legacy);
                found = true;
            }
        }
        if (!found) return nullptr;

        if (!desc.legacy) {
            // Apply all matching flag variants to a stable, cacheable descriptor.
            desc.defines = effectiveShaderDefines(desc, query.flags);
            desc.inlineRenderStates = resolveShaderRenderStates(desc, query.flags, &m_config);
            desc.hasInlineRenderStates = true;
            desc.variants.clear();
        }

        auto [it, inserted] = m_descCache.emplace(key, std::move(desc));
        (void)inserted;
        return &it->second;
    }

    bool ShaderManager::validateMaterialParams(const MaterialShaderDesc& desc,
                                               Diligent::IShader* vs,
                                               Diligent::IShader* ps,
                                               uint32_t& outReflectedSize) const {
        outReflectedSize = 0;
        if (!desc.materialParams.declared()) return true;

        const uint32_t requiredSize = desc.materialParams.requiredSize();
        bool foundAny = false;

        auto validateStage = [&](Diligent::IShader* shader, const char* stageName) -> bool {
            if (!shader) return true;
            const Diligent::Uint32 resourceCount = shader->GetResourceCount();
            for (Diligent::Uint32 i = 0; i < resourceCount; ++i) {
                Diligent::ShaderResourceDesc rd;
                shader->GetResourceDesc(i, rd);
                if (rd.Type != Diligent::SHADER_RESOURCE_TYPE_CONSTANT_BUFFER) continue;
                const std::string name = rd.Name ? rd.Name : "";
                if (name != desc.materialParams.cbuffer) continue;

                const auto* buffer = shader->GetConstantBufferDesc(i);
                if (!buffer) {
                    std::printf("[ShaderManager] Shader '%s': cbuffer '%s' reflection missing in %s\n",
                                desc.name.c_str(), desc.materialParams.cbuffer.c_str(), stageName);
                    return false;
                }
                if (buffer->Size < requiredSize) {
                    std::printf("[ShaderManager] Shader '%s': cbuffer '%s' reflected size %u is smaller "
                                "than declared fields (%u) in %s\n",
                                desc.name.c_str(), desc.materialParams.cbuffer.c_str(),
                                buffer->Size, requiredSize, stageName);
                    return false;
                }
                if (outReflectedSize != 0 && outReflectedSize != buffer->Size) {
                    std::printf("[ShaderManager] Shader '%s': cbuffer '%s' size mismatch between stages "
                                "(%u vs %u)\n",
                                desc.name.c_str(), desc.materialParams.cbuffer.c_str(),
                                outReflectedSize, buffer->Size);
                    return false;
                }
                outReflectedSize = buffer->Size;
                for (const auto& field : desc.materialParams.fields) {
                    const Diligent::ShaderCodeVariableDesc* variable = nullptr;
                    for (Diligent::Uint32 v = 0; v < buffer->NumVariables; ++v) {
                        if (buffer->pVariables[v].Name &&
                            field.name == buffer->pVariables[v].Name) {
                            variable = &buffer->pVariables[v];
                            break;
                        }
                    }
                    if (!variable) {
                        std::printf("[ShaderManager] Shader '%s': declared field '%s' not found in "
                                    "cbuffer '%s' (%s)\n",
                                    desc.name.c_str(), field.name.c_str(),
                                    desc.materialParams.cbuffer.c_str(), stageName);
                        return false;
                    }
                    const uint32_t fieldSize = materialParamComponents(field.type) * 4u;
                    if (variable->Offset != field.offset) {
                        std::printf("[ShaderManager] Shader '%s': field '%s' offset mismatch in "
                                    "cbuffer '%s' (%s): declared %u, reflected %u\n",
                                    desc.name.c_str(), field.name.c_str(),
                                    desc.materialParams.cbuffer.c_str(), stageName,
                                    field.offset, variable->Offset);
                        return false;
                    }
                    if (field.offset + fieldSize > buffer->Size) {
                        std::printf("[ShaderManager] Shader '%s': field '%s' extends past cbuffer '%s' "
                                    "size in %s\n",
                                    desc.name.c_str(), field.name.c_str(),
                                    desc.materialParams.cbuffer.c_str(), stageName);
                        return false;
                    }
                }
                foundAny = true;
            }
            return true;
        };

        if (!validateStage(vs, "vertex shader") || !validateStage(ps, "pixel shader")) return false;
        if (!foundAny) {
            std::printf("[ShaderManager] Shader '%s': declared cbuffer '%s' not found in shader "
                        "reflection\n",
                        desc.name.c_str(), desc.materialParams.cbuffer.c_str());
            return false;
        }
        return true;
    }

    std::optional<MaterialPSOResult> ShaderManager::createMaterialPSO(const MaterialShaderDesc& desc,
                                                                       bool skinned) {
        if (desc.legacy && !desc.legacyBuiltinPipeline.empty()) return std::nullopt;
        if (desc.module.empty()) {
            std::printf("[ShaderManager] Shader '%s' has no module\n", desc.name.c_str());
            return std::nullopt;
        }
        if (desc.vertexLayout != "mesh") {
            std::printf("[ShaderManager] Shader '%s': unsupported vertexLayout '%s' (Stage 1 supports 'mesh')\n",
                        desc.name.c_str(), desc.vertexLayout.c_str());
            return std::nullopt;
        }

        const bool needsReflection = desc.materialParams.declared();
        auto vs = compileShader(desc.rootId, desc.module, desc.vertexEntry,
                                Diligent::SHADER_TYPE_VERTEX, desc.specializations, desc.defines,
                                needsReflection);
        auto ps = compileShader(desc.rootId, desc.module, desc.fragmentEntry,
                                Diligent::SHADER_TYPE_PIXEL, desc.specializations, desc.defines,
                                needsReflection);
        if (!vs || !ps) {
            std::printf("[ShaderManager] Failed to compile material '%s'\n", desc.name.c_str());
            return std::nullopt;
        }

        uint32_t reflectedMaterialParamSize = 0;
        if (needsReflection &&
            !validateMaterialParams(desc, vs.RawPtr(), ps.RawPtr(), reflectedMaterialParamSize)) {
            return std::nullopt;
        }

        auto ci = basePSOCreateInfo();
        const std::string psoName = "mat:" + desc.name + (skinned ? ":skinned" : "");
        ci.PSODesc.Name = psoName.c_str();
        ci.pVS = vs;
        ci.pPS = ps;
        ci.GraphicsPipeline.PrimitiveTopology = Diligent::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        const RenderStateDesc rs = desc.hasInlineRenderStates
                                       ? desc.inlineRenderStates
                                       : resolveShaderRenderStates(desc, {}, &m_config);
        applyRenderStates(ci, rs);

        // Input layout: position(3) + normal(3) + uv0(2) + boneIndices(4) + boneWeights(4)
        // Always 5 elements — non-skinned meshes get identity bone data (index=0, weight=1,0,0,0).
        Diligent::LayoutElement layoutElements[5];
        layoutElements[0] = {0, 0, 3, Diligent::VT_FLOAT32, Diligent::False};
        layoutElements[1] = {1, 0, 3, Diligent::VT_FLOAT32, Diligent::False};
        layoutElements[2] = {2, 0, 2, Diligent::VT_FLOAT32, Diligent::False};
        layoutElements[3] = {3, 0, 4, Diligent::VT_UINT8,   Diligent::False};
        layoutElements[4] = {4, 0, 4, Diligent::VT_FLOAT32, Diligent::False};
        ci.GraphicsPipeline.InputLayout.LayoutElements = layoutElements;
        ci.GraphicsPipeline.InputLayout.NumElements = 5;

        ci.PSODesc.ResourceLayout.DefaultVariableType =
            Diligent::SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC;

        MaterialPSOResult result;
        m_device->CreateGraphicsPipelineState(ci, &result.pso);
        if (!result.pso) {
            std::printf("[ShaderManager] Failed to create material PSO '%s'\n", desc.name.c_str());
            return std::nullopt;
        }

        result.pso->CreateShaderResourceBinding(&result.srb, true);
        result.hasMaterialParams = desc.materialParams.declared();
        result.materialParamBufferSize = desc.materialParams.declared()
                                             ? std::max(reflectedMaterialParamSize,
                                                        desc.materialParams.requiredSize())
                                             : 0;
        std::printf("[ShaderManager] Created material PSO '%s'\n", desc.name.c_str());
        return result;
    }

    std::optional<MaterialPSOResult> ShaderManager::createMaterialPSO(const RenderTemplate& tmpl,
                                                                       bool skinned) {
        const uint64_t hash = core::math::Hash64::hashString(tmpl.fullName, 0);
        const auto* desc = resolveMaterialShader({ "", hash, {} });
        if (!desc) return std::nullopt;
        return createMaterialPSO(*desc, skinned);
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

    bool ShaderManager::buildSamplerDesc(const std::string& presetName,
                                         Diligent::SamplerDesc& out) const {
        const auto* preset = m_config.samplerPreset(presetName);
        if (!preset) return false;
        out = Diligent::SamplerDesc{};
        applySamplerPreset(out, *preset);
        return true;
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

    // --- Template -> render states resolution (temporary Diesel adapter) ---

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

    // --- Specialization resolution (temporary Diesel adapter) ---

    std::string ShaderManager::resolveMaterialType(const std::vector<std::string>& flags) {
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
            specs.push_back({"TOpacity",
                std::find(featureFlags.begin(), featureFlags.end(), "ALPHA_MASKED")
                    != featureFlags.end() ? "AlphaMaskDefault" : "NoOpacity"});
        } else if (category == "opacity" || category == "generic_customizable" || category == "landscape") {
            specs.push_back({"TLighting", resolveLightingType(featureFlags)});
        }

        return specs;
    }

}
