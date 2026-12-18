#ifndef PETROLENGINE_MESH_HPP
#define PETROLENGINE_MESH_HPP
#include "Buffer.h"
#include "RefCntAutoPtr.hpp"
#include "RenderDevice.h"
#include "Model/ModelAsset.hpp"

#include <cstddef>
#include <cstdint>

namespace render {
    class Mesh {
    public:
        // Legacy VB0 layout (ATTRIB0..4): exactly 52 bytes, shared by all "mesh" shaders.
        struct Vertex {
            float px, py, pz;
            float nx, ny, nz;
            float u, v;
            uint32_t boneIdx0;
            float boneW0, boneW1, boneW2, boneW3;
        };

        // Extended VB1 layout (ATTRIB5..8): uv1, color0, tangent, binormal (48 bytes).
        struct ExtVertex {
            float u1, v1;
            float r, g, b, a;
            float tx, ty, tz;
            float bx, by, bz;
        };

        static_assert(sizeof(Vertex) == 52, "legacy mesh vertex layout must remain 52 bytes");
        static_assert(sizeof(ExtVertex) == 48, "extended mesh vertex layout must remain 48 bytes");

    private:
        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_vertexBuffer;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_extVertexBuffer;
        Diligent::RefCntAutoPtr<Diligent::IBuffer> m_indexBuffer;
        uint32_t m_indexCount;
        bool m_isSkinned = false;

    public:
        Mesh(Diligent::IRenderDevice *device, const model::GeometryData &geometryData,
             const model::TopologyData &topologyData);

        Diligent::IBuffer *vertexBuffer();
        Diligent::IBuffer *extVertexBuffer();
        Diligent::IBuffer *indexBuffer();
        uint32_t indexCount() const;
        bool isSkinned() const { return m_isSkinned; }
    };
}

#endif
