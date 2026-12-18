#include "Mesh.hpp"
#include <algorithm>

namespace render {
    Mesh::Mesh(Diligent::IRenderDevice *device, const model::GeometryData &geometryData,
               const model::TopologyData &topologyData) {
        m_isSkinned = geometryData.hasBones;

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

        const bool hasExtData = !geometryData.uv1.empty() || !geometryData.colors.empty() ||
                                !geometryData.tangents.empty() || !geometryData.binormals.empty();

        Diligent::BufferDesc VBDesc;
        VBDesc.Name      = m_isSkinned ? "Skinned mesh vertex buffer" : "Mesh vertex buffer";
        VBDesc.Usage     = Diligent::USAGE_IMMUTABLE;
        VBDesc.BindFlags = Diligent::BIND_VERTEX_BUFFER;
        VBDesc.Size      = vertices.size() * sizeof(Vertex);

        Diligent::BufferData VBData;
        VBData.pData    = vertices.data();
        VBData.DataSize = VBDesc.Size;

        std::vector<ExtVertex> extVertices;
        if (hasExtData) {
            extVertices.resize(geometryData.vertexCount);
            for (uint32_t i = 0; i < geometryData.vertexCount; ++i) {
                auto& ext = extVertices[i];
                if (i < geometryData.uv1.size()) {
                    ext.u1 = geometryData.uv1[i][0];
                    ext.v1 = geometryData.uv1[i][1];
                } else {
                    ext.u1 = 0.f; ext.v1 = 0.f;
                }
                if (i < geometryData.colors.size()) {
                    ext.r = geometryData.colors[i][0];
                    ext.g = geometryData.colors[i][1];
                    ext.b = geometryData.colors[i][2];
                    ext.a = geometryData.colors[i][3];
                } else {
                    ext.r = 1.f; ext.g = 1.f; ext.b = 1.f; ext.a = 1.f;
                }
                if (i < geometryData.tangents.size()) {
                    ext.tx = geometryData.tangents[i].x;
                    ext.ty = geometryData.tangents[i].y;
                    ext.tz = geometryData.tangents[i].z;
                } else {
                    ext.tx = 1.f; ext.ty = 0.f; ext.tz = 0.f;
                }
                if (i < geometryData.binormals.size()) {
                    ext.bx = geometryData.binormals[i].x;
                    ext.by = geometryData.binormals[i].y;
                    ext.bz = geometryData.binormals[i].z;
                } else {
                    ext.bx = 0.f; ext.by = 1.f; ext.bz = 0.f;
                }
            }
        }

        Diligent::BufferDesc ExtVBDesc;
        ExtVBDesc.Name      = "Mesh extended vertex buffer";
        ExtVBDesc.Usage     = Diligent::USAGE_IMMUTABLE;
        ExtVBDesc.BindFlags = Diligent::BIND_VERTEX_BUFFER;
        ExtVBDesc.Size      = extVertices.size() * sizeof(ExtVertex);
        Diligent::BufferData ExtVBData;
        ExtVBData.pData    = extVertices.data();
        ExtVBData.DataSize = ExtVBDesc.Size;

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
            if (hasExtData)
                device->CreateBuffer(ExtVBDesc, &ExtVBData, &m_extVertexBuffer);
            device->CreateBuffer(IBDesc, &IBData, &m_indexBuffer);
        }
        m_indexCount = static_cast<uint32_t>(indices.size());
    }

    Diligent::IBuffer *Mesh::vertexBuffer() {
        return m_vertexBuffer;
    }

    Diligent::IBuffer *Mesh::extVertexBuffer() {
        return m_extVertexBuffer;
    }

    Diligent::IBuffer *Mesh::indexBuffer() {
        return m_indexBuffer;
    }

    uint32_t Mesh::indexCount() const {
        return m_indexCount;
    }

}
