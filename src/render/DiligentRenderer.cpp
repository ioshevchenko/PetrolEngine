#include "DiligentRenderer.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <span>

#include "BasicMath.hpp"
#include "DDSParser.hpp"
#include "TextureAssetProvider.hpp"
#include "NativeWindow.hpp"
#if D3D11_SUPPORTED
#include "EngineFactoryD3D11.h"
#elif VULKAN_SUPPORTED
#include "EngineFactoryVk.h"
#endif
#include "../../third_party/DiligentCore/Graphics/GraphicsTools/interface/MapHelper.hpp"
#include "core/Manager/PackageManager.hpp"
#include "core/Math/Hash64.hpp"
#include "core/ResourceResolver.hpp"
#include "core/Package/IPackageSource.hpp"
#include "core/Package/ResourceUri.hpp"
#include "Shader/ShaderManager.hpp"
// Shared GUI Constants layout — same header the quad shaders #include, so the CPU
// struct can't drift from the GPU cbuffer.
#include "engine/gui_constants.h"

namespace render {
    static bool renderDiagnosticsEnabled() {
        static const bool enabled = [] {
            const char* value = std::getenv("PETROL_RENDER_DIAG");
            return value && value[0] && value[0] != '0';
        }();
        return enabled;
    }

    static void computeCorners(float x, float y, float w, float h, float rotDeg,
                                Diligent::float4& pos01, Diligent::float4& pos23) {
        float x0 = x,     y0 = y;
        float x1 = x + w, y1 = y;
        float x2 = x,     y2 = y + h;
        float x3 = x + w, y3 = y + h;

        if (rotDeg != 0.f) {
            float cx = x + w * 0.5f;
            float cy = y + h * 0.5f;
            float rad = rotDeg * 3.14159265f / 180.f;
            float cosR = std::cos(rad);
            float sinR = std::sin(rad);
            auto rot = [&](float& px, float& py) {
                float dx = px - cx, dy = py - cy;
                px = dx * cosR - dy * sinR + cx;
                py = dx * sinR + dy * cosR + cy;
            };
            rot(x0, y0); rot(x1, y1); rot(x2, y2); rot(x3, y3);
        }

        pos01 = {x0, y0, x1, y1};
        pos23 = {x2, y2, x3, y3};
    }

    struct MeshConstants {
        Diligent::float4x4 MVP;
    };

    // Mirrors the unified `cbuffer PerFrame` shared by the material category shaders
    // (generic.slang, effect.slang, ...). Field order/size MUST stay in sync.
    struct MaterialConstants {
        Diligent::float4x4 MVP;
        Diligent::float4x4 World;
        Diligent::float4x4 WorldIT;
        Diligent::float4   CameraPos;   // .xyz
        Diligent::float4   LightDir;    // .xyz
        Diligent::float4   Params;      // .x = time, .y = intensity, .z = alpha_ref
    };

    // Mirrors shaders/engine/frame.slang (Stage-1 neutral contract, 256 bytes).
    struct FrameConstants {
        Diligent::float4x4 MVP;
        Diligent::float4x4 World;
        Diligent::float4x4 WorldIT;
        Diligent::float4   CameraPos;   // xyz = camera world position
        Diligent::float4   LightDir;    // xyz = primary light direction
        Diligent::float4   Time;        // x = scene seconds
        Diligent::float4   Params;      // x = intensity, y = alpha_ref
    };

    struct TextVertex {
        Diligent::float4 position;
        Diligent::float4 color;
        Diligent::float2 texcoord;
    };

    struct TextConstants {
        Diligent::float4x4 view_proj_matrix;
    };

    static constexpr uint32_t MAX_SKIN_BONES = 128;
    struct SkinningConstants {
        Diligent::float4x4 bonePalette[MAX_SKIN_BONES];
        int32_t skinningEnabled;
        int32_t _pad[3];
    };

    static constexpr size_t MAX_TEXT_GLYPHS = 1024;
    static constexpr size_t MAX_TEXT_VERTICES = MAX_TEXT_GLYPHS * 6;

    DiligentRenderer::~DiligentRenderer() {
        if (active() == this) publishActive(nullptr);
    }

    DiligentRenderer::DiligentRenderer(SDL_Window *window) {
        Diligent::NativeWindow diligentWindow = getNativeWindow(window);
        Diligent::SwapChainDesc SCDesc;

#if D3D11_SUPPORTED
        Diligent::EngineD3D11CreateInfo EngineCI;
        Diligent::IEngineFactoryD3D11 *pFactoryD3D11 = Diligent::LoadAndGetEngineFactoryD3D11();
        pFactoryD3D11->CreateDeviceAndContextsD3D11(EngineCI, &m_pDevice, &m_pImmediateContext);
        pFactoryD3D11->CreateSwapChainD3D11(m_pDevice, m_pImmediateContext, SCDesc, Diligent::FullScreenModeDesc{},
                                            diligentWindow, &m_pSwapChain);
#elif VULKAN_SUPPORTED
        Diligent::EngineVkCreateInfo EngineCI;
        EngineCI.DynamicHeapSize = 64u << 20;
        Diligent::IEngineFactoryVk *pFactoryVk = Diligent::GetEngineFactoryVk();
        pFactoryVk->CreateDeviceAndContextsVk(EngineCI, &m_pDevice, &m_pImmediateContext);
        pFactoryVk->CreateSwapChainVk(m_pDevice, m_pImmediateContext, SCDesc, diligentWindow, &m_pSwapChain);
#else
#error "Neither D3D11 nor Vulkan backend is enabled"
#endif
        publishActive(this);
    }

    void DiligentRenderer::clear(const core::Color &color) {
        float ClearColor[] = {color.r, color.g, color.b, color.a};

        Diligent::ITextureView *pRTV = m_pSwapChain->GetCurrentBackBufferRTV();
        Diligent::ITextureView *pDSV = m_pSwapChain->GetDepthBufferDSV();
        m_pImmediateContext->SetRenderTargets(1, &pRTV, pDSV, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

        const auto& sc = m_pSwapChain->GetDesc();
        Diligent::Rect fullScreen;
        fullScreen.left = 0;
        fullScreen.top = 0;
        fullScreen.right = static_cast<int32_t>(sc.Width);
        fullScreen.bottom = static_cast<int32_t>(sc.Height);
        m_pImmediateContext->SetScissorRects(1, &fullScreen, 0, 0);

        m_pImmediateContext->ClearRenderTarget(pRTV, ClearColor, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
        m_pImmediateContext->ClearDepthStencil(pDSV, Diligent::CLEAR_DEPTH_FLAG, 1.f, 0,
                                               Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    }

    // Screen pixel→NDC ortho, matching the layout used with mul(corner, M):
    // [0,W]→[-1,1], [0,H]→[1,-1] (Y flipped). This is the default GUI transform.
    static Diligent::float4x4 screenOrtho(float W, float H) {
        Diligent::float4x4 m;
        m = {};
        m.m00 =  2.f / W;  m.m30 = -1.f;
        m.m11 = -2.f / H;  m.m31 =  1.f;
        m.m22 =  1.f;
        m.m33 =  1.f;
        return m;
    }

    Diligent::float4x4 DiligentRenderer::currentGuiTransform() const {
        if (!m_transformStack.empty()) return m_transformStack.top();
        const auto& sc = m_pSwapChain->GetDesc();
        return screenOrtho(static_cast<float>(sc.Width), static_cast<float>(sc.Height));
    }

    void DiligentRenderer::pushTransform(const float* m16) {
        Diligent::float4x4 m;
        std::memcpy(&m, m16, sizeof(float) * 16);
        m_transformStack.push(m);
    }

    void DiligentRenderer::popTransform() {
        if (!m_transformStack.empty()) m_transformStack.pop();
    }

    void DiligentRenderer::fillRect(float x, float y, float w, float h, const core::Color &color, float rotation) {
        auto* bp = m_shaderManager->builtinPSO(guiPipeline("rect"));
        if (!bp || !bp->pso) return;

        {
            Diligent::MapHelper<GuiConstants> cb(m_pImmediateContext, m_pBuffer, Diligent::MAP_WRITE,
                                              Diligent::MAP_FLAG_DISCARD);
            computeCorners(x, y, w, h, rotation, cb->pos01, cb->pos23);
            cb->uvRect = {0, 0, 1, 1};
            cb->color = {color.r, color.g, color.b, color.a};
            cb->transform = currentGuiTransform();
            const auto &sc = m_pSwapChain->GetDesc();
            cb->viewport = {static_cast<float>(sc.Width), static_cast<float>(sc.Height)};
        }

        m_pImmediateContext->SetPipelineState(bp->pso);
        m_pImmediateContext->CommitShaderResources(bp->srb, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

        Diligent::DrawAttribs drawAttrs;
        drawAttrs.NumVertices = 4;
        m_pImmediateContext->Draw(drawAttrs);
    }

    void DiligentRenderer::drawText(float x, float y, std::string_view text, font::Font &font, const core::Color &color,
                                    float scale) {
        // Plain-string draw: lay the run out on one baseline (the UI's TextWidget does its
        // own layout and calls drawGlyphs directly), then share the batching
        // path below.
        std::vector<GlyphDraw> items;
        items.reserve(text.size());

        float cursorX = x;
        float cursorY = y;
        const float lineH = static_cast<float>(font.getLineHeight()) * scale;

        size_t i = 0;
        while (i < text.size()) {
            int32_t cp;
            uint8_t c = text[i];
            if (c < 0x80) { cp = c; i += 1; }
            else if (c < 0xE0) { cp = (c & 0x1F) << 6 | (text[i+1] & 0x3F); i += 2; }
            else if (c < 0xF0) { cp = (c & 0x0F) << 12 | (text[i+1] & 0x3F) << 6 | (text[i+2] & 0x3F); i += 3; }
            else { cp = (c & 0x07) << 18 | (text[i+1] & 0x3F) << 12 | (text[i+2] & 0x3F) << 6 | (text[i+3] & 0x3F); i += 4; }

            if (cp == '\n') {
                cursorX = x;
                cursorY += lineH;
                continue;
            }
            const auto glyph = font.getGlyph(cp);
            if (!glyph) continue;
            items.push_back({cp, cursorX, cursorY, color});
            cursorX += glyph->xAdvance * scale;
        }

        drawGlyphs(items.data(), items.size(), font, scale);
    }

    void DiligentRenderer::drawGlyphs(const GlyphDraw* items, size_t count, font::Font &font, float scale) {
        if (!items || count == 0) return;

        auto* textPSO = m_shaderManager->builtinPSO(guiPipeline("text"));
        if (!textPSO || !textPSO->pso) return;

        // Glyph quads carry their local pixel coords; the current GUI transform
        // (screen ortho by default, pixelToWorld × viewProj for a linked workspace)
        // maps them to clip — so text renders 2D or in 3D through the same path.
        {
            Diligent::MapHelper<TextConstants> cb(m_pImmediateContext, m_pTextCB,
                                                   Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD);
            cb->view_proj_matrix = currentGuiTransform();
        }

        m_pImmediateContext->SetPipelineState(textPSO->pso);

        std::vector<TextVertex> vertices;
        vertices.reserve(256);
        std::string currentTexture;

        auto flushBatch = [&]() {
            if (vertices.empty()) return;
            {
                Diligent::MapHelper<TextVertex> mapped(m_pImmediateContext, m_pTextVB,
                    Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD);
                std::memcpy(mapped, vertices.data(), vertices.size() * sizeof(TextVertex));
            }
            Diligent::IBuffer* pBuffs[] = {m_pTextVB};
            Diligent::Uint64 offsets[] = {0};
            m_pImmediateContext->SetVertexBuffers(0, 1, pBuffs, offsets,
                Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                Diligent::SET_VERTEX_BUFFERS_FLAG_RESET);
            Diligent::DrawAttribs drawAttrs;
            drawAttrs.NumVertices = static_cast<Diligent::Uint32>(vertices.size());
            m_pImmediateContext->Draw(drawAttrs);
            vertices.clear();
        };

        for (size_t n = 0; n < count; ++n) {
            const GlyphDraw& item = items[n];
            const auto glyph = font.getGlyph(item.codepoint);
            if (!glyph) continue;

            if (glyph->texturePath != currentTexture) {
                flushBatch();
                auto* texView = lookupTextureView(glyph->texturePath);
                if (!texView) continue;
                textPSO->srb->GetVariableByName(Diligent::SHADER_TYPE_PIXEL, "diffuse_texture")->Set(texView);
                m_pImmediateContext->CommitShaderResources(
                    textPSO->srb, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
                currentTexture = glyph->texturePath;
            }

            const Diligent::float4 col = {item.color.r, item.color.g, item.color.b, item.color.a};

            float tw = static_cast<float>(glyph->textureWidth);
            float th = static_cast<float>(glyph->textureHeight);

            float gx = item.x + glyph->xOffset * scale;
            float gy = item.y + glyph->yOffset * scale;
            float gw = glyph->w * scale;
            float gh = glyph->h * scale;

            float u0 = glyph->x / tw, v0 = glyph->y / th;
            float u1 = (glyph->x + glyph->w) / tw, v1 = (glyph->y + glyph->h) / th;

            // Two triangles per glyph
            vertices.push_back({{gx,      gy,      0, 1}, col, {u0, v0}});
            vertices.push_back({{gx + gw, gy,      0, 1}, col, {u1, v0}});
            vertices.push_back({{gx,      gy + gh, 0, 1}, col, {u0, v1}});
            vertices.push_back({{gx + gw, gy,      0, 1}, col, {u1, v0}});
            vertices.push_back({{gx + gw, gy + gh, 0, 1}, col, {u1, v1}});
            vertices.push_back({{gx,      gy + gh, 0, 1}, col, {u0, v1}});

            if (vertices.size() >= MAX_TEXT_VERTICES)
                flushBatch();
        }

        flushBatch();
    }

    void DiligentRenderer::bindBuiltinCB() {
        auto makeCB = [&](const char* name, size_t size,
                          Diligent::RefCntAutoPtr<Diligent::IBuffer>& out) {
            Diligent::BufferDesc d;
            d.Name           = name;
            d.Size           = size;
            d.Usage          = Diligent::USAGE_DYNAMIC;
            d.BindFlags      = Diligent::BIND_UNIFORM_BUFFER;
            d.CPUAccessFlags = Diligent::CPU_ACCESS_WRITE;
            m_pDevice->CreateBuffer(d, nullptr, &out);
        };

        // Shared constant buffers, referenced by name from pipelines.xml (cbuffer="...").
        makeCB("GUI Constants CB", sizeof(GuiConstants),  m_pBuffer);
        makeCB("Mesh CB",          sizeof(MeshConstants), m_pMeshCB);
        makeCB("Skinning CB",      sizeof(SkinningConstants), m_pSkinCB);
        makeCB("Text CB",          sizeof(TextConstants), m_pTextCB);

        // Text also needs a dynamic vertex buffer (rebuilt per drawText batch).
        Diligent::BufferDesc textVBDesc;
        textVBDesc.Name           = "Text VB";
        textVBDesc.Size           = sizeof(TextVertex) * MAX_TEXT_VERTICES;
        textVBDesc.Usage          = Diligent::USAGE_DYNAMIC;
        textVBDesc.BindFlags      = Diligent::BIND_VERTEX_BUFFER;
        textVBDesc.CPUAccessFlags = Diligent::CPU_ACCESS_WRITE;
        m_pDevice->CreateBuffer(textVBDesc, nullptr, &m_pTextVB);

        // Map a pipeline's cbuffer="" id to (shared buffer, static var name in the shader).
        struct CBBinding { Diligent::IBuffer* buf; const char* var; };
        auto cbFor = [&](const std::string& id) -> CBBinding {
            if (id == "shared") return {m_pBuffer, "Constants"};
            if (id == "ortho")  return {m_pTextCB, "Constants"};
            if (id == "mesh")   return {m_pMeshCB, "MeshCB"};
            return {nullptr, nullptr};
        };

        // Single data-driven pass: bind the declared shared CB and create the SRB for every
        // builtin pipeline. Adding a builtin = editing pipelines.xml only, no change here.
        for (auto& [name, desc] : m_shaderManager->config().pipelines()) {
            auto* bp = m_shaderManager->builtinPSO(name);
            if (!bp || !bp->pso) continue;

            auto binding = cbFor(desc.cbuffer);
            if (binding.buf) {
                if (auto* v = bp->pso->GetStaticVariableByName(Diligent::SHADER_TYPE_VERTEX, binding.var))
                    v->Set(binding.buf);
                if (auto* v = bp->pso->GetStaticVariableByName(Diligent::SHADER_TYPE_PIXEL, binding.var))
                    v->Set(binding.buf);
            }
            bp->pso->CreateShaderResourceBinding(&bp->srb, true);
        }
    }

    void DiligentRenderer::initShaderSystem(const std::filesystem::path& shaderDir,
                                             const std::filesystem::path& cacheDir,
                                             const std::vector<std::filesystem::path>& moduleShaderDirs) {
        std::vector<shader::ShaderRoot> roots;
        roots.push_back({"core", shaderDir});
        std::vector<std::pair<std::string, std::filesystem::path>> moduleRoots;
        for (const auto& dir : moduleShaderDirs) {
            std::error_code ec;
            if (!std::filesystem::is_directory(dir, ec) || ec) continue;
            std::string id = dir.parent_path().filename().string();
            if (id.empty()) id = dir.filename().string();
            if (id.empty() || id == "core") continue;
            const bool duplicate = std::any_of(moduleRoots.begin(), moduleRoots.end(),
                                               [&](const auto& entry) { return entry.first == id; });
            if (!duplicate) moduleRoots.emplace_back(std::move(id), dir);
        }
        std::sort(moduleRoots.begin(), moduleRoots.end(),
                  [](const auto& a, const auto& b) { return a.first < b.first; });
        for (auto& [id, dir] : moduleRoots) roots.push_back({std::move(id), std::move(dir)});

        m_shaderManager = std::make_unique<shader::ShaderManager>(
            m_pDevice.RawPtr(), m_pSwapChain.RawPtr(), std::move(roots), cacheDir);

        m_shaderManager->loadConfig(shaderDir / "pipelines.xml");
        m_shaderManager->createBuiltinPSOs();
        bindBuiltinCB();

        {
            Diligent::SamplerDesc sd;
            sd.MinFilter = sd.MagFilter = sd.MipFilter = Diligent::FILTER_TYPE_ANISOTROPIC;
            sd.AddressU = sd.AddressV = sd.AddressW = Diligent::TEXTURE_ADDRESS_WRAP;
            sd.MaxAnisotropy = 8;
            m_pDevice->CreateSampler(sd, &m_pMaterialSampler);
        }
        auto makeFallback = [&](const char* name, uint32_t pixel,
                                Diligent::RefCntAutoPtr<Diligent::ITextureView>& out) {
            Diligent::TextureDesc td;
            td.Name = name;
            td.Type = Diligent::RESOURCE_DIM_TEX_2D;
            td.Width = 1; td.Height = 1;
            td.Format = Diligent::TEX_FORMAT_RGBA8_UNORM;
            td.BindFlags = Diligent::BIND_SHADER_RESOURCE;
            td.Usage = Diligent::USAGE_IMMUTABLE;
            Diligent::TextureSubResData sub;
            sub.pData = &pixel; sub.Stride = 4;
            Diligent::TextureData data; data.pSubResources = &sub; data.NumSubresources = 1;
            Diligent::RefCntAutoPtr<Diligent::ITexture> tex;
            m_pDevice->CreateTexture(td, &data, &tex);
            if (tex) out = tex->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
        };
        // RGBA8 bytes are R,G,B,A in memory: 0xAABBGGRR packs (R,G,B,A).
        makeFallback("WhiteFallback", 0xFFFFFFFFu, m_pWhiteTexView);
        makeFallback("BlackFallback", 0xFF000000u, m_pBlackTexView);
        makeFallback("FlatNormalFallback", 0xFFFF8080u, m_pFlatNormalTexView); // (128,128,255,255)
        makeFallback("TransparentFallback", 0x00000000u, m_pTransparentTexView);

        {
            Mesh::ExtVertex ext{};
            ext.u1 = ext.v1 = 0.f;
            ext.r = ext.g = ext.b = ext.a = 1.f;
            ext.tx = 1.f; ext.ty = 0.f; ext.tz = 0.f;
            ext.bx = 0.f; ext.by = 1.f; ext.bz = 0.f;
            Diligent::BufferDesc desc;
            desc.Name = "DefaultExtVertex";
            desc.Size = sizeof(ext);
            desc.Usage = Diligent::USAGE_IMMUTABLE;
            desc.BindFlags = Diligent::BIND_VERTEX_BUFFER;
            Diligent::BufferData data;
            data.pData = &ext;
            data.DataSize = sizeof(ext);
            m_pDevice->CreateBuffer(desc, &data, &m_pDefaultExtVertexBuffer);
        }

        std::printf("[render] Shader system initialized: shaders=%s cache=%s moduleRoots=%zu\n",
                    shaderDir.string().c_str(), cacheDir.string().c_str(), moduleRoots.size());
    }

    static std::string hexHash(uint64_t value) {
        char buf[17];
        std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(value));
        return buf;
    }

    std::string DiligentRenderer::materialPSOKey(const MaterialDrawData& material) {
        if (!material.shader.empty()) {
            std::string key = "shader:";
            key += material.shader;
            if (material.flags) {
                auto flags = *material.flags;
                std::sort(flags.begin(), flags.end());
                flags.erase(std::unique(flags.begin(), flags.end()), flags.end());
                for (const auto& flag : flags) {
                    key += '|';
                    key += flag;
                }
            }
            return key;
        }
        return "legacy:" + hexHash(material.legacyTemplateHash);
    }

    const core::package::ResourceIdentity* DiligentRenderer::textureIdentityForSlot(
        const MaterialDrawData& material, std::string_view slot) const {
        if (!material.textureSources) return nullptr;
        for (const auto& [name, identity] : *material.textureSources) {
            if (name == slot && identity.valid()) return &identity;
        }
        return nullptr;
    }

    std::string DiligentRenderer::textureCacheKeyForSlot(const MaterialDrawData& material,
                                                         std::string_view slot,
                                                         const std::string& path) const {
        if (const auto* identity = textureIdentityForSlot(material, slot))
            return identity->cacheKey();
        if (!path.empty()) {
            auto resolved = core::package::resolveActiveResource(
                path, "texture", material.dependencyContext);
            if (resolved.found()) return resolved.identity.cacheKey();
        }
        return path;
    }

    std::string DiligentRenderer::materialInstanceKey(const std::string& psoKey,
                                                       const MaterialDrawData& material,
                                                       bool skinned) {
        std::string key = psoKey;
        key += skinned ? "|sk:1" : "|sk:0";
        auto appendFloat = [&](float value) {
            uint32_t bits = 0;
            std::memcpy(&bits, &value, sizeof(bits));
            key += ','; key += hexHash(bits);
        };
        key += "|i:"; appendFloat(material.intensity);
        key += "|a:"; appendFloat(material.alphaRef);
        if (material.textures) {
            auto textures = *material.textures;
            std::sort(textures.begin(), textures.end());
            for (const auto& [slot, path] : textures) {
                key += "|t:"; key += slot; key += '=';
                const core::package::ResourceIdentity* identity = nullptr;
                if (material.textureSources) {
                    for (const auto& [name, candidate] : *material.textureSources) {
                        if (name == slot && candidate.valid()) {
                            identity = &candidate;
                            break;
                        }
                    }
                }
                if (identity) {
                    key += identity->cacheKey();
                } else {
                    auto resolved = core::package::resolveActiveResource(
                        path, "texture", material.dependencyContext);
                    key += resolved.found() ? resolved.identity.cacheKey() : path;
                }
            }
        }
        if (material.params) {
            auto params = *material.params;
            std::sort(params.begin(), params.end(),
                      [](const core::MaterialParamValue& a, const core::MaterialParamValue& b) {
                          return a.name < b.name;
                      });
            for (const auto& param : params) {
                key += "|p:"; key += param.name; key += '=';
                key += std::to_string(param.components);
                for (uint8_t i = 0; i < param.components && i < 4; ++i)
                    appendFloat(param.values[i]);
            }
        }
        return key;
    }

    std::string DiligentRenderer::materialInstanceKeyFor(const MaterialDrawData& material,
                                                         bool skinned) {
        return materialInstanceKey(materialPSOKey(material), material, skinned);
    }

    Diligent::ITextureView* DiligentRenderer::fallbackTextureView(shader::TextureFallback fallback) const {
        switch (fallback) {
            case shader::TextureFallback::White: return m_pWhiteTexView.RawPtr();
            case shader::TextureFallback::Black: return m_pBlackTexView.RawPtr();
            case shader::TextureFallback::FlatNormal: return m_pFlatNormalTexView.RawPtr();
            case shader::TextureFallback::Transparent: return m_pTransparentTexView.RawPtr();
        }
        return m_pWhiteTexView.RawPtr();
    }

    Diligent::ISampler* DiligentRenderer::getOrCreateSampler(const std::string& presetName) {
        if (presetName.empty()) return m_pMaterialSampler.RawPtr();
        if (const auto it = m_samplerCache.find(presetName); it != m_samplerCache.end())
            return it->second.RawPtr();
        if (!m_shaderManager) return m_pMaterialSampler.RawPtr();
        Diligent::SamplerDesc desc;
        if (!m_shaderManager->buildSamplerDesc(presetName, desc)) {
            std::printf("[DiligentRenderer] Unknown sampler preset '%s'\n", presetName.c_str());
            return m_pMaterialSampler.RawPtr();
        }
        Diligent::RefCntAutoPtr<Diligent::ISampler> sampler;
        m_pDevice->CreateSampler(desc, &sampler);
        if (!sampler) return m_pMaterialSampler.RawPtr();
        const auto [it, inserted] = m_samplerCache.emplace(presetName, sampler);
        (void)inserted;
        return it->second.RawPtr();
    }

    void DiligentRenderer::fillMaterialParams(Diligent::IBuffer* paramsCb,
                                              uint32_t bufferSize,
                                              const shader::MaterialShaderDesc& desc,
                                              const MaterialDrawData& material) {
        if (!paramsCb || bufferSize == 0) return;
        std::vector<uint8_t> bytes(bufferSize, 0);
        for (const auto& field : desc.materialParams.fields) {
            std::array<float, 4> values = field.defaultValue;
            const core::MaterialParamValue* supplied = nullptr;
            if (material.params) {
                for (const auto& param : *material.params) {
                    if (param.name == field.name) { supplied = &param; break; }
                }
            }
            if (supplied) {
                const uint8_t components = shader::materialParamComponents(field.type);
                for (uint8_t i = 0; i < components && i < supplied->components && i < 4; ++i)
                    values[i] = supplied->values[i];
            } else if (field.name == "alphaRef") {
                values[0] = material.alphaRef;
            } else if (field.name == "intensity") {
                values[0] = material.intensity;
            }
            const uint32_t size = shader::materialParamComponents(field.type) * 4u;
            if (field.offset + size <= bufferSize &&
                field.offset + size <= bytes.size()) {
                std::memcpy(bytes.data() + field.offset, values.data(), size);
            }
        }
        Diligent::MapHelper<uint8_t> mapped(m_pImmediateContext, paramsCb,
                                             Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD);
        if (bufferSize > 0) std::memcpy(&mapped[0], bytes.data(), bufferSize);
    }

    CachedPSO* DiligentRenderer::getOrCreateMaterialPSO(uint64_t templateHash, bool skinned) {
        MaterialDrawData material;
        material.legacyTemplateHash = templateHash;
        return getOrCreateMaterialPSO(material, skinned);
    }

    CachedPSO* DiligentRenderer::getOrCreateMaterialPSO(const MaterialDrawData& material,
                                                         bool skinned) {
        auto& cache = skinned ? m_skinnedMaterialPSOCache : m_materialPSOCache;
        const std::string key = materialPSOKey(material);
        if (const auto it = cache.find(key); it != cache.end())
            return &it->second;
        if (!m_shaderManager || !material.hasShader()) return nullptr;

        shader::ShaderDescQuery query;
        query.shaderName = std::string(material.shader);
        query.legacyTemplateHash = material.shader.empty() ? material.legacyTemplateHash : 0;
        if (material.flags) query.flags = *material.flags;
        const auto* desc = m_shaderManager->resolveMaterialShader(query);
        if (!desc) return nullptr;

        CachedPSO cached;
        cached.desc = *desc;
        cached.legacy = desc->legacy;
        cached.blended = desc->hasInlineRenderStates && desc->inlineRenderStates.blendEnable;

        // Flat template (Text, VertexColorTextured, ...) -> mapped builtin PSO.
        if (desc->legacy && !desc->legacyBuiltinPipeline.empty()) {
            auto* builtin = m_shaderManager->builtinPSO(desc->legacyBuiltinPipeline);
            if (!builtin || !builtin->pso) return nullptr;
            cached.builtinFlat = true;
            cached.pso = builtin->pso;
            builtin->pso->CreateShaderResourceBinding(&cached.srb, true);
            Diligent::BufferDesc cbDesc;
            cbDesc.Name = "FlatTemplateCB";
            cbDesc.Size = sizeof(MeshConstants);
            cbDesc.Usage = Diligent::USAGE_DYNAMIC;
            cbDesc.BindFlags = Diligent::BIND_UNIFORM_BUFFER;
            cbDesc.CPUAccessFlags = Diligent::CPU_ACCESS_WRITE;
            m_pDevice->CreateBuffer(cbDesc, nullptr, &cached.cb);
            if (cached.srb) {
                if (auto* cbVar = cached.srb->GetVariableByName(Diligent::SHADER_TYPE_VERTEX, "Constants"))
                    cbVar->Set(cached.cb);
            }
            const auto [it, inserted] = cache.emplace(key, std::move(cached));
            (void)inserted;
            return &it->second;
        }

        auto result = m_shaderManager->createMaterialPSO(*desc, skinned);
        if (!result) return nullptr;
        cached.pso = std::move(result->pso);
        cached.srb = std::move(result->srb);
        cached.hasMaterialParams = result->hasMaterialParams;
        cached.materialParamBufferSize = result->materialParamBufferSize;

        Diligent::BufferDesc cbDesc;
        cbDesc.Name = desc->legacy ? "MaterialCB" : "FrameCB";
        cbDesc.Size = desc->legacy ? sizeof(MaterialConstants) : sizeof(FrameConstants);
        cbDesc.Usage = Diligent::USAGE_DYNAMIC;
        cbDesc.BindFlags = Diligent::BIND_UNIFORM_BUFFER;
        cbDesc.CPUAccessFlags = Diligent::CPU_ACCESS_WRITE;
        m_pDevice->CreateBuffer(cbDesc, nullptr, &cached.cb);

        const auto [it, inserted] = cache.emplace(key, std::move(cached));
        (void)inserted;
        return &it->second;
    }
    const char* DiligentRenderer::guiPipeline(const char* base) const {
        if (!m_worldSpaceGui || !base) return base;
        auto it = m_depthPipelineNames.find(base);
        if (it == m_depthPipelineNames.end()) {
            std::string candidate = std::string(base) + "_depth";
            const bool exists = m_shaderManager && m_shaderManager->builtinPSO(candidate.c_str());
            it = m_depthPipelineNames.emplace(base, exists ? candidate : std::string(base)).first;
        }
        return it->second.c_str();
    }

    // Slang flattens material textures to names like "gMaterial_diffuseTexture_0"; map a
    // material_config slot ("diffuse_texture") to the keyword that appears in that name.
    static const char* diffuseKeywordForSlot(const std::string& slot) {
        if (slot.find("diffuse") != std::string::npos)    return "diffuse";
        if (slot.find("bump_normal") != std::string::npos) return "normal";
        if (slot.find("normal") != std::string::npos)      return "normal";
        if (slot.find("reflection") != std::string::npos)  return "reflection";
        if (slot.find("material") != std::string::npos)    return "gsma";
        if (slot.find("opacity") != std::string::npos)     return "opacity";
        if (slot.find("illumination") != std::string::npos) return "emissive";
        return nullptr;
    }

    static bool samplerMatchesTextureResource(const std::string& textureResource,
                                              const std::string& samplerResource) {
        auto replaceSuffix = [&](const std::string& suffix, const std::string& replacement) {
            if (textureResource.size() >= suffix.size() &&
                textureResource.compare(textureResource.size() - suffix.size(), suffix.size(), suffix) == 0) {
                return textureResource.substr(0, textureResource.size() - suffix.size()) + replacement;
            }
            return std::string{};
        };
        if (samplerResource == replaceSuffix("Texture", "Sampler")) return true;
        if (samplerResource == replaceSuffix("texture", "sampler")) return true;
        if (samplerResource == textureResource + "_sampler") return true;
        if (samplerResource == textureResource + "Sampler") return true;
        return false;
    }

    bool DiligentRenderer::bindMaterialInstance(Diligent::IShaderResourceBinding* srb,
            Diligent::IBuffer* frameCb,
            Diligent::IBuffer* paramsCb,
            const CachedPSO& cached,
            const MaterialDrawData& material) {
        bool complete = true;
        static const std::vector<std::pair<std::string, std::string>> noTextures;
        const auto& textures = material.textures ? *material.textures : noTextures;

        if (cached.desc.legacyKeywordFallback) {
            // Preserve the legacy keyword-based texture binding and MaterialConstants layout.
            for (auto stage : {Diligent::SHADER_TYPE_VERTEX, Diligent::SHADER_TYPE_PIXEL}) {
                const Diligent::Uint32 n = srb->GetVariableCount(stage);
                for (Diligent::Uint32 i = 0; i < n; ++i) {
                    auto* var = srb->GetVariableByIndex(stage, i);
                    Diligent::ShaderResourceDesc rd;
                    var->GetResourceDesc(rd);
                    std::string name = rd.Name ? rd.Name : "";
                    if (rd.Type == Diligent::SHADER_RESOURCE_TYPE_CONSTANT_BUFFER) {
                        if (name.find("Skinning") != std::string::npos ||
                            name.find("skin") != std::string::npos) {
                            var->Set(m_pSkinCB);
                        } else {
                            var->Set(frameCb);
                        }
                    } else if (rd.Type == Diligent::SHADER_RESOURCE_TYPE_SAMPLER) {
                        if (m_pMaterialSampler) var->Set(m_pMaterialSampler);
                    } else if (rd.Type == Diligent::SHADER_RESOURCE_TYPE_TEXTURE_SRV) {
                        std::string lname = name;
                        for (auto& c : lname) c = static_cast<char>(::tolower(c));
                        Diligent::ITextureView* bind = nullptr;
                        bool hadPath = false;
                        for (const auto& [slot, path] : textures) {
                            const char* kw = diffuseKeywordForSlot(slot);
                            if (!kw || path.empty()) continue;
                            if (lname.find(kw) == std::string::npos) continue;
                            hadPath = true;
                            bind = lookupTextureView(
                                textureCacheKeyForSlot(material, slot, path));
                            break;
                        }
                        if (!bind) {
                            bind = m_pWhiteTexView;
                            if (hadPath) complete = false;
                        }
                        if (bind) var->Set(bind);
                    }
                }
            }
            return complete;
        }

        const auto& desc = cached.desc;
        for (auto stage : {Diligent::SHADER_TYPE_VERTEX, Diligent::SHADER_TYPE_PIXEL}) {
            const Diligent::Uint32 n = srb->GetVariableCount(stage);
            for (Diligent::Uint32 i = 0; i < n; ++i) {
                auto* var = srb->GetVariableByIndex(stage, i);
                Diligent::ShaderResourceDesc rd;
                var->GetResourceDesc(rd);
                const std::string name = rd.Name ? rd.Name : "";
                if (rd.Type == Diligent::SHADER_RESOURCE_TYPE_CONSTANT_BUFFER) {
                    if (name.find("Skinning") != std::string::npos ||
                        name.find("skin") != std::string::npos) {
                        var->Set(m_pSkinCB);
                    } else if (desc.materialParams.declared() &&
                               name == desc.materialParams.cbuffer) {
                        if (paramsCb) var->Set(paramsCb);
                    } else {
                        var->Set(frameCb);
                    }
                } else if (rd.Type == Diligent::SHADER_RESOURCE_TYPE_SAMPLER) {
                    const shader::TextureSlotDesc* matchedSlot = nullptr;
                    for (const auto& slot : desc.textures) {
                        if (samplerMatchesTextureResource(slot.resource, name)) {
                            matchedSlot = &slot;
                            break;
                        }
                    }
                    if (matchedSlot) var->Set(getOrCreateSampler(matchedSlot->sampler));
                    else if (m_pMaterialSampler) var->Set(m_pMaterialSampler);
                } else if (rd.Type == Diligent::SHADER_RESOURCE_TYPE_TEXTURE_SRV) {
                    const shader::TextureSlotDesc* matchedSlot = nullptr;
                    for (const auto& slot : desc.textures) {
                        if (slot.resource == name) {
                            matchedSlot = &slot;
                            break;
                        }
                    }
                    if (!matchedSlot) {
                        if (auto* fallback = fallbackTextureView(shader::TextureFallback::White))
                            var->Set(fallback);
                        continue;
                    }
                    const std::string* path = nullptr;
                    for (const auto& [slot, texturePath] : textures) {
                        if (slot == matchedSlot->slot) {
                            path = &texturePath;
                            break;
                        }
                    }
                    Diligent::ITextureView* view = nullptr;
                    if (path && !path->empty()) {
                        view = lookupTextureView(
                            textureCacheKeyForSlot(material, matchedSlot->slot, *path));
                        if (!view) complete = false;
                    }
                    if (!view) view = fallbackTextureView(matchedSlot->fallback);
                    if (view) var->Set(view);
                }
            }
        }
        return complete;
    }

    void DiligentRenderer::drawMesh(Mesh& mesh, const Diligent::float4x4& mvp,
                                    const Diligent::float4x4& world,
                                    const MaterialDrawData& material,
                                    const std::vector<SkinBoneMatrix>* skinPalette,
                                    const uint32_t* baseIndex,
                                    const uint32_t* numIndices) const {
        auto* meshBP = m_shaderManager ? m_shaderManager->builtinPSO("mesh") : nullptr;
        if (!meshBP || !meshBP->pso) return;

        Diligent::IPipelineState* pso = meshBP->pso;
        Diligent::IShaderResourceBinding* srb = meshBP->srb;
        Diligent::IBuffer* cb = m_pMeshCB;
        const CachedPSO* psoInfo = nullptr;

        const bool useSkinnedPSO = mesh.isSkinned() && skinPalette && !skinPalette->empty();

        if (material.hasShader()) {
            auto* self = const_cast<DiligentRenderer*>(this);
            auto* cached = self->getOrCreateMaterialPSO(material, useSkinnedPSO);
            if (cached && cached->pso) {
                pso = cached->pso;
                cb = cached->cb;
                psoInfo = cached;

                const std::string instKey =
                    self->materialInstanceKey(self->materialPSOKey(material), material, useSkinnedPSO);
                auto& inst = self->m_materialInstanceCache[instKey];
                if (!inst.srb) {
                    cached->pso->CreateShaderResourceBinding(&inst.srb, true);
                    inst.cb = cached->cb;
                    if (cached->hasMaterialParams && cached->materialParamBufferSize > 0) {
                        Diligent::BufferDesc paramsDesc;
                        paramsDesc.Name = "MaterialParamsCB";
                        paramsDesc.Size = cached->materialParamBufferSize;
                        paramsDesc.Usage = Diligent::USAGE_DYNAMIC;
                        paramsDesc.BindFlags = Diligent::BIND_UNIFORM_BUFFER;
                        paramsDesc.CPUAccessFlags = Diligent::CPU_ACCESS_WRITE;
                        m_pDevice->CreateBuffer(paramsDesc, nullptr, &inst.paramsCb);
                        self->fillMaterialParams(inst.paramsCb, cached->materialParamBufferSize,
                                                 cached->desc, material);
                    }
                }
                if (!inst.complete) {
                    inst.complete = self->bindMaterialInstance(
                        inst.srb, cached->cb, inst.paramsCb.RawPtr(), *cached, material);
                }
                srb = inst.srb;
                cb = inst.cb;
            }
        }

        if (psoInfo) {
            if (psoInfo->builtinFlat) {
                Diligent::MapHelper<MeshConstants> mapped(m_pImmediateContext, cb,
                                                           Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD);
                mapped->MVP = mvp;
            } else if (psoInfo->legacy) {
                Diligent::MapHelper<MaterialConstants> mapped(m_pImmediateContext, cb,
                                                               Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD);
                mapped->MVP = mvp;
                mapped->World = world;
                mapped->WorldIT = world.Inverse().Transpose();
                mapped->CameraPos = {0, 0, 0, 0};
                mapped->LightDir = {0, 0, -1, 0};
                mapped->Params = {0, material.intensity, material.alphaRef, 0};
            } else {
                Diligent::MapHelper<FrameConstants> mapped(m_pImmediateContext, cb,
                                                            Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD);
                mapped->MVP = mvp;
                mapped->World = world;
                mapped->WorldIT = world.Inverse().Transpose();
                mapped->CameraPos = {m_frameCameraPos[0], m_frameCameraPos[1], m_frameCameraPos[2], 0};
                mapped->LightDir = {0, 0, -1, 0};
                mapped->Time = {m_frameTime, 0, 0, 0};
                mapped->Params = {material.intensity, material.alphaRef, 0, 0};
            }
        } else {
            Diligent::MapHelper<MeshConstants> mapped(m_pImmediateContext, cb,
                                                       Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD);
            mapped->MVP = mvp;
        }

        if (useSkinnedPSO && skinPalette) {
            Diligent::MapHelper<SkinningConstants> skinMap(m_pImmediateContext, m_pSkinCB,
                                                            Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD);
            skinMap->skinningEnabled = 1;
            uint32_t count = std::min(static_cast<uint32_t>(skinPalette->size()), MAX_SKIN_BONES);
            for (uint32_t i = 0; i < count; i++)
                std::memcpy(skinMap->bonePalette[i].Data(), (*skinPalette)[i].m, sizeof(float) * 16);
            static const Diligent::float4x4 kIdentity = Diligent::float4x4::Identity();
            for (uint32_t i = count; i < MAX_SKIN_BONES; i++)
                skinMap->bonePalette[i] = kIdentity;
        } else {
            Diligent::MapHelper<SkinningConstants> skinMap(m_pImmediateContext, m_pSkinCB,
                                                            Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD);
            skinMap->skinningEnabled = 0;
        }

        if (pso != m_lastPSO) {
            m_pImmediateContext->SetPipelineState(pso);
            m_lastPSO = pso;
        }
        m_pImmediateContext->CommitShaderResources(srb,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

        Diligent::IBuffer* pBuffs[2] = {mesh.vertexBuffer(), nullptr};
        Diligent::Uint64 offsets[2] = {0, 0};
        uint32_t vertexBufferCount = 1;
        if (psoInfo && psoInfo->desc.vertexLayout == "mesh_ext") {
            pBuffs[1] = mesh.extVertexBuffer();
            if (!pBuffs[1]) pBuffs[1] = m_pDefaultExtVertexBuffer.RawPtr();
            if (pBuffs[1]) vertexBufferCount = 2;
        }
        m_pImmediateContext->SetVertexBuffers(0, vertexBufferCount, pBuffs, offsets,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
            Diligent::SET_VERTEX_BUFFERS_FLAG_RESET);

        m_pImmediateContext->SetIndexBuffer(mesh.indexBuffer(), 0,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

        Diligent::DrawIndexedAttribs drawAttrs;
        drawAttrs.IndexType  = Diligent::VT_UINT16;
        drawAttrs.NumIndices = numIndices ? *numIndices : mesh.indexCount();
        drawAttrs.FirstIndexLocation = baseIndex ? *baseIndex : 0;
        m_pImmediateContext->DrawIndexed(drawAttrs);
    }

    void DiligentRenderer::drawMesh(Mesh& mesh, const Diligent::float4x4& mvp,
                                    const Diligent::float4x4& world, uint64_t templateHash,
                                    const std::vector<std::pair<std::string, std::string>>& textures,
                                    float intensity,
                                    float alphaRef,
                                    const std::vector<SkinBoneMatrix>* skinPalette,
                                    const uint32_t* baseIndex,
                                    const uint32_t* numIndices) const {
        MaterialDrawData material;
        material.legacyTemplateHash = templateHash;
        material.textures = &textures;
        material.intensity = intensity;
        material.alphaRef = alphaRef;
        drawMesh(mesh, mvp, world, material, skinPalette, baseIndex, numIndices);
    }
    void DiligentRenderer::present() {
        m_pSwapChain->Present();
    }

    std::string DiligentRenderer::textureKeyForLookup(const std::string& keyOrPath) const {
        if (m_TextureManager.get(keyOrPath)) return keyOrPath;
        if (const auto it = m_textureAliases.find(keyOrPath); it != m_textureAliases.end()) {
            if (m_TextureManager.get(it->second)) return it->second;
        }
        auto resolved = core::package::resolveActiveResource(keyOrPath, "texture", {});
        if (resolved.found()) {
            const std::string key = resolved.identity.cacheKey();
            if (m_TextureManager.get(key)) return key;
        }
        return keyOrPath;
    }

    Diligent::ITextureView* DiligentRenderer::lookupTextureView(const std::string& key) const {
        if (const auto* view = m_TextureManager.get(key))
            return const_cast<Diligent::ITextureView*>(view);
        if (const auto it = m_textureAliases.find(key); it != m_textureAliases.end()) {
            if (const auto* view = m_TextureManager.get(it->second))
                return const_cast<Diligent::ITextureView*>(view);
        }
        return nullptr;
    }

    core::package::ResourceIdentity DiligentRenderer::ensureTextureInternal(
            const std::string& path,
            const core::package::ResourceResolveContext& context,
            const core::package::ResourceIdentity* expected,
            bool aliasLegacyPath) {
        using namespace core::package;
        if (path.empty()) return {};

        const bool explicitUri = hasMountScheme(path);
        ResourceIdentity identity = (expected && expected->valid()) ? *expected : ResourceIdentity{};
        ResolvedResource mountResolution;
        if (!identity.valid()) {
            mountResolution = resolveActiveResource(path, "texture", context);
            if (mountResolution.found()) identity = mountResolution.identity;
        } else if (!mountResolution.found()) {
            // Resolve again by canonical URI to recover the owning source for raw reads.
            mountResolution = resolveActiveResource(identity.canonicalUri(), "texture", {});
            if (!mountResolution.found()) {
                mountResolution = resolveActiveResourceByHash(
                    identity.pathHash, identity.extHash,
                    ResourceResolveContext::from(identity));
                if (mountResolution.found() &&
                    (mountResolution.identity.mountId != identity.mountId ||
                     mountResolution.identity.generation != identity.generation))
                    mountResolution = {};
            }
        }

        auto invalidateIfStaleProvider = [&](const std::string& key) -> bool {
            if (!m_TextureManager.get(key)) return false;
            const auto providerIt = m_providerTextureGenerations.find(key);
            if (providerIt == m_providerTextureGenerations.end()) {
                ++m_textureCacheHitCount;
                return true;
            }
            if (providerIt->second == render::textureAssetProviderGeneration()) {
                ++m_textureCacheHitCount;
                return true;
            }
            // Provider/source epoch changed (unmount, remount or replaced resource):
            // drop the stale GPU view and let the provider path decide whether to upload
            // a fresh texture (or leave the path unresolved after unmount).
            m_TextureManager.remove(key);
            m_providerTextureGenerations.erase(providerIt);
            m_attemptedTextures.erase(key);
            return false;
        };

        std::string cacheKey = identity.valid() ? identity.cacheKey() : path;
        if (identity.valid() && invalidateIfStaleProvider(cacheKey)) {
            if (aliasLegacyPath && cacheKey != path) m_textureAliases[path] = cacheKey;
            return identity;
        }
        if (!identity.valid() && invalidateIfStaleProvider(path)) {
            return {};
        }

        auto commitAlias = [&](const std::string& key) {
            if (aliasLegacyPath && key != path) m_textureAliases[path] = key;
        };

        // Resource-module CPU texture provider seam (for example C# mount built textures).
        // Provider textures are validated and uploaded through the same Diligent path below.
        if (auto provided = render::resolveTextureAssetWithSource(path, "texture", context)) {
            if (provided->source.valid()) {
                identity = provided->source;
                cacheKey = identity.cacheKey();
                if (invalidateIfStaleProvider(cacheKey)) {
                    commitAlias(cacheKey);
                    return identity;
                }
            }
            if (!m_pDevice || provided->asset.width == 0 || provided->asset.height == 0 ||
                provided->asset.pixels.empty()) {
                std::printf("[render] loadTexture: '%s' invalid provided texture\n", path.c_str());
                return identity;
            }
            if (m_attemptedTextures.contains(cacheKey)) return identity;
            Diligent::TEXTURE_FORMAT fmt = Diligent::TEX_FORMAT_RGBA8_UNORM;
            uint32_t bytesPerPixel = 0;
            uint32_t rowPitch = 0;
            std::vector<uint8_t> converted;
            const uint8_t* pixels = provided->asset.pixels.data();
            if (provided->asset.format == "rgba8") {
                fmt = Diligent::TEX_FORMAT_RGBA8_UNORM;
                bytesPerPixel = 4;
            } else if (provided->asset.format == "bgra8") {
                fmt = Diligent::TEX_FORMAT_BGRA8_UNORM;
                bytesPerPixel = 4;
            } else if (provided->asset.format == "r8") {
                fmt = Diligent::TEX_FORMAT_R8_UNORM;
                bytesPerPixel = 1;
            } else if (provided->asset.format == "rgba32f") {
                fmt = Diligent::TEX_FORMAT_RGBA32_FLOAT;
                bytesPerPixel = 16;
            } else if (provided->asset.format == "rgb8") {
                // Diligent/D3D11 has no 24-bit RGB format; expand to RGBA8.
                fmt = Diligent::TEX_FORMAT_RGBA8_UNORM;
                const uint64_t expectedBytes = static_cast<uint64_t>(provided->asset.width) *
                                               provided->asset.height * 3u;
                if (provided->asset.pixels.size() != expectedBytes) {
                    std::printf("[render] loadTexture: '%s' rgb8 size mismatch\n", path.c_str());
                    return identity;
                }
                converted.resize(static_cast<size_t>(provided->asset.width) *
                                 provided->asset.height * 4u);
                for (size_t i = 0, j = 0; i < static_cast<size_t>(expectedBytes); i += 3, j += 4) {
                    converted[j + 0] = provided->asset.pixels[i + 0];
                    converted[j + 1] = provided->asset.pixels[i + 1];
                    converted[j + 2] = provided->asset.pixels[i + 2];
                    converted[j + 3] = 255u;
                }
                pixels = converted.data();
                bytesPerPixel = 4;
            } else {
                std::printf("[render] loadTexture: '%s' unsupported provided format '%s'\n",
                            path.c_str(), provided->asset.format.c_str());
                return identity;
            }
            const uint64_t expectedBytes = static_cast<uint64_t>(provided->asset.width) *
                                           provided->asset.height * bytesPerPixel;
            if (provided->asset.format != "rgb8" &&
                provided->asset.pixels.size() != expectedBytes) {
                std::printf("[render] loadTexture: '%s' provided size mismatch\n", path.c_str());
                return identity;
            }
            rowPitch = provided->asset.width * bytesPerPixel;

            Diligent::TextureDesc texDesc;
            texDesc.Type = Diligent::RESOURCE_DIM_TEX_2D;
            texDesc.Format = fmt;
            texDesc.Width = provided->asset.width;
            texDesc.Height = provided->asset.height;
            texDesc.MipLevels = 1;
            texDesc.BindFlags = Diligent::BIND_SHADER_RESOURCE;
            texDesc.Usage = Diligent::USAGE_IMMUTABLE;

            Diligent::TextureSubResData subRes;
            subRes.pData = pixels;
            subRes.Stride = rowPitch;
            Diligent::TextureData texData;
            texData.NumSubresources = 1;
            texData.pSubResources = &subRes;

            Diligent::RefCntAutoPtr<Diligent::ITexture> pTexture;
            m_pDevice->CreateTexture(texDesc, &texData, &pTexture);
            if (!pTexture) {
                std::printf("[render] loadTexture: '%s' provided upload failed\n", path.c_str());
                return identity;
            }
            auto* srv = pTexture->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
            if (!srv) return identity;
            m_attemptedTextures.insert(cacheKey);
            m_providerTextureGenerations[cacheKey] = provided->asset.generation;
            m_TextureManager.add(cacheKey, Diligent::RefCntAutoPtr<Diligent::ITextureView>(srv));
            ++m_textureUploadCount;
            commitAlias(cacheKey);
            return identity;
        }

        // An explicit URI never falls back to a legacy path-hash lookup. Missing, disabled
        // or invalid explicit mounts are controlled misses.
        if (!identity.valid() && explicitUri) return {};

        auto* pm = core::manager::PackageManager::instance();
        // Decode at most once. Failed/unsupported decodes never reach m_TextureManager, so
        // without this they'd re-decode on every material apply (the menu char re-decoded
        // _nm normals hundreds of times). Tested BEFORE read(), because the crate source no
        // longer keeps inflated blobs alive on its own — a redundant read is now a redundant
        // zlib pass over a whole texture, not a cache hit. Marked only once the bytes are
        // actually there, so a call that lands before the package is loaded still retries.
        if (m_attemptedTextures.contains(cacheKey)) return identity;

        std::optional<AssetData> bytes;
        if (identity.valid()) {
            if (mountResolution.found() && mountResolution.source) {
                bytes = mountResolution.source->read(identity.pathHash, identity.extHash);
                if (!bytes) {
                    // The source claimed the resource but could not produce bytes. This may
                    // be a decode/IO error or a provider-only entry; do not substitute a
                    // different mount.
                    return identity;
                }
            } else if (pm) {
                bytes = pm->read(identity.pathHash, identity.extHash);
            }
        } else if (pm) {
            const uint64_t pathHash = core::math::Hash64::hashString(path, 0);
            const uint64_t extHash = core::math::Hash64::hashString("texture", 0);
            bytes = pm->read(pathHash, extHash);
        }
        if (!bytes || bytes->empty()) return identity; // still streaming; allow a later retry
        m_attemptedTextures.insert(cacheKey);

        auto dds = render::parseDDS(*bytes);
        if (!dds) {
            std::printf("[render] loadTexture: '%s' DDS parse failed\n", path.c_str());
            return identity;
        }
        auto& pf = dds->pixelFormat;

        Diligent::TEXTURE_FORMAT fmt;
        uint32_t rowPitch = 0;

        if (pf.fourCC == 0x31545844) {
            fmt = Diligent::TEX_FORMAT_BC1_UNORM;
            rowPitch = (dds->width / 4) * 8;
        } else if (pf.fourCC == 0x35545844) {
            fmt = Diligent::TEX_FORMAT_BC3_UNORM;
            rowPitch = (dds->width / 4) * 16;
        } else if (pf.fourCC == 0 && pf.rgbBitCount == 32 && pf.aBitMask == 0xFF000000) {
            fmt = Diligent::TEX_FORMAT_BGRA8_UNORM;
            rowPitch = dds->width * 4;
        } else if (pf.fourCC == 0 && pf.rgbBitCount == 16 &&
                   pf.rBitMask == 0x00FF && pf.aBitMask == 0xFF00) {
            // 2-channel 8.8 (D3DFMT_A8L8): _nm normal maps store X,Y; byte0->R, byte1->G.
            // Z is reconstructed in the shader. Maps directly to RG8.
            fmt = Diligent::TEX_FORMAT_RG8_UNORM;
            rowPitch = dds->width * 2;
        } else {
            std::printf("[render] loadTexture: '%s' unsupported format "
                        "fourCC=%08x bpp=%u flags=%08x R=%08x G=%08x B=%08x A=%08x\n",
                        path.c_str(), pf.fourCC, pf.rgbBitCount, pf.flags,
                        pf.rBitMask, pf.gBitMask, pf.bBitMask, pf.aBitMask);
            return identity;
        }

        Diligent::TextureDesc TexDesc;
        TexDesc.Type = Diligent::RESOURCE_DIM_TEX_2D;
        TexDesc.Format = fmt;
        TexDesc.Width = dds->width;
        TexDesc.Height = dds->height;

        if (fmt == Diligent::TEX_FORMAT_BC1_UNORM || fmt == Diligent::TEX_FORMAT_BC3_UNORM) {
            if (TexDesc.Width < 4)  TexDesc.Width = 4;
            if (TexDesc.Height < 4) TexDesc.Height = 4;
        }
        TexDesc.MipLevels = 1;
        TexDesc.BindFlags = Diligent::BIND_SHADER_RESOURCE;
        TexDesc.Usage = Diligent::USAGE_IMMUTABLE;

        Diligent::TextureSubResData subRes;
        subRes.pData = dds->data;
        subRes.Stride = rowPitch;

        Diligent::TextureData texData;
        texData.NumSubresources = 1;
        texData.pSubResources = &subRes;

        Diligent::RefCntAutoPtr<Diligent::ITexture> pTexture;
        m_pDevice->CreateTexture(TexDesc, &texData, &pTexture);

        auto* srv = pTexture->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
        m_TextureManager.add(cacheKey, Diligent::RefCntAutoPtr<Diligent::ITextureView>(srv));
        ++m_textureUploadCount;
        commitAlias(cacheKey);
        if (renderDiagnosticsEnabled() && srv) {
            std::printf("[render] loadTexture: uploaded '%s' %ux%u from archive (%zu bytes)\n",
                        path.c_str(), dds->width, dds->height, bytes->size());
            std::fflush(stdout);
        }
        return identity;
    }

    void DiligentRenderer::loadTexture(const std::string& path) {
        (void)ensureTextureInternal(path, {}, nullptr, true);
    }

    void DiligentRenderer::loadTexture(const std::string& path,
                                       const core::package::ResourceResolveContext& context) {
        (void)ensureTextureInternal(path, context, nullptr, false);
    }

    void DiligentRenderer::loadTextureResolved(
            const std::string& path, const core::package::ResourceIdentity& identity) {
        (void)ensureTextureInternal(path, core::package::ResourceResolveContext::from(identity),
                                    &identity, false);
    }

    core::package::ResourceIdentity DiligentRenderer::ensureTexture(
            const std::string& path,
            const core::package::ResourceResolveContext& context) {
        return ensureTextureInternal(path, context, nullptr, false);
    }

    void DiligentRenderer::updateDynamicTexture(const std::string &name, int w, int h, const uint8_t *bgra) {
        if (w <= 0 || h <= 0 || !bgra) return;

        auto it = m_dynamicTextures.find(name);
        if (it != m_dynamicTextures.end()) {
            const auto &d = it->second->GetDesc();
            if (static_cast<int>(d.Width) != w || static_cast<int>(d.Height) != h) {
                // Size changed (unexpected for a single video) — drop and recreate.
                m_dynamicTextures.erase(it);
                it = m_dynamicTextures.end();
            }
        }

        if (it == m_dynamicTextures.end()) {
            Diligent::TextureDesc desc;
            desc.Name = "dynamic_video";
            desc.Type = Diligent::RESOURCE_DIM_TEX_2D;
            desc.Width = static_cast<uint32_t>(w);
            desc.Height = static_cast<uint32_t>(h);
            desc.MipLevels = 1;
            desc.Format = Diligent::TEX_FORMAT_BGRA8_UNORM;
            desc.Usage = Diligent::USAGE_DEFAULT;
            desc.BindFlags = Diligent::BIND_SHADER_RESOURCE;

            Diligent::RefCntAutoPtr<Diligent::ITexture> tex;
            m_pDevice->CreateTexture(desc, nullptr, &tex);
            if (!tex) return;

            auto *srv = tex->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
            m_TextureManager.add(name, Diligent::RefCntAutoPtr<Diligent::ITextureView>(srv));
            it = m_dynamicTextures.emplace(name, tex).first;
        }

        Diligent::Box box;
        box.MaxX = static_cast<uint32_t>(w);
        box.MaxY = static_cast<uint32_t>(h);
        Diligent::TextureSubResData sub;
        sub.pData = bgra;
        sub.Stride = static_cast<uint32_t>(w) * 4;
        m_pImmediateContext->UpdateTexture(it->second, 0, 0, box, sub,
                                           Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
                                           Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);
    }

    void DiligentRenderer::drawBitmap(float x, float y, float w, float h, const std::string &texture,
                                      const core::Color &color, render::Rect rect, bool wrap, float rotation,
                                      const std::string& renderTemplate, BlendMode blend) {
        const std::string textureKey = textureKeyForLookup(texture);
        auto texView = lookupTextureView(textureKey);
        auto texSz = m_TextureManager.getSize(textureKey);
        float tw = texSz.x;
        float th = texSz.y;

        if (!texView) {
            static int logBudget = 5;
            if (logBudget > 0) {
                std::printf("[render] drawBitmap: '%s' — no texture, skipping\n", texture.c_str());
                --logBudget;
            }
            return;
        }

        {
            Diligent::MapHelper<GuiConstants> cb(m_pImmediateContext, m_pBuffer, Diligent::MAP_WRITE,
                                              Diligent::MAP_FLAG_DISCARD);
            computeCorners(x, y, w, h, rotation, cb->pos01, cb->pos23);

            // A non-zero rect means an explicit sub-rect was set. Negative w/h are a
            // mirror request (set_texture_rect(64,0,-64,64) flips horizontally): the
            // formula below then yields uvRect.x > uvRect.z, which the quad samples
            // mirrored. The detection meter draws one half-ring texture twice — normal
            // (left) and h-mirrored (right) — to form the full ring, so dropping the
            // sign here would collapse it to just the left half.
            if (rect.w != 0 && rect.h != 0) {
                cb->uvRect = {
                    rect.x / tw, rect.y / th,
                    (rect.x + rect.w) / tw, (rect.y + rect.h) / th
                };
            } else {
                cb->uvRect = {0, 0, 1, 1};
            }

            cb->color = {color.r, color.g, color.b, color.a};
            cb->transform = currentGuiTransform();
            const auto &sc = m_pSwapChain->GetDesc();
            cb->viewport = {static_cast<float>(sc.Width), static_cast<float>(sc.Height)};
        }

        // Pick a specialized procedural-quad pipeline for the known radial variant.
        // Anything else uses the standard bitmap shader.
        std::string pipeName = guiPipeline(wrap ? "bitmap_wrap" : "bitmap");
        // blend_mode picks a PSO with the matching blend state (the bitmap shader is shared).
        if (blend == BlendMode::Add) pipeName += "_add";
        else if (blend == BlendMode::Mul) pipeName += "_mul";
        if (renderTemplate == "VertexColorTexturedRadial")
            pipeName = "bitmap_radial";
        auto* bp = m_shaderManager->builtinPSO(pipeName);
        if (!bp || !bp->pso)   // blend/template pipeline not built — fall back to plain bitmap
            bp = m_shaderManager->builtinPSO(guiPipeline(wrap ? "bitmap_wrap" : "bitmap"));
        if (!bp || !bp->pso) return;
        m_pImmediateContext->SetPipelineState(bp->pso);
        bp->srb->GetVariableByName(Diligent::SHADER_TYPE_PIXEL, "g_Texture")->Set(texView);
        m_pImmediateContext->CommitShaderResources(bp->srb, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

        Diligent::DrawAttribs drawAttrs;
        drawAttrs.NumVertices = 4;
        m_pImmediateContext->Draw(drawAttrs);
    }

    core::math::Vector3 DiligentRenderer::textureSize(const std::string &path) {
        return m_TextureManager.getSize(textureKeyForLookup(path));
    }

    void DiligentRenderer::captureScene() {
    }

    void DiligentRenderer::drawBlur(float x, float y, float w, float h, const core::Color &color, const std::string& maskTexture) {
        const auto& sc = m_pSwapChain->GetDesc();

        if (!m_pBlurSrcTex) {
            Diligent::TextureDesc texDesc;
            texDesc.Name = "Blur source";
            texDesc.Type = Diligent::RESOURCE_DIM_TEX_2D;
            texDesc.Width = sc.Width;
            texDesc.Height = sc.Height;
            texDesc.Format = sc.ColorBufferFormat;
            texDesc.BindFlags = Diligent::BIND_SHADER_RESOURCE;
            texDesc.Usage = Diligent::USAGE_DEFAULT;
            m_pDevice->CreateTexture(texDesc, nullptr, &m_pBlurSrcTex);
        }

        auto* pBackBuffer = m_pSwapChain->GetCurrentBackBufferRTV()->GetTexture();
        Diligent::CopyTextureAttribs copyAttribs;
        copyAttribs.pSrcTexture = pBackBuffer;
        copyAttribs.pDstTexture = m_pBlurSrcTex;
        copyAttribs.SrcTextureTransitionMode = Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
        copyAttribs.DstTextureTransitionMode = Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION;
        m_pImmediateContext->CopyTexture(copyAttribs);

        Diligent::ITextureView *pRTV = m_pSwapChain->GetCurrentBackBufferRTV();
        Diligent::ITextureView *pDSV = m_pSwapChain->GetDepthBufferDSV();
        m_pImmediateContext->SetRenderTargets(1, &pRTV, pDSV, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

        {
            Diligent::MapHelper<GuiConstants> cb(m_pImmediateContext, m_pBuffer, Diligent::MAP_WRITE,
                                              Diligent::MAP_FLAG_DISCARD);
            computeCorners(x, y, w, h, 0.f, cb->pos01, cb->pos23);
            cb->uvRect = {x / sc.Width, y / sc.Height, (x + w) / sc.Width, (y + h) / sc.Height};
            cb->color = {color.r, color.g, color.b, color.a};
            cb->viewport = {static_cast<float>(sc.Width), static_cast<float>(sc.Height)};
        }

        auto* srv = m_pBlurSrcTex->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
        auto* blurBP = m_shaderManager->builtinPSO("blur");
        if (!blurBP || !blurBP->pso) return;
        m_pImmediateContext->SetPipelineState(blurBP->pso);
        blurBP->srb->GetVariableByName(Diligent::SHADER_TYPE_PIXEL, "g_Texture")->Set(srv);

        auto* maskView = maskTexture.empty() ? nullptr : lookupTextureView(maskTexture);
        if (maskView) {
            blurBP->srb->GetVariableByName(Diligent::SHADER_TYPE_PIXEL, "diffuse_texture")->Set(maskView);
        } else {
            blurBP->srb->GetVariableByName(Diligent::SHADER_TYPE_PIXEL, "diffuse_texture")->Set(srv);
        }

        m_pImmediateContext->CommitShaderResources(blurBP->srb, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

        Diligent::DrawAttribs drawAttrs;
        drawAttrs.NumVertices = 4;
        m_pImmediateContext->Draw(drawAttrs);
    }

    void DiligentRenderer::pushScissor(float x, float y, float w, float h) {
        // Scissor is a screen-space rect; while a world transform is active (a linked
        // workspace) the widget coords aren't screen pixels, so skip clipping. Both
        // push and pop are guarded the same way, so the stack stays balanced.
        if (!m_transformStack.empty()) return;

        ScissorRect sr{x, y, w, h};

        if (!m_scissorStack.empty()) {
            auto& parent = m_scissorStack.top();
            float nx = std::max(sr.x, parent.x);
            float ny = std::max(sr.y, parent.y);
            float nx2 = std::min(sr.x + sr.w, parent.x + parent.w);
            float ny2 = std::min(sr.y + sr.h, parent.y + parent.h);
            sr = {nx, ny, std::max(0.f, nx2 - nx), std::max(0.f, ny2 - ny)};
        }

        m_scissorStack.push(sr);

        Diligent::Rect r;
        r.left = static_cast<int32_t>(sr.x);
        r.top = static_cast<int32_t>(sr.y);
        r.right = static_cast<int32_t>(sr.x + sr.w);
        r.bottom = static_cast<int32_t>(sr.y + sr.h);
        m_pImmediateContext->SetScissorRects(1, &r, 0, 0);
    }

    void DiligentRenderer::popScissor() {
        if (!m_transformStack.empty()) return; // matches the guard in pushScissor

        if (!m_scissorStack.empty())
            m_scissorStack.pop();

        if (!m_scissorStack.empty()) {
            auto& sr = m_scissorStack.top();
            Diligent::Rect r;
            r.left = static_cast<int32_t>(sr.x);
            r.top = static_cast<int32_t>(sr.y);
            r.right = static_cast<int32_t>(sr.x + sr.w);
            r.bottom = static_cast<int32_t>(sr.y + sr.h);
            m_pImmediateContext->SetScissorRects(1, &r, 0, 0);
        } else {
            const auto& sc = m_pSwapChain->GetDesc();
            Diligent::Rect r;
            r.left = 0;
            r.top = 0;
            r.right = static_cast<int32_t>(sc.Width);
            r.bottom = static_cast<int32_t>(sc.Height);
            m_pImmediateContext->SetScissorRects(1, &r, 0, 0);
        }
    }

    Mesh DiligentRenderer::createMesh(const model::GeometryData& geometry, const model::TopologyData& topology) const {
        return Mesh(m_pDevice, geometry, topology);
    }

    Diligent::float4x4 DiligentRenderer::GetAdjustedProjectionMatrix(float FOV, float NearPlane, float FarPlane) const {
        const auto& SCDesc = m_pSwapChain->GetDesc();

        float AspectRatio = static_cast<float>(SCDesc.Width) / static_cast<float>(SCDesc.Height);
        float XScale, YScale;
        if (SCDesc.PreTransform == Diligent::SURFACE_TRANSFORM_ROTATE_90 ||
            SCDesc.PreTransform == Diligent::SURFACE_TRANSFORM_ROTATE_270 ||
            SCDesc.PreTransform == Diligent::SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_90 ||
            SCDesc.PreTransform == Diligent::SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_270)
        {
            // When the screen is rotated, vertical FOV becomes horizontal FOV
            XScale = 1.f / std::tan(FOV / 2.f);
            // Aspect ratio is inversed
            YScale = XScale * AspectRatio;
        }
        else
        {
            YScale = 1.f / std::tan(FOV / 2.f);
            XScale = YScale / AspectRatio;
        }

        Diligent::float4x4 Proj;
        Proj._11 = XScale;
        Proj._22 = YScale;
        Proj.SetNearFarClipPlanes(NearPlane, FarPlane, m_pDevice->GetDeviceInfo().NDC.MinZ == -1);
        return Proj;
    }

    Diligent::float4x4 DiligentRenderer::GetSurfacePretransformMatrix(const Diligent::float3& f3CameraViewAxis) const
    {
        const auto& SCDesc = m_pSwapChain->GetDesc();
        switch (SCDesc.PreTransform)
        {
            case Diligent::SURFACE_TRANSFORM_ROTATE_90:
                // The image content is rotated 90 degrees clockwise.
                return Diligent::float4x4::RotationArbitrary(f3CameraViewAxis, -Diligent::PI_F / 2.f);

            case Diligent::SURFACE_TRANSFORM_ROTATE_180:
                // The image content is rotated 180 degrees clockwise.
                return Diligent::float4x4::RotationArbitrary(f3CameraViewAxis, -Diligent::PI_F);

            case Diligent::SURFACE_TRANSFORM_ROTATE_270:
                // The image content is rotated 270 degrees clockwise.
                return Diligent::float4x4::RotationArbitrary(f3CameraViewAxis, -Diligent::PI_F * 3.f / 2.f);

            case Diligent::SURFACE_TRANSFORM_OPTIMAL:
                UNEXPECTED("SURFACE_TRANSFORM_OPTIMAL is only valid as parameter during swap chain initialization.");
                return Diligent::float4x4::Identity();

            case Diligent::SURFACE_TRANSFORM_HORIZONTAL_MIRROR:
            case Diligent::SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_90:
            case Diligent::SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_180:
            case Diligent::SURFACE_TRANSFORM_HORIZONTAL_MIRROR_ROTATE_270:
                UNEXPECTED("Mirror transforms are not supported");
                return Diligent::float4x4::Identity();

            default:
                return Diligent::float4x4::Identity();
        }
    }
}
