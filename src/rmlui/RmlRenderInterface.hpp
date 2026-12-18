#pragma once

#include <RmlUi/Core/RenderInterface.h>
#include <RmlUi/Core/Types.h>

#include <memory>

namespace render { class DiligentRenderer; }

namespace rmlui {

    // RmlUi render interface backed by render::DiligentRenderer.
    // Compiles the Slang shader in shaders/engine/rmlui.slang through the engine's
    // ShaderManager, uploads Rml::Vertex geometry as immutable buffers, keeps RGBA8
    // textures as Diligent textures and renders with premultiplied-alpha blending.
    class RmlRenderInterface final : public Rml::RenderInterface {
    public:
        RmlRenderInterface(render::DiligentRenderer* renderer, int width, int height);
        ~RmlRenderInterface() override;

        RmlRenderInterface(const RmlRenderInterface&) = delete;
        RmlRenderInterface& operator=(const RmlRenderInterface&) = delete;

        void setViewport(int width, int height);
        [[nodiscard]] bool pipelineReady() const;
        void releaseResources();

        Rml::CompiledGeometryHandle CompileGeometry(
            Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) override;
        void RenderGeometry(Rml::CompiledGeometryHandle geometry, Rml::Vector2f translation,
                            Rml::TextureHandle texture) override;
        void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;

        Rml::TextureHandle LoadTexture(Rml::Vector2i& texture_dimensions,
                                       const Rml::String& source) override;
        Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source,
                                           Rml::Vector2i source_dimensions) override;
        void ReleaseTexture(Rml::TextureHandle texture) override;

        void EnableScissorRegion(bool enable) override;
        void SetScissorRegion(Rml::Rectanglei region) override;
        void SetTransform(const Rml::Matrix4f* transform) override;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

}
