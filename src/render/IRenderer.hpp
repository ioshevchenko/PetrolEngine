#pragma once
#include "Font/Font.h"
#include "MaterialDrawData.hpp"
#include "core/Color.hpp"
#include "Rect.hpp"

namespace render {

    // GUI blend modes (bitmap/text "blend_mode"). Normal = src_alpha/inv_src_alpha,
    // Add = src_alpha/one (additive), Mul = dest_color/zero (multiply, e.g. overlay
    // and vignette effects darken content instead of covering it).
    enum class BlendMode { Normal, Add, Mul };

    class IRenderer {
    public:
        virtual ~IRenderer() = default;

        virtual void clear(const core::Color& color) = 0;
        virtual void fillRect(float x, float y, float w, float h, const core::Color& color, float rotation = 0.f) = 0;
        virtual void drawText(float x, float y, std::string_view text, font::Font &font, const core::Color &color, float scale) = 0;

        // One already-positioned character. `x`/`y` is the character cell origin (the pen
        // position), the same anchor drawText advances through, so the renderer still
        // applies the glyph's own bearing. Lets the UI own text layout — wrapping,
        // alignment, justification, per-character colour — while the renderer only batches
        // quads, while the UI layer owns text layout and emits positioned glyphs.
        struct GlyphDraw {
            int32_t codepoint;
            float x, y;
            core::Color color;
        };
        // Default: one drawText per glyph. Correct, but renderers should override to batch.
        virtual void drawGlyphs(const GlyphDraw* items, size_t count, font::Font &font, float scale) {
            std::string ch;
            for (size_t i = 0; i < count; ++i) {
                ch.clear();
                const int32_t cp = items[i].codepoint;
                if (cp < 0x80) {
                    ch += static_cast<char>(cp);
                } else if (cp < 0x800) {
                    ch += static_cast<char>(0xC0 | (cp >> 6));
                    ch += static_cast<char>(0x80 | (cp & 0x3F));
                } else if (cp < 0x10000) {
                    ch += static_cast<char>(0xE0 | (cp >> 12));
                    ch += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                    ch += static_cast<char>(0x80 | (cp & 0x3F));
                } else {
                    ch += static_cast<char>(0xF0 | (cp >> 18));
                    ch += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
                    ch += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                    ch += static_cast<char>(0x80 | (cp & 0x3F));
                }
                drawText(items[i].x, items[i].y, ch, font, items[i].color, scale);
            }
        }
        virtual void present() = 0;
        // Reset cached pipeline/binding state before issuing a fresh batch of drawMesh calls, so the
        // renderer's redundant-state-change skipping starts clean for this pass.
        virtual void resetDrawState() {}
        // Whether a material (by render-template hash) uses alpha blending. Lets the scene draw
        // opaque geometry sorted by material (fast) and blended geometry afterwards in submission
        // order (correct). 0 / unknown = opaque.
        virtual bool isMaterialBlended(uint64_t /*templateHash*/) { return false; }
        virtual bool isMaterialBlended(const MaterialDrawData& data) {
            return isMaterialBlended(data.legacyTemplateHash);
        }
        virtual void loadTexture(const std::string& path) = 0;
        virtual void drawBitmap(float x, float y, float w, float h, const std::string& texture, const core::Color& color, render::Rect rect, bool wrap = false, float rotation = 0.f, const std::string& renderTemplate = {}, BlendMode blend = BlendMode::Normal) = 0;
        virtual core::math::Vector3 textureSize(const std::string& path) = 0;
        virtual void pushScissor(float x, float y, float w, float h) = 0;
        virtual void popScissor() = 0;
        // Push a local→clip transform for subsequent GUI draws (m16 = 16 floats,
        // same layout as the shader matrices, applied as mul(corner, M)). Empty
        // stack = the screen ortho. Used to render a panel onto a world-space quad.
        virtual void pushTransform(const float* m16) = 0;
        virtual void popTransform() = 0;
        // Object-linked workspaces live in the scene and must be occluded by it, while screen GUI
        // must not be. Set around a world-space workspace draw; the renderer then prefers the
        // depth-tested twin of each GUI pipeline.
        virtual void setWorldSpaceGui(bool /*enabled*/) {}
        virtual void captureScene() = 0;
        virtual void drawBlur(float x, float y, float w, float h, const core::Color& color, const std::string& maskTexture = {}) = 0;
        // Create (or update in place) a dynamic BGRA8 texture from raw pixels and
        // register it under `name`, so the normal bitmap draw path (drawBitmap +
        // TextureManager) can render it. Used by VideoWidget to push decoded video
        // frames each frame. `bgra` must point to w*h*4 bytes. Default no-op for
        // headless/non-GPU renderers.
        virtual void updateDynamicTexture(const std::string& name, int w, int h, const uint8_t* bgra) {
            (void)name; (void)w; (void)h; (void)bgra;
        }

        // The active renderer, published by the concrete renderer's constructor. Lets
        // non-render subsystems (e.g. the Steam avatar binding) reach updateDynamicTexture
        // without threading an IRenderer& through every call site. The frame loop is
        // single-threaded (runCallbacks → update → render on one thread), so callers on
        // that thread may use it directly. May be null in headless/tool contexts.
        static IRenderer* active();

    protected:
        static void publishActive(IRenderer* renderer);
    };
}
