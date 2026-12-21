#ifndef PETROLENGINE_DILIGENTRENDERER_HPP
#define PETROLENGINE_DILIGENTRENDERER_HPP

#include <filesystem>
#include <memory>
#include <span>
#include <stack>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "BasicMath.hpp"
#include "IRenderer.hpp"
#include "MaterialDrawData.hpp"
#include "Mesh.hpp"
#include "Skeleton.hpp"
#include "PipelineState.h"
#include "RefCntAutoPtr.hpp"
#include "RenderDevice.h"
#include "Manager/TextureManager.hpp"
#include "Shader/ShaderDesc.hpp"
#include "core/Package/ResourceIdentity.hpp"
#include "SDL3/SDL_video.h"

namespace render::shader { class ShaderManager; }

namespace render {

    struct CachedPSO {
        Diligent::RefCntAutoPtr<Diligent::IPipelineState> pso;
        Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> srb;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> cb;
        bool blended = false; // material uses alpha blending -> order-dependent (draw after opaque)
        bool legacy = true;
        bool builtinFlat = false;
        bool hasMaterialParams = false;
        uint32_t materialParamBufferSize = 0;
        shader::MaterialShaderDesc desc;
    };

    class DiligentRenderer final : public IRenderer {
        Diligent::RefCntAutoPtr<Diligent::IRenderDevice> m_pDevice;
        Diligent::RefCntAutoPtr<Diligent::IDeviceContext> m_pImmediateContext;
        Diligent::RefCntAutoPtr<Diligent::ISwapChain> m_pSwapChain;

        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_pBuffer;
        Diligent::RefCntAutoPtr<Diligent::ITexture> m_pBlurSrcTex;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_pMeshCB;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_pDefaultExtVertexBuffer;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_pSkinCB;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_pTextVB;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_pTextCB;
        manager::TextureManager m_TextureManager;
        // Paths loadTexture has already tried (success or fail). Makes loadTexture idempotent.
        std::unordered_set<std::string> m_attemptedTextures;
        // Provider metadata generation used for each provider-backed GPU texture; a change
        // invalidates the cached view so remounted/replaced resources upload new pixels.
        std::unordered_map<std::string, uint64_t> m_providerTextureGenerations;
        std::unordered_map<std::string, Diligent::RefCntAutoPtr<Diligent::ITexture>> m_dynamicTextures;

        std::unique_ptr<shader::ShaderManager> m_shaderManager;
        std::unordered_map<std::string, CachedPSO> m_materialPSOCache;
        std::unordered_map<std::string, CachedPSO> m_skinnedMaterialPSOCache;
        // Per material-instance (PSO variant + texture set + params) SRB.
        struct MaterialInstance {
            Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> srb;
            Diligent::IBuffer* cb = nullptr;
            Diligent::RefCntAutoPtr<Diligent::IBuffer> paramsCb;
            bool complete = false;
        };
        std::unordered_map<std::string, MaterialInstance> m_materialInstanceCache;
        mutable Diligent::IPipelineState* m_lastPSO = nullptr;
        bool bindMaterialInstance(Diligent::IShaderResourceBinding* srb,
                                  Diligent::IBuffer* frameCb,
                                  Diligent::IBuffer* paramsCb,
                                  const CachedPSO& cached,
                                  const MaterialDrawData& material);
        Diligent::RefCntAutoPtr<Diligent::ISampler> m_pMaterialSampler;
        Diligent::RefCntAutoPtr<Diligent::ITextureView> m_pWhiteTexView;
        Diligent::RefCntAutoPtr<Diligent::ITextureView> m_pBlackTexView;
        Diligent::RefCntAutoPtr<Diligent::ITextureView> m_pFlatNormalTexView;
        Diligent::RefCntAutoPtr<Diligent::ITextureView> m_pTransparentTexView;
        std::unordered_map<std::string, Diligent::RefCntAutoPtr<Diligent::ISampler>> m_samplerCache;

        struct ScissorRect { float x, y, w, h; };
        std::stack<ScissorRect> m_scissorStack;

        std::stack<Diligent::float4x4> m_transformStack;
        bool m_worldSpaceGui = false;
        mutable std::unordered_map<std::string, std::string> m_depthPipelineNames;
        // Keep newly added members after all pre-existing fields so inline accessors compiled
        // against older headers (device(), shaderManager(), swapChainDesc()) keep their offsets.
        // Legacy path alias -> resolved cache key (keeps path-based GUI/Lua callers working
        // while material draws key by actual resource identity).
        std::unordered_map<std::string, std::string> m_textureAliases;
        // Diagnostics counters for cache/upload verification.
        uint64_t m_textureUploadCount = 0;
        uint64_t m_textureCacheHitCount = 0;
        [[nodiscard]] Diligent::float4x4 currentGuiTransform() const;

        float m_frameCameraPos[3] = {0.f, 0.f, 0.f};
        float m_frameTime = 0.f;

        CachedPSO* getOrCreateMaterialPSO(uint64_t templateHash, bool skinned = false);
        CachedPSO* getOrCreateMaterialPSO(const MaterialDrawData& material, bool skinned = false);
        static std::string materialPSOKey(const MaterialDrawData& material);
        static std::string materialInstanceKey(const std::string& psoKey,
                                               const MaterialDrawData& material,
                                               bool skinned);
        [[nodiscard]] const core::package::ResourceIdentity* textureIdentityForSlot(
            const MaterialDrawData& material, std::string_view slot) const;
        [[nodiscard]] std::string textureCacheKeyForSlot(const MaterialDrawData& material,
                                                         std::string_view slot,
                                                         const std::string& path) const;
        [[nodiscard]] Diligent::ITextureView* lookupTextureView(const std::string& key) const;
        [[nodiscard]] std::string textureKeyForLookup(const std::string& keyOrPath) const;
        [[nodiscard]] core::package::ResourceIdentity ensureTextureInternal(
            const std::string& path,
            const core::package::ResourceResolveContext& context,
            const core::package::ResourceIdentity* expected,
            bool aliasLegacyPath);
        Diligent::ITextureView* fallbackTextureView(shader::TextureFallback fallback) const;
        Diligent::ISampler* getOrCreateSampler(const std::string& presetName);
        void fillMaterialParams(Diligent::IBuffer* paramsCb,
                                uint32_t bufferSize,
                                const shader::MaterialShaderDesc& desc,
                                const MaterialDrawData& material);
        void bindBuiltinCB();

    public:
        explicit DiligentRenderer(SDL_Window *window);
        ~DiligentRenderer();

        void initShaderSystem(const std::filesystem::path& shaderDir,
                              const std::filesystem::path& cacheDir,
                              const std::vector<std::filesystem::path>& moduleShaderDirs = {});

        void clear(const core::Color &color) override;

        void fillRect(float x, float y, float w, float h, const core::Color &color, float rotation = 0.f) override;

        void drawText(float x, float y, std::string_view text, font::Font &font, const core::Color &color, float scale) override;
        void drawGlyphs(const GlyphDraw* items, size_t count, font::Font &font, float scale) override;

        // Stage-1 neutral material draw entry point.
        void drawMesh(Mesh& mesh, const Diligent::float4x4& mvp, const Diligent::float4x4& world,
                      const MaterialDrawData& material,
                      const std::vector<SkinBoneMatrix>* skinPalette = nullptr,
                      const uint32_t* baseIndex = nullptr,
                      const uint32_t* numIndices = nullptr) const;

        // Legacy overload preserved for compatibility.
        void drawMesh(Mesh& mesh, const Diligent::float4x4& mvp, const Diligent::float4x4& world,
                      uint64_t templateHash = 0,
                      const std::vector<std::pair<std::string, std::string>>& textures = {},
                      float intensity = 1.0f,
                      float alphaRef = 0.5f,
                      const std::vector<SkinBoneMatrix>* skinPalette = nullptr,
                      const uint32_t* baseIndex = nullptr,
                      const uint32_t* numIndices = nullptr) const;

        Mesh createMesh(const model::GeometryData &geometry, const model::TopologyData &topology) const;

        Diligent::float4x4 GetAdjustedProjectionMatrix(float FOV, float NearPlane, float FarPlane) const;

        Diligent::float4x4 GetSurfacePretransformMatrix(const Diligent::float3 &f3CameraViewAxis) const;

        void present() override;
        void resetDrawState() override { m_lastPSO = nullptr; }
        void setSceneFrameInfo(float cameraX, float cameraY, float cameraZ, float timeSeconds) {
            m_frameCameraPos[0] = cameraX;
            m_frameCameraPos[1] = cameraY;
            m_frameCameraPos[2] = cameraZ;
            m_frameTime = timeSeconds;
        }
        bool isMaterialBlended(uint64_t templateHash) override {
            if (templateHash == 0) return false;
            MaterialDrawData material;
            material.legacyTemplateHash = templateHash;
            return isMaterialBlended(material);
        }
        bool isMaterialBlended(const MaterialDrawData& material) override {
            if (!material.hasShader()) return false;
            auto* cached = getOrCreateMaterialPSO(material, false);
            return cached && cached->blended;
        }

        void loadTexture(const std::string& path) override;
        // Mount-aware texture load: explicit URIs select the mount, relative paths use
        // the parent resource context for first-try/fallback resolution.
        void loadTexture(const std::string& path,
                         const core::package::ResourceResolveContext& context);
        void loadTextureResolved(const std::string& path,
                                 const core::package::ResourceIdentity& identity);
        // Resolves, uploads when needed and returns the actual resource identity. Used by
        // Scene apply so material texture identities and GPU cache keys share one canonical
        // identity (direct and fallback requests resolve to the same key).
        [[nodiscard]] core::package::ResourceIdentity ensureTexture(
            const std::string& path,
            const core::package::ResourceResolveContext& context);
        [[nodiscard]] static std::string materialInstanceKeyFor(
            const MaterialDrawData& material, bool skinned = false);
        [[nodiscard]] uint64_t textureUploadCount() const { return m_textureUploadCount; }
        [[nodiscard]] uint64_t textureCacheHitCount() const { return m_textureCacheHitCount; }

        void drawBitmap(float x, float y, float w, float h, const std::string &texture,
            const core::Color &color, render::Rect rect, bool wrap = false, float rotation = 0.f, const std::string& renderTemplate = {}, BlendMode blend = BlendMode::Normal) override;

        core::math::Vector3 textureSize(const std::string &path) override;

        const Diligent::SwapChainDesc& swapChainDesc() const { return m_pSwapChain->GetDesc(); }
        [[nodiscard]] Diligent::IRenderDevice* device() const { return m_pDevice.RawPtr(); }
        [[nodiscard]] Diligent::IDeviceContext* context() const { return m_pImmediateContext.RawPtr(); }
        [[nodiscard]] Diligent::ISwapChain* swapChain() const { return m_pSwapChain.RawPtr(); }

        [[nodiscard]] shader::ShaderManager* shaderManager() const { return m_shaderManager.get(); }

        void captureScene() override;
        void pushScissor(float x, float y, float w, float h) override;
        void popScissor() override;
        void pushTransform(const float* m16) override;
        void popTransform() override;
        void setWorldSpaceGui(bool enabled) override { m_worldSpaceGui = enabled; }
        [[nodiscard]] const char* guiPipeline(const char* base) const;
        void drawBlur(float x, float y, float w, float h, const core::Color& color, const std::string& maskTexture = {}) override;
        void updateDynamicTexture(const std::string& name, int w, int h, const uint8_t* bgra) override;
    };
}

#endif
