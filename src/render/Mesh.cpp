#include "Mesh.hpp"
#include <algorithm>

namespace render {
    Mesh::Mesh(Diligent::IRenderDevice *device, const model::GeometryData &geometryData, const model::TopologyData &topologyData) {
        m_isSkinned = geometryData.hasBones;

        struct Vertex {
            float px, py, pz;
            float nx, ny, nz;
            float u, v;
            uint32_t boneIdx0;
            float boneW0, boneW1, boneW2, boneW3;
        };

        std::vector<Vertex> vertices(geometryData.vertexCount);
        for (uint32_t i = 0; i < geometryData.vertexCount; i++) {
            auto& p = geometryData.positions[i];
            vertices[i].px = p.x;
            vertices[i].py = p.y;
            vertices[i].pz = p.z;

            if (i < geometryData.normals.size()) {
                auto& n = geometryData.normals[i];
                vertices[i].nx = n.x;
                vertices[i].ny = n.y;
                vertices[i].nz = n.z;
            } else {
                vertices[i].nx = 0; vertices[i].ny = 1; vertices[i].nz = 0;
            }

            if (i < geometryData.uvs.size()) {
                vertices[i].u = geometryData.uvs[i].first;
                vertices[i].v = geometryData.uvs[i].second;
            } else {
                vertices[i].u = 0; vertices[i].v = 0;
            }

            if (m_isSkinned && i < geometryData.blendIndices.size()) {
                // Pack four bone indices into the RGBA8_UINT attribute. Each MUST be clamped
                // to [0, MAX_SKIN_BONES-1] and masked to 8 bits: an out-of-range index makes the
                // shader sample g_BonePalette past its 128 entries (undefined → garbage matrix →
                // exploded mesh). With the palette held at identity (bind pose) any valid index
                // yields the rest position, so clamping is safe here.
                constexpr uint32_t kMaxBone = 127;
                auto& bi = geometryData.blendIndices[i];
                uint32_t b0 = std::min(bi[0], kMaxBone);
                uint32_t b1 = std::min(bi[1], kMaxBone);
                uint32_t b2 = std::min(bi[2], kMaxBone);
                uint32_t b3 = std::min(bi[3], kMaxBone);
                vertices[i].boneIdx0 = b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
            } else {
                vertices[i].boneIdx0 = 0;
            }

            if (m_isSkinned && i < geometryData.blendWeights.size()) {
                // Normalize so the four weights sum to 1. Under an identity palette the skinned
                // position is (Σw)·pos, so weights that don't sum to 1 (a partially-read or
                // unnormalized channel) scale vertices away from the body — the other half of the
                // mask/hat explosion. A degenerate (near-zero) sum falls back to the first bone.
                auto& bw = geometryData.blendWeights[i];
                float sum = bw[0] + bw[1] + bw[2] + bw[3];
                if (sum > 1e-4f) {
                    float inv = 1.f / sum;
                    vertices[i].boneW0 = bw[0] * inv;
                    vertices[i].boneW1 = bw[1] * inv;
                    vertices[i].boneW2 = bw[2] * inv;
                    vertices[i].boneW3 = bw[3] * inv;
                } else {
                    vertices[i].boneW0 = 1.f;
                    vertices[i].boneW1 = 0.f;
                    vertices[i].boneW2 = 0.f;
                    vertices[i].boneW3 = 0.f;
                }
            } else {
                vertices[i].boneW0 = 1.f;
                vertices[i].boneW1 = 0.f;
                vertices[i].boneW2 = 0.f;
                vertices[i].boneW3 = 0.f;
            }
        }

        Diligent::BufferDesc VBDesc;
        VBDesc.Name      = m_isSkinned ? "Skinned mesh vertex buffer" : "Mesh vertex buffer";
        VBDesc.Usage     = Diligent::USAGE_IMMUTABLE;
        VBDesc.BindFlags = Diligent::BIND_VERTEX_BUFFER;
        VBDesc.Size      = vertices.size() * sizeof(Vertex);

        Diligent::BufferData VBData;
        VBData.pData    = vertices.data();
        VBData.DataSize = VBDesc.Size;

        Diligent::BufferDesc IBDesc;
        IBDesc.Name      = m_isSkinned ? "Skinned mesh index buffer" : "Mesh index buffer";
        IBDesc.Usage     = Diligent::USAGE_IMMUTABLE;
        IBDesc.BindFlags = Diligent::BIND_INDEX_BUFFER;
        IBDesc.Size      = topologyData.faces.size() * 3 * sizeof(uint16_t);

        std::vector<uint16_t> indices;
        indices.reserve(topologyData.faces.size() * 3);
        for (auto& f : topologyData.faces) {
            indices.push_back(f.a);
            indices.push_back(f.b);
            indices.push_back(f.c);
        }

        Diligent::BufferData IBData;
        IBData.pData    = indices.data();
        IBData.DataSize = IBDesc.Size;

        // Headless/descriptor-only scenes can carry CPU mesh records before a renderer exists;
        // skip GPU buffer creation when no device is bound.
        if (device) {
            device->CreateBuffer(VBDesc, &VBData, &m_vertexBuffer);
            device->CreateBuffer(IBDesc, &IBData, &m_indexBuffer);
        }
        m_indexCount = static_cast<uint32_t>(indices.size());
    }

    Diligent::IBuffer *Mesh::vertexBuffer() {
        return m_vertexBuffer;
    }

    Diligent::IBuffer *Mesh::indexBuffer() {
        return m_indexBuffer;
    }

    uint32_t Mesh::indexCount() const {
        return m_indexCount;
    }

}
