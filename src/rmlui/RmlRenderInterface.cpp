#include "RmlRenderInterface.hpp"

#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/FileInterface.h>
#include <RmlUi/Core/Log.h>

#include "render/DiligentRenderer.hpp"
#include "render/Shader/ShaderManager.hpp"

#include "RefCntAutoPtr.hpp"
#include "RenderDevice.h"
#include "DeviceContext.h"
#include "Buffer.h"
#include "Texture.h"
#include "PipelineState.h"
#include "ShaderResourceBinding.h"
#include "GraphicsTypes.h"
#include "../../third_party/DiligentCore/Graphics/GraphicsTools/interface/MapHelper.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

namespace rmlui {

    namespace {
        struct RmlConstants {
            float transform[16];
            float translation[2];
            float padding[2];
        };
        static_assert(sizeof(RmlConstants) == 80, "RmlConstants must stay 16-byte aligned");
        static_assert(sizeof(Rml::Vertex) == 20, "RmlUi vertex layout changed");
        static_assert(offsetof(Rml::Vertex, colour) == 8, "RmlUi vertex colour offset changed");
        static_assert(offsetof(Rml::Vertex, tex_coord) == 12, "RmlUi vertex UV offset changed");

        struct GeometryResource {
            Diligent::RefCntAutoPtr<Diligent::IBuffer> vertexBuffer;
            Diligent::RefCntAutoPtr<Diligent::IBuffer> indexBuffer;
            uint32_t indexCount = 0;
        };

        struct TextureResource {
            Diligent::RefCntAutoPtr<Diligent::ITexture> texture;
            Diligent::RefCntAutoPtr<Diligent::ITextureView> view;
            int width = 0;
            int height = 0;
        };

        struct DecodedImage {
            int width = 0;
            int height = 0;
            std::vector<uint8_t> rgba;
        };

        uint16_t readLe16(const uint8_t* p) {
            return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
        }

        uint32_t readLe32(const uint8_t* p) {
            return static_cast<uint32_t>(p[0]) |
                   (static_cast<uint32_t>(p[1]) << 8) |
                   (static_cast<uint32_t>(p[2]) << 16) |
                   (static_cast<uint32_t>(p[3]) << 24);
        }

        int32_t readLe32Signed(const uint8_t* p) {
            return static_cast<int32_t>(readLe32(p));
        }

        void storePixel(uint8_t* dst, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
            if (a == 0) {
                dst[0] = dst[1] = dst[2] = dst[3] = 0;
                return;
            }
            dst[0] = static_cast<uint8_t>((static_cast<uint32_t>(r) * a) / 255);
            dst[1] = static_cast<uint8_t>((static_cast<uint32_t>(g) * a) / 255);
            dst[2] = static_cast<uint8_t>((static_cast<uint32_t>(b) * a) / 255);
            dst[3] = a;
        }

        bool decodeTga(const std::vector<uint8_t>& bytes, DecodedImage& out) {
            if (bytes.size() < 18) return false;

            const uint8_t idLength = bytes[0];
            const uint8_t colorMapType = bytes[1];
            const uint8_t imageType = bytes[2];
            if (colorMapType != 0) return false;

            const uint16_t width = readLe16(&bytes[12]);
            const uint16_t height = readLe16(&bytes[14]);
            const uint8_t bitsPerPixel = bytes[16];
            const uint8_t descriptor = bytes[17];
            if (width == 0 || height == 0 || width > 16384 || height > 16384) return false;

            const bool trueColor = imageType == 2 || imageType == 10;
            const bool grayscale = imageType == 3 || imageType == 11;
            const bool rle = imageType == 10 || imageType == 11;
            if (!trueColor && !grayscale) return false;

            const int bytesPerPixel = bitsPerPixel / 8;
            if (trueColor && bytesPerPixel != 3 && bytesPerPixel != 4) return false;
            if (grayscale && bytesPerPixel != 1) return false;

            const size_t pixelCount = static_cast<size_t>(width) * height;
            const size_t dataStart = 18u + idLength;
            if (dataStart > bytes.size()) return false;

            out.width = width;
            out.height = height;
            out.rgba.assign(pixelCount * 4, 0);

            const bool topOrigin = (descriptor & 0x20) != 0;
            size_t cursor = dataStart;

            auto writePixel = [&](size_t pixelIndex, const uint8_t* src) {
                const int x = static_cast<int>(pixelIndex % width);
                const int row = static_cast<int>(pixelIndex / width);
                const int y = topOrigin ? row : (height - 1 - row);
                uint8_t* dst = out.rgba.data() + (static_cast<size_t>(y) * width + x) * 4;
                if (grayscale) {
                    storePixel(dst, src[0], src[0], src[0], 255);
                } else {
                    const uint8_t r = src[2];
                    const uint8_t g = src[1];
                    const uint8_t b = src[0];
                    const uint8_t a = bytesPerPixel == 4 ? src[3] : 255;
                    storePixel(dst, r, g, b, a);
                }
            };

            if (!rle) {
                if (bytesPerPixel <= 0 ||
                    dataStart + pixelCount * static_cast<size_t>(bytesPerPixel) > bytes.size())
                    return false;
                for (size_t i = 0; i < pixelCount; ++i) {
                    writePixel(i, bytes.data() + cursor);
                    cursor += static_cast<size_t>(bytesPerPixel);
                }
                return true;
            }

            size_t pixel = 0;
            while (pixel < pixelCount) {
                if (cursor >= bytes.size()) return false;
                const uint8_t packet = bytes[cursor++];
                const size_t count = static_cast<size_t>(packet & 0x7F) + 1;
                if (packet & 0x80) {
                    if (cursor + static_cast<size_t>(bytesPerPixel) > bytes.size()) return false;
                    const uint8_t* source = bytes.data() + cursor;
                    cursor += static_cast<size_t>(bytesPerPixel);
                    for (size_t i = 0; i < count && pixel < pixelCount; ++i, ++pixel)
                        writePixel(pixel, source);
                } else {
                    const size_t blockBytes = count * static_cast<size_t>(bytesPerPixel);
                    if (cursor + blockBytes > bytes.size()) return false;
                    for (size_t i = 0; i < count && pixel < pixelCount; ++i, ++pixel) {
                        writePixel(pixel, bytes.data() + cursor);
                        cursor += static_cast<size_t>(bytesPerPixel);
                    }
                }
            }
            return true;
        }

        bool decodeBmp(const std::vector<uint8_t>& bytes, DecodedImage& out) {
            if (bytes.size() < 54 || bytes[0] != 'B' || bytes[1] != 'M') return false;

            const uint32_t dataOffset = readLe32(&bytes[10]);
            const int32_t width = readLe32Signed(&bytes[18]);
            const int32_t rawHeight = readLe32Signed(&bytes[22]);
            const uint16_t bitsPerPixel = readLe16(&bytes[28]);
            const uint32_t compression = readLe32(&bytes[30]);
            if (width <= 0 || rawHeight == 0 || width > 16384) return false;
            if (bitsPerPixel != 24 && bitsPerPixel != 32) return false;
            if (compression != 0) return false;

            const bool topDown = rawHeight < 0;
            const int height = std::abs(rawHeight);
            if (height > 16384) return false;

            const size_t rowStride = ((static_cast<size_t>(width) * bitsPerPixel + 31) / 32) * 4;
            if (dataOffset > bytes.size() ||
                rowStride * static_cast<size_t>(height) > bytes.size() - dataOffset)
                return false;

            out.width = width;
            out.height = height;
            out.rgba.assign(static_cast<size_t>(width) * height * 4, 0);

            for (int y = 0; y < height; ++y) {
                const int sourceRow = topDown ? y : (height - 1 - y);
                const uint8_t* row = bytes.data() + dataOffset + static_cast<size_t>(sourceRow) * rowStride;
                for (int x = 0; x < width; ++x) {
                    const uint8_t* src = row + static_cast<size_t>(x) * (bitsPerPixel / 8);
                    const uint8_t b = src[0];
                    const uint8_t g = src[1];
                    const uint8_t r = src[2];
                    const uint8_t a = bitsPerPixel == 32 ? src[3] : 255;
                    uint8_t* dst = out.rgba.data() + (static_cast<size_t>(y) * width + x) * 4;
                    storePixel(dst, r, g, b, a);
                }
            }
            return true;
        }
    }

    struct RmlRenderInterface::Impl {
        render::DiligentRenderer* renderer = nullptr;
        Diligent::IRenderDevice* device = nullptr;
        Diligent::IDeviceContext* context = nullptr;

        Diligent::RefCntAutoPtr<Diligent::IPipelineState> pipeline;
        Diligent::RefCntAutoPtr<Diligent::IShaderResourceBinding> srb;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> constants;
        Diligent::RefCntAutoPtr<Diligent::ITexture> whiteTexture;
        Diligent::RefCntAutoPtr<Diligent::ITextureView> whiteView;

        int width = 1;
        int height = 1;
        // Row-vector pixel→clip matrices uploaded as row-major float4x4, matching the
        // engine's GUI shaders (mul(float4(pos, 0, 1), transform)).
        Diligent::float4x4 projection = {};
        Diligent::float4x4 transform = {};
        bool scissorEnabled = false;
        Rml::Rectanglei scissor = Rml::Rectanglei::MakeInvalid();

        void createPipeline();
        void releaseResources();
    };

    void RmlRenderInterface::Impl::releaseResources() {
        srb.Release();
        pipeline.Release();
        constants.Release();
        whiteView.Release();
        whiteTexture.Release();
    }

    void RmlRenderInterface::Impl::createPipeline() {
        releaseResources();
        if (!device || !renderer || !renderer->shaderManager()) {
            std::fprintf(stderr, "[RmlUi] Shader system is not initialized; RmlUi rendering disabled\n");
            return;
        }

        auto* shaders = renderer->shaderManager();
        auto vs = shaders->compileSlang("engine/rmlui", "vertexMain", Diligent::SHADER_TYPE_VERTEX);
        auto ps = shaders->compileSlang("engine/rmlui", "fragmentMain", Diligent::SHADER_TYPE_PIXEL);
        if (!vs || !ps) {
            std::fprintf(stderr, "[RmlUi] Failed to compile shaders/engine/rmlui.slang\n");
            return;
        }

        Diligent::GraphicsPipelineStateCreateInfo ci;
        ci.PSODesc.PipelineType = Diligent::PIPELINE_TYPE_GRAPHICS;
        ci.PSODesc.Name = "RmlUi";
        ci.PSODesc.ResourceLayout.DefaultVariableType = Diligent::SHADER_RESOURCE_VARIABLE_TYPE_STATIC;

        Diligent::ShaderResourceVariableDesc textureVar;
        textureVar.ShaderStages = Diligent::SHADER_TYPE_PIXEL;
        textureVar.Name = "rml_texture";
        textureVar.Type = Diligent::SHADER_RESOURCE_VARIABLE_TYPE_DYNAMIC;
        ci.PSODesc.ResourceLayout.Variables = &textureVar;
        ci.PSODesc.ResourceLayout.NumVariables = 1;

        Diligent::SamplerDesc samplerDesc;
        samplerDesc.MinFilter = Diligent::FILTER_TYPE_LINEAR;
        samplerDesc.MagFilter = Diligent::FILTER_TYPE_LINEAR;
        samplerDesc.MipFilter = Diligent::FILTER_TYPE_LINEAR;
        samplerDesc.AddressU = Diligent::TEXTURE_ADDRESS_CLAMP;
        samplerDesc.AddressV = Diligent::TEXTURE_ADDRESS_CLAMP;
        samplerDesc.AddressW = Diligent::TEXTURE_ADDRESS_CLAMP;

        Diligent::ImmutableSamplerDesc immutableSampler;
        immutableSampler.ShaderStages = Diligent::SHADER_TYPE_PIXEL;
        immutableSampler.SamplerOrTextureName = "rml_texture_sampler";
        immutableSampler.Desc = samplerDesc;
        ci.PSODesc.ResourceLayout.ImmutableSamplers = &immutableSampler;
        ci.PSODesc.ResourceLayout.NumImmutableSamplers = 1;

        ci.pVS = vs;
        ci.pPS = ps;

        auto& gp = ci.GraphicsPipeline;
        const auto& swapChainDesc = renderer->swapChainDesc();
        gp.NumRenderTargets = 1;
        gp.RTVFormats[0] = swapChainDesc.ColorBufferFormat;
        gp.DSVFormat = swapChainDesc.DepthBufferFormat;
        gp.PrimitiveTopology = Diligent::PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        gp.RasterizerDesc.FillMode = Diligent::FILL_MODE_SOLID;
        gp.RasterizerDesc.CullMode = Diligent::CULL_MODE_NONE;
        gp.RasterizerDesc.ScissorEnable = Diligent::True;
        gp.DepthStencilDesc.DepthEnable = Diligent::False;
        gp.DepthStencilDesc.DepthWriteEnable = Diligent::False;

        auto& rt0 = gp.BlendDesc.RenderTargets[0];
        rt0.BlendEnable = Diligent::True;
        rt0.SrcBlend = Diligent::BLEND_FACTOR_ONE;
        rt0.DestBlend = Diligent::BLEND_FACTOR_INV_SRC_ALPHA;
        rt0.BlendOp = Diligent::BLEND_OPERATION_ADD;
        rt0.SrcBlendAlpha = Diligent::BLEND_FACTOR_ONE;
        rt0.DestBlendAlpha = Diligent::BLEND_FACTOR_INV_SRC_ALPHA;
        rt0.BlendOpAlpha = Diligent::BLEND_OPERATION_ADD;

        const Diligent::LayoutElement layout[3] = {
            {"ATTRIB", 0, 0, 2, Diligent::VT_FLOAT32, Diligent::False, 0, sizeof(Rml::Vertex)},
            {"ATTRIB", 1, 0, 4, Diligent::VT_UINT8, Diligent::True,
             static_cast<uint32_t>(offsetof(Rml::Vertex, colour)), sizeof(Rml::Vertex)},
            {"ATTRIB", 2, 0, 2, Diligent::VT_FLOAT32, Diligent::False,
             static_cast<uint32_t>(offsetof(Rml::Vertex, tex_coord)), sizeof(Rml::Vertex)},
        };
        gp.InputLayout.LayoutElements = layout;
        gp.InputLayout.NumElements = 3;

        device->CreateGraphicsPipelineState(ci, &pipeline);
        if (!pipeline) {
            std::fprintf(stderr, "[RmlUi] Failed to create pipeline state\n");
            return;
        }

        Diligent::BufferDesc cbDesc;
        cbDesc.Name = "RmlUi Constants";
        cbDesc.Size = sizeof(RmlConstants);
        cbDesc.Usage = Diligent::USAGE_DYNAMIC;
        cbDesc.BindFlags = Diligent::BIND_UNIFORM_BUFFER;
        cbDesc.CPUAccessFlags = Diligent::CPU_ACCESS_WRITE;
        device->CreateBuffer(cbDesc, nullptr, &constants);
        if (!constants) {
            std::fprintf(stderr, "[RmlUi] Failed to create constant buffer\n");
            pipeline.Release();
            return;
        }

        if (auto* variable = pipeline->GetStaticVariableByName(Diligent::SHADER_TYPE_VERTEX, "RmlConstants")) {
            variable->Set(constants);
        } else {
            std::fprintf(stderr, "[RmlUi] Shader constant buffer 'RmlConstants' not found\n");
        }
        pipeline->CreateShaderResourceBinding(&srb, true);
        if (!srb) {
            std::fprintf(stderr, "[RmlUi] Failed to create shader resource binding\n");
            pipeline.Release();
            constants.Release();
            return;
        }

        const uint32_t whitePixel = 0xFFFFFFFFu;
        Diligent::TextureDesc whiteDesc;
        whiteDesc.Name = "RmlUi White";
        whiteDesc.Type = Diligent::RESOURCE_DIM_TEX_2D;
        whiteDesc.Width = 1;
        whiteDesc.Height = 1;
        whiteDesc.Format = Diligent::TEX_FORMAT_RGBA8_UNORM;
        whiteDesc.BindFlags = Diligent::BIND_SHADER_RESOURCE;
        whiteDesc.Usage = Diligent::USAGE_IMMUTABLE;
        Diligent::TextureSubResData whiteSub(&whitePixel, 4);
        Diligent::TextureData whiteData(&whiteSub, 1);
        device->CreateTexture(whiteDesc, &whiteData, &whiteTexture);
        if (whiteTexture)
            whiteView = whiteTexture->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
    }

    RmlRenderInterface::RmlRenderInterface(render::DiligentRenderer* renderer, int width, int height)
        : m_impl(std::make_unique<Impl>()) {
        m_impl->renderer = renderer;
        if (renderer) {
            m_impl->device = renderer->device();
            m_impl->context = renderer->context();
        }
        setViewport(width, height);
        m_impl->createPipeline();
    }

    RmlRenderInterface::~RmlRenderInterface() {
        m_impl->releaseResources();
    }

    void RmlRenderInterface::setViewport(int width, int height) {
        m_impl->width = std::max(1, width);
        m_impl->height = std::max(1, height);
        Diligent::float4x4 projection = {};
        const float w = static_cast<float>(m_impl->width);
        const float h = static_cast<float>(m_impl->height);
        projection.m00 = 2.f / w;
        projection.m30 = -1.f;
        projection.m11 = -2.f / h;
        projection.m31 = 1.f;
        projection.m22 = 1.f;
        projection.m33 = 1.f;
        m_impl->projection = projection;
        m_impl->transform = projection;
    }

    bool RmlRenderInterface::pipelineReady() const {
        return m_impl->pipeline && m_impl->srb && m_impl->constants;
    }

    void RmlRenderInterface::releaseResources() {
        m_impl->releaseResources();
    }

    Rml::CompiledGeometryHandle RmlRenderInterface::CompileGeometry(
        Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) {
        if (!m_impl->device || vertices.empty() || indices.empty()) return 0;
        if (vertices.size() > (std::numeric_limits<uint32_t>::max)() / sizeof(Rml::Vertex) ||
            indices.size() > (std::numeric_limits<uint32_t>::max)() / sizeof(int))
            return 0;

        auto geometry = std::make_unique<GeometryResource>();

        Diligent::BufferDesc vertexDesc;
        vertexDesc.Name = "RmlUi VB";
        vertexDesc.Size = static_cast<Diligent::Uint64>(vertices.size()) * sizeof(Rml::Vertex);
        vertexDesc.Usage = Diligent::USAGE_IMMUTABLE;
        vertexDesc.BindFlags = Diligent::BIND_VERTEX_BUFFER;
        Diligent::BufferData vertexData(vertices.data(), vertexDesc.Size);
        m_impl->device->CreateBuffer(vertexDesc, &vertexData, &geometry->vertexBuffer);
        if (!geometry->vertexBuffer) return 0;

        Diligent::BufferDesc indexDesc;
        indexDesc.Name = "RmlUi IB";
        indexDesc.Size = static_cast<Diligent::Uint64>(indices.size()) * sizeof(int);
        indexDesc.Usage = Diligent::USAGE_IMMUTABLE;
        indexDesc.BindFlags = Diligent::BIND_INDEX_BUFFER;
        Diligent::BufferData indexData(indices.data(), indexDesc.Size);
        m_impl->device->CreateBuffer(indexDesc, &indexData, &geometry->indexBuffer);
        if (!geometry->indexBuffer) return 0;

        geometry->indexCount = static_cast<uint32_t>(indices.size());
        return reinterpret_cast<Rml::CompiledGeometryHandle>(geometry.release());
    }

    void RmlRenderInterface::RenderGeometry(Rml::CompiledGeometryHandle geometryHandle,
                                            Rml::Vector2f translation, Rml::TextureHandle textureHandle) {
        if (!m_impl->pipeline || !m_impl->srb || !m_impl->context || !geometryHandle) return;

        auto* geometry = reinterpret_cast<GeometryResource*>(geometryHandle);
        auto* texture = reinterpret_cast<TextureResource*>(textureHandle);
        Diligent::ITextureView* view = texture && texture->view ? texture->view.RawPtr()
                                                               : m_impl->whiteView.RawPtr();
        if (!view) return;

        {
            Diligent::MapHelper<RmlConstants> mapped(
                m_impl->context, m_impl->constants, Diligent::MAP_WRITE, Diligent::MAP_FLAG_DISCARD);
            if (!mapped) return;
            std::memcpy(mapped->transform, m_impl->transform.Data(), sizeof(mapped->transform));
            mapped->translation[0] = translation.x;
            mapped->translation[1] = translation.y;
            mapped->padding[0] = 0.f;
            mapped->padding[1] = 0.f;
        }

        if (auto* variable = m_impl->srb->GetVariableByName(Diligent::SHADER_TYPE_PIXEL, "rml_texture")) {
            variable->Set(view);
        } else {
            static bool logged = false;
            if (!logged) {
                std::fprintf(stderr, "[RmlUi] Shader texture variable 'rml_texture' not found\n");
                logged = true;
            }
        }

        Diligent::Rect scissorRect;
        if (m_impl->scissorEnabled) {
            const int left = std::clamp(m_impl->scissor.Left(), 0, m_impl->width);
            const int top = std::clamp(m_impl->scissor.Top(), 0, m_impl->height);
            const int right = std::clamp(m_impl->scissor.Right(), 0, m_impl->width);
            const int bottom = std::clamp(m_impl->scissor.Bottom(), 0, m_impl->height);
            scissorRect = Diligent::Rect(left, top, std::max(left, right), std::max(top, bottom));
        } else {
            scissorRect = Diligent::Rect(0, 0, m_impl->width, m_impl->height);
        }
        if (!scissorRect.IsValid()) return;

        m_impl->context->SetScissorRects(1, &scissorRect, 0, 0);
        m_impl->context->SetPipelineState(m_impl->pipeline);
        m_impl->context->CommitShaderResources(
            m_impl->srb, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

        Diligent::IBuffer* vertexBuffers[] = {geometry->vertexBuffer};
        const Diligent::Uint64 offsets[] = {0};
        m_impl->context->SetVertexBuffers(
            0, 1, vertexBuffers, offsets,
            Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION,
            Diligent::SET_VERTEX_BUFFERS_FLAG_RESET);
        m_impl->context->SetIndexBuffer(
            geometry->indexBuffer, 0, Diligent::RESOURCE_STATE_TRANSITION_MODE_TRANSITION);

        Diligent::DrawIndexedAttribs draw;
        draw.NumIndices = geometry->indexCount;
        draw.IndexType = Diligent::VT_UINT32;
        draw.Flags = Diligent::DRAW_FLAG_NONE;
        m_impl->context->DrawIndexed(draw);
    }

    void RmlRenderInterface::ReleaseGeometry(Rml::CompiledGeometryHandle geometry) {
        delete reinterpret_cast<GeometryResource*>(geometry);
    }

    Rml::TextureHandle RmlRenderInterface::LoadTexture(Rml::Vector2i& texture_dimensions,
                                                       const Rml::String& source) {
        Rml::FileInterface* files = Rml::GetFileInterface();
        if (!files) return 0;

        Rml::String contents;
        if (!files->LoadFile(source, contents)) return 0;

        const auto* raw = reinterpret_cast<const uint8_t*>(contents.data());
        std::vector<uint8_t> bytes(raw, raw + contents.size());
        DecodedImage image;
        bool ok = false;
        if (bytes.size() >= 2 && bytes[0] == 'B' && bytes[1] == 'M')
            ok = decodeBmp(bytes, image);
        else
            ok = decodeTga(bytes, image);

        if (!ok) {
            Rml::Log::Message(Rml::Log::LT_WARNING,
                              "RmlUi: unsupported image '%s' (supported: TGA 8/24/32-bit, BMP 24/32-bit)",
                              source.c_str());
            return 0;
        }

        const auto handle = GenerateTexture(
            Rml::Span<const Rml::byte>(image.rgba.data(), image.rgba.size()),
            {image.width, image.height});
        if (!handle) return 0;

        texture_dimensions = {image.width, image.height};
        return handle;
    }

    Rml::TextureHandle RmlRenderInterface::GenerateTexture(
        Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions) {
        if (!m_impl->device || source_dimensions.x <= 0 || source_dimensions.y <= 0) return 0;
        if (source_dimensions.x > 16384 || source_dimensions.y > 16384) return 0;

        const size_t width = static_cast<size_t>(source_dimensions.x);
        const size_t height = static_cast<size_t>(source_dimensions.y);
        if (source.size() < width * height * 4) return 0;

        Diligent::TextureDesc desc;
        desc.Name = "RmlUi Texture";
        desc.Type = Diligent::RESOURCE_DIM_TEX_2D;
        desc.Width = static_cast<Diligent::Uint32>(width);
        desc.Height = static_cast<Diligent::Uint32>(height);
        desc.MipLevels = 1;
        desc.Format = Diligent::TEX_FORMAT_RGBA8_UNORM;
        desc.BindFlags = Diligent::BIND_SHADER_RESOURCE;
        desc.Usage = Diligent::USAGE_IMMUTABLE;

        Diligent::TextureSubResData sub(source.data(), width * 4);
        Diligent::TextureData data(&sub, 1);
        Diligent::RefCntAutoPtr<Diligent::ITexture> texture;
        m_impl->device->CreateTexture(desc, &data, &texture);
        if (!texture) return 0;

        auto* view = texture->GetDefaultView(Diligent::TEXTURE_VIEW_SHADER_RESOURCE);
        if (!view) return 0;

        auto resource = std::make_unique<TextureResource>();
        resource->texture = texture;
        resource->view = view;
        resource->width = source_dimensions.x;
        resource->height = source_dimensions.y;
        return reinterpret_cast<Rml::TextureHandle>(resource.release());
    }

    void RmlRenderInterface::ReleaseTexture(Rml::TextureHandle texture) {
        delete reinterpret_cast<TextureResource*>(texture);
    }

    void RmlRenderInterface::EnableScissorRegion(bool enable) {
        m_impl->scissorEnabled = enable;
    }

    void RmlRenderInterface::SetScissorRegion(Rml::Rectanglei region) {
        m_impl->scissor = region;
    }

    void RmlRenderInterface::SetTransform(const Rml::Matrix4f* transform) {
        if (!transform) {
            m_impl->transform = m_impl->projection;
            return;
        }
        // Rml::Matrix4f stores column-major and transforms column vectors. Copying its
        // memory into a row-major Diligent matrix yields the transpose, which transforms
        // row vectors; then apply the pixel→clip projection on the right.
        Diligent::float4x4 element = {};
        std::memcpy(element.Data(), transform->data(), sizeof(float) * 16);
        m_impl->transform = element * m_impl->projection;
    }

}
