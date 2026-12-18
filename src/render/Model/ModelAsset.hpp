#ifndef PETROLENGINE_MODELASSET_HPP
#define PETROLENGINE_MODELASSET_HPP

#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>
#include "core/Math/Vector3.hpp"
#include "render/Skeleton.hpp"
#include "animation/AnimationTypes.hpp"

namespace render::model {

    struct SectionHeader {
        uint32_t type;
        uint32_t id;
        uint32_t dataSize;
        size_t   dataOffset;
    };

    struct GeometryData {
        uint32_t vertexCount = 0;
        std::vector<core::math::Vector3> positions;
        std::vector<core::math::Vector3> normals;
        std::vector<std::pair<float, float>> uvs;
        std::vector<std::array<float, 2>> uv1;
        std::vector<std::array<float, 4>> colors;
        std::vector<core::math::Vector3> binormals;
        std::vector<core::math::Vector3> tangents;
        std::vector<std::array<uint32_t, 4>> blendIndices;
        std::vector<std::array<float, 4>> blendWeights;
        bool hasBones = false;
        uint64_t hashName = 0;
    };

    struct Face {
        uint16_t a, b, c;
    };

    struct TopologyData {
        std::vector<Face> faces;
        uint64_t hashName = 0;
    };

    struct RenderAtom {
        uint32_t baseVertex;
        uint32_t triangleCount;
        uint32_t baseIndex;
        uint32_t geometrySliceLength;
        uint32_t materialId;
    };

    struct Object3DData {
        uint64_t hashName = 0;
        // Embedded animation track section ids referenced by this node (position/rotation
        // tracks, see AnimTrackData). Read from the SceneNode header (u32 id + u64 reserved
        // per entry); empty for most nodes.
        std::vector<uint32_t> animSectionIds;
        float transform[16]{};
        float position[3]{};
        uint32_t parentId = 0;
    };

    // Section Light (0xFFA13B80). The section opens with the same SceneNode node block every other
    // SceneNode section uses, then 41 bytes of light payload:
    //
    //     u8   enable          u32  kind           4x f32 (block at object +384)
    //     f32  paramA          f32  farRange       f32 paramB   f32 paramC   u32 tail
    //
    // The layout was then verified against a real file (menu_showcase, 17 lights): the payload
    // consumes the section exactly, and the values named themselves —
    //   colour in 0..1 with a trailing 1.0 multiplier; nearRange 0 throughout; the two angle
    //   fields exactly zero on every kind==1 light and non-zero only on kind==2, holding 0.699 /
    //   1.224 / 1.749 = 40 / 70 / 100 degrees. So kind 1 = omni, 2 = spot, and the angles are
    //   RADIANS on disk while the script API works in degrees (it passes 45, 25, 60, ...).
    // `flags` (constructor default 4) is the one field still unnamed.
    struct LightData {
        Object3DData object3d;

        bool enable = true;
        uint32_t kind = 1;         // 1 = omni, 2 = spot
        float color[3]{};          // object +384
        float multiplier = 1.f;    // object +396
        float nearRange = 0.f;     // object +416
        float farRange = 0.f;      // object +420
        float spotAngleStart = 0.f;// object +424, radians
        float spotAngleEnd = 0.f;  // object +428, radians
        uint32_t flags = 0;        // object +460

        // Bytes left over after the 41-byte payload. Nonzero means the layout above is wrong for
        // this file, so it is worth logging rather than silently trusting the parse.
        uint32_t trailingBytes = 0;
    };

    // Embedded single-node model tracks are parsed directly into the neutral
    // animation::Track type. The section kind (AnimPosition / AnimRotation) decides
    // which key channel is populated; values are the node's LOCAL transform,
    // absolute (key 0 is the rest pose), positions in cm.
    using AnimTrackData = animation::Track;

    struct PassthroughGPData {
        uint32_t geometryId = 0;
        uint32_t topologyId = 0;
    };

    struct MaterialData {
        uint64_t hashName = 0;
    };

    // A MaterialGroup chunk: an ordered list of Material chunk ids. A section's render
    // atom materialId is an INDEX into its section's group, not a chunk id directly.
    struct MaterialGroupData {
        std::vector<uint32_t> materialIds;
    };

    struct ModelSectionData {
        Object3DData object3d;
        uint32_t version = 0;
        uint32_t passthroughGPId = 0;
        uint32_t topologyIPId = 0;
        std::vector<RenderAtom> renderAtoms;
        uint32_t materialGroupId = 0;
        uint32_t lightsetId = 0;
        uint32_t propertiesBitmap = 0;
        core::math::Vector3 boundsMin;
        core::math::Vector3 boundsMax;
        float boundingRadius = 0;
        uint32_t skinbonesId = 0;
    };

    struct ModelAsset {
        std::vector<SectionHeader> headers;
        std::unordered_map<uint32_t, GeometryData> geometries;
        std::unordered_map<uint32_t, TopologyData> topologies;
        std::unordered_map<uint32_t, ModelSectionData> models;
        std::unordered_map<uint32_t, PassthroughGPData> passthroughs;
        std::unordered_map<uint32_t, Object3DData> objects;
        std::unordered_map<uint32_t, LightData> lights;
        std::unordered_map<uint32_t, MaterialData> materials;
        std::unordered_map<uint32_t, MaterialGroupData> materialGroups;
        std::unordered_map<uint32_t, SkinBonesData> skinBones;
        std::unordered_map<uint32_t, animation::Track> animTracks;
    };
}

#endif
