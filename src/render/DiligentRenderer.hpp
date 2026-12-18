#ifndef PETROLENGINE_DILIGENTRENDERER_HPP
#define PETROLENGINE_DILIGENTRENDERER_HPP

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
#include "Mesh.hpp"
#include "Skeleton.hpp"
#include "PipelineState.h"
#include "RefCntAutoPtr.hpp"
#include "RenderDevice.h"
#include "Manager/TextureManager.hpp"
#include "SDL3/SDL_video.h"

namespace std::filesystem {
    class path;
}

namespace render::shader { class ShaderManager; }

namespace render {

    struct CachedPSO {
        Diligent::RefCntAutoPtr<Diligent::IPipelineState> pso;
        Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> srb;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> cb;
        bool blended = false; // material uses alpha blending → order-dependent (draw after opaque)
    };

    class DiligentRenderer final : public IRenderer {
        Diligent::RefCntAutoPtr<Diligent::IRenderDevice> m_pDevice;
        Diligent::RefCntAutoPtr<Diligent::IDeviceContext> m_pImmediateContext;
        Diligent::RefCntAutoPtr<Diligent::ISwapChain> m_pSwapChain;

        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_pBuffer;
        Diligent::RefCntAutoPtr<Diligent::ITexture> m_pBlurSrcTex;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_pMeshCB;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_pSkinCB;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_pTextVB;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_pTextCB;
        manager::TextureManager m_TextureManager;
        // Paths loadTexture has already tried (success or fail). Failed/unsupported
        // textures never reach m_TextureManager, so without this they'd be re-read and
        // re-decoded on every material apply (the menu char re-decoded _nm normals
        // hundreds of times). Makes loadTexture idempotent (load-once).
        std::unordered_set<std::string> m_attemptedTextures;
        // Provider metadata generation used for each provider-backed GPU texture; a change
        // invalidates the cached view so remounted/replaced resources upload new pixels.
        std::unordered_map<std::string, uint64_t> m_providerTextureGenerations;
        // Dynamic textures (e.g. video frames) owned by name. Their views are also
        // registered in m_TextureManager so drawBitmap finds them like any texture;
        // we keep the ITexture here so updateDynamicTexture can UpdateTexture in place.
        std::unordered_map<std::string, Diligent::RefCntAutoPtr<Diligent::ITexture>> m_dynamicTextures;

        std::unique_ptr<shader::ShaderManager> m_shaderManager;
        std::unordered_map<uint64_t, CachedPSO> m_materialPSOCache;
        std::unordered_map<uint64_t, CachedPSO> m_skinnedMaterialPSOCache;
        // Per material-instance (template + its specific texture set) shader-resource binding.
        // A material's textures don't change, so we resolve & bind them ONCE here instead of
        // re-resolving (string ops + texture lookups + var->Set for every SRB variable) on every
        // draw — that per-draw rebind was the dominant render cost. `complete` is false while any
        // texture was still a white-fallback (not loaded yet), so it re-resolves until ready.
        struct MaterialInstance {
            Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> srb;
            Diligent::IBuffer* cb = nullptr;
            bool complete = false;
        };
        std::unordered_map<uint64_t, MaterialInstance> m_materialInstanceCache;
        // Last pipeline state bound by drawMesh in the current batch; lets us skip redundant
        // SetPipelineState for runs of the same material (drawQueue is sorted by material).
        mutable Diligent::IPipelineState* m_lastPSO = nullptr;
        // Resolve+bind a material instance's SRB (constant buffers, sampler, textures). Returns
        // true when every texture slot resolved to a real texture (no white fallback left).
        bool bindMaterialInstance(Diligent::IShaderResourceBinding* srb, Diligent::IBuffer* cb,
                                  const std::vector<std::pair<std::string, std::string>>& textures);
        // Shared sampler bound to every material sampler resource (their Slang-mangled
        // names vary, so we bind one anisotropic-wrap sampler by reflection).
        Diligent::RefCntAutoPtr<Diligent::ISampler> m_pMaterialSampler;
        // 1x1 white fallback bound to material texture slots that have no texture (avoids
        // Diligent "no resource bound" errors and gives neutral defaults).
        Diligent::RefCntAutoPtr<Diligent::ITextureView> m_pWhiteTexView;

        struct ScissorRect { float x, y, w, h; };
        std::stack<ScissorRect> m_scissorStack;

        // Local→clip transform applied to every GUI quad/glyph. Empty = the screen
        // pixel→NDC ortho (built from the swap chain); a linked workspace pushes
        // pixelToWorld × camera viewProj so the same path renders the panel in 3D.
        std::stack<Diligent::float4x4> m_transformStack;
        bool m_worldSpaceGui = false;
        mutable std::unordered_map<std::string, std::string> m_depthPipelineNames;
        [[nodiscard]] Diligent::float4x4 currentGuiTransform() const;

        CachedPSO* getOrCreateMaterialPSO(uint64_t templateHash, bool skinned = false);
        void bindBuiltinCB();

    public:
        explicit DiligentRenderer(SDL_Window *window);
        ~DiligentRenderer();

        void initShaderSystem(const std::filesystem::path& shaderDir,
                              const std::filesystem::path& cacheDir);
        void loadTemplateDB(uint64_t pathHash, uint64_t extHash);

        void clear(const core::Color &color) override;

        void fillRect(float x, float y, float w, float h, const core::Color &color, float rotation = 0.f) override;

        void drawText(float x, float y, std::string_view text, font::Font &font, const core::Color &color, float scale) override;
        void drawGlyphs(const GlyphDraw* items, size_t count, font::Font &font, float scale) override;

        void drawMesh(Mesh& mesh, const Diligent::float4x4& mvp, const Diligent::float4x4& world,
                      uint64_t templateHash = 0,
                      const std::vector<std::pair<std::string, std::string>>& textures = {},
                      float intensity = 1.0f,
                      float alphaRef = 0.5f,
                      const std::vector<SkinBoneMatrix>* skinPalette = nullptr,
                      // Index range for drawing a single render atom. No baseVertex: the
                      // topology indices are absolute over the section's vertex array, so the atom
                      // is fully described by where its indices start and how many there are.
                      const uint32_t* baseIndex = nullptr,
                      const uint32_t* numIndices = nullptr) const;

        Mesh createMesh(const model::GeometryData &geometry, const model::TopologyData &topology) const;

        Diligent::float4x4 GetAdjustedProjectionMatrix(float FOV, float NearPlane, float FarPlane) const;

        Diligent::float4x4 GetSurfacePretransformMatrix(const Diligent::float3 &f3CameraViewAxis) const;

        void present() override;
        void resetDrawState() override { m_lastPSO = nullptr; }
        bool isMaterialBlended(uint64_t templateHash) override {
            if (templateHash == 0) return false;
            auto* c = getOrCreateMaterialPSO(templateHash, false);
            return c && c->blended;
        }

        void loadTexture(const std::string& path) override;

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
        // Returns `base` while drawing screen GUI, and its "_depth" twin (when one exists) while
        // drawing an object-linked workspace. Falling back keeps every pipeline without a twin on
        // its current path.
        [[nodiscard]] const char* guiPipeline(const char* base) const;
        void drawBlur(float x, float y, float w, float h, const core::Color& color, const std::string& maskTexture = {}) override;
        void updateDynamicTexture(const std::string& name, int w, int h, const uint8_t* bgra) override;
    };
}

#endif
