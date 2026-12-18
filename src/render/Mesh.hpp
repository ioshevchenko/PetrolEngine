#ifndef PETROLENGINE_MESH_HPP
#define PETROLENGINE_MESH_HPP
#include "Buffer.h"
#include "RefCntAutoPtr.hpp"
#include "RenderDevice.h"
#include "Model/ModelAsset.hpp"

namespace render {
    class Mesh {
        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_vertexBuffer;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_indexBuffer;
        uint32_t m_indexCount;
        bool m_isSkinned = false;

    public:
        Mesh(Diligent::IRenderDevice *device, const model::GeometryData &geometryData,
             const model::TopologyData &topologyData);

        Diligent::IBuffer *vertexBuffer();
        Diligent::IBuffer *indexBuffer();
        uint32_t indexCount() const;
        bool isSkinned() const { return m_isSkinned; }
    };
}

#endif
