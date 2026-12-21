#include "CSharpMount.hpp"

#include "CoralRuntime.hpp"
#include "CSharpResourceBridge.hpp"

#include <Coral/Assembly.hpp>
#include <Coral/GC.hpp>
#include <Coral/HostInstance.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <limits>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>

#include "core/Math/Hash64.hpp"
#include "core/Package/GameDiscovery.hpp"
#include "core/Package/GameMountRegistry.hpp"

namespace csharp {
    namespace {
        namespace fs = std::filesystem;

        struct MountCallFrame {
            const core::package::GameDiscoveryContext* discovery = nullptr;
            std::vector<detail::MountRegistration>* registrations = nullptr;
        };

        struct BuiltLoaderWire {
            int32_t resourceType = -1;
            std::vector<uint8_t> payload;
        };

        thread_local MountCallFrame* activeMountCall = nullptr;
        thread_local std::vector<uint8_t>* activeLoaderBytes = nullptr;
        thread_local BuiltLoaderWire* activeBuiltResource = nullptr;

        constexpr size_t MaxBuiltResourcePayloadBytes = 64u * 1024u * 1024u;
        constexpr uint32_t MaxWireStringBytes = 4096;
        constexpr uint32_t MaxModelVertices = 65536;
        constexpr uint32_t MaxModelTriangles = 1'000'000;
        constexpr uint32_t MaxSkinBoneIndex = 127;
        constexpr char GeometryExtensionTag[4] = {'G', 'E', 'X', '1'};
        constexpr char GeometryExtensionTag2[4] = {'G', 'E', 'X', '2'};
        constexpr char RenderAtomsTag[4] = {'R', 'A', 'T', '1'};
        constexpr char ColliderGeometryTag[4] = {'C', 'G', 'E', '1'};
        constexpr char ColliderTriggerTag[4] = {'T', 'R', 'G', '1'};
        constexpr char MaterialExtensionTag[4] = {'M', 'A', 'T', '2'};
        constexpr char EntityExtensionTag[4] = {'E', 'N', 'X', '1'};
        constexpr char EntityPrefabExtensionTag[4] = {'E', 'N', 'X', '2'};
        constexpr char SceneAssetMetaTag[4] = {'S', 'A', 'M', '1'};
        constexpr uint32_t MaxTextureDimension = 16384;
        constexpr uint32_t MaxMaterialTextures = 256;
        constexpr uint32_t MaxMaterialFlags = 256;
        constexpr uint32_t MaxMaterialParameters = 256;
        constexpr uint32_t MaxSceneEntities = 4096;
        constexpr uint32_t MaxSceneNodes = 8192;
        constexpr uint32_t MaxSceneMeshes = 8192;
        constexpr uint32_t MaxSceneMaterials = 4096;
        constexpr uint32_t MaxSceneLights = 4096;
        constexpr uint32_t MaxSceneColliders = 4096;
        constexpr uint32_t MaxSceneRayTypes = 256;
        constexpr uint32_t MaxSceneShapes = 256;
        constexpr uint32_t MaxSceneConstraints = 4096;
        constexpr uint32_t MaxSceneBones = 8192;
        constexpr uint32_t MaxSceneGroups = 4096;
        constexpr uint32_t MaxSceneGroupNodes = 8192;
        constexpr uint32_t MaxSceneObjectAnimations = 8192;
        constexpr uint32_t MaxSceneAnimationKeys = 65536;
        constexpr uint32_t MaxSceneSkinBones = 8192;
        constexpr uint32_t MaxSceneSkinMappings = 4096;
        constexpr uint32_t MaxSceneSkinMappingBones = 8192;
        constexpr uint32_t MaxSceneComponents = 4096;
        constexpr uint32_t MaxSceneComponentProperties = 4096;

        template<class T>
        class ScopedPointer {
        public:
            ScopedPointer(T*& slot, T* value) : m_slot(slot), m_previous(slot) { m_slot = value; }
            ~ScopedPointer() { m_slot = m_previous; }
            ScopedPointer(const ScopedPointer&) = delete;
            ScopedPointer& operator=(const ScopedPointer&) = delete;

        private:
            T*& m_slot;
            T* m_previous;
        };

        std::string utf8Path(const fs::path& path) {
            const auto utf8 = path.u8string();
            return {utf8.begin(), utf8.end()};
        }

        fs::path pathFromUtf8(std::string_view value) {
            return fs::path(std::u8string(reinterpret_cast<const char8_t*>(value.data()), value.size()));
        }

        std::string_view text(const char* bytes, int32_t size) {
            return bytes && size > 0 ? std::string_view(bytes, size) : std::string_view{};
        }

        int32_t copyText(std::string_view value, char* output, int32_t capacity) {
            if (value.size() > static_cast<size_t>(std::numeric_limits<int32_t>::max())) return -1;
            if (output && capacity > 0)
                std::copy_n(value.data(), std::min(value.size(), static_cast<size_t>(capacity)), output);
            return static_cast<int32_t>(value.size());
        }

        int32_t copyPath(const std::optional<fs::path>& path, char* output, int32_t capacity) {
            if (!path) return -1;
            return copyText(utf8Path(*path), output, capacity);
        }

        class WireReader {
        public:
            explicit WireReader(std::span<const uint8_t> data) : m_data(data) {}

            [[nodiscard]] bool ok() const { return m_ok; }
            [[nodiscard]] size_t remaining() const { return m_data.size() - m_pos; }
            [[nodiscard]] bool finish() const { return m_ok && m_pos == m_data.size(); }
            void fail() { m_ok = false; }

            [[nodiscard]] bool magic() {
                if (remaining() < 4 || m_data[m_pos] != 'P' || m_data[m_pos + 1] != 'B' ||
                    m_data[m_pos + 2] != 'R' || m_data[m_pos + 3] != '1') {
                    fail();
                    return false;
                }
                m_pos += 4;
                return true;
            }

            uint8_t u8() {
                if (remaining() < 1) {
                    fail();
                    return 0;
                }
                return m_data[m_pos++];
            }

            uint32_t u32() {
                if (remaining() < 4) {
                    fail();
                    return 0;
                }
                const uint8_t* p = m_data.data() + m_pos;
                m_pos += 4;
                return static_cast<uint32_t>(p[0]) |
                       (static_cast<uint32_t>(p[1]) << 8) |
                       (static_cast<uint32_t>(p[2]) << 16) |
                       (static_cast<uint32_t>(p[3]) << 24);
            }

            int32_t i32() { return static_cast<int32_t>(u32()); }

            uint64_t u64() {
                const uint64_t low = u32();
                const uint64_t high = u32();
                return low | (high << 32);
            }

            float f32() {
                const uint32_t bits = u32();
                float value = 0.f;
                std::memcpy(&value, &bits, sizeof(value));
                return value;
            }

            bool boolean() {
                const uint8_t value = u8();
                if (value > 1) {
                    fail();
                    return false;
                }
                return value != 0;
            }

            std::string string() {
                const int32_t length = i32();
                if (!m_ok || length < 0 || static_cast<uint32_t>(length) > MaxWireStringBytes ||
                    static_cast<size_t>(length) > remaining()) {
                    fail();
                    return {};
                }
                std::string value(reinterpret_cast<const char*>(m_data.data() + m_pos),
                                  static_cast<size_t>(length));
                m_pos += static_cast<size_t>(length);
                return value;
            }

            void bytes(size_t count, std::vector<uint8_t>& output) {
                if (count > remaining()) {
                    fail();
                    return;
                }
                output.assign(m_data.begin() + static_cast<std::ptrdiff_t>(m_pos),
                              m_data.begin() + static_cast<std::ptrdiff_t>(m_pos + count));
                m_pos += count;
            }

            // Consumes a 4-byte section tag only when it matches; mismatches leave the stream
            // untouched so older payloads without the optional extension keep parsing.
            [[nodiscard]] bool tryTag(const char (&tag)[4]) {
                if (!m_ok || remaining() < 4 ||
                    std::memcmp(m_data.data() + m_pos, tag, 4) != 0)
                    return false;
                m_pos += 4;
                return true;
            }

        private:
            std::span<const uint8_t> m_data;
            size_t m_pos = 0;
            bool m_ok = true;
        };

        bool readCount(WireReader& reader, uint32_t& value, uint32_t maximum) {
            value = reader.u32();
            if (!reader.ok() || value > maximum) {
                reader.fail();
                return false;
            }
            return true;
        }

        core::math::Vector3 readVec3(WireReader& reader) {
            const float x = reader.f32();
            const float y = reader.f32();
            const float z = reader.f32();
            if (!reader.ok() || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
                reader.fail();
                return {0.f, 0.f, 0.f};
            }
            return {x, y, z};
        }

        core::math::Quaternion readQuat(WireReader& reader) {
            const float x = reader.f32();
            const float y = reader.f32();
            const float z = reader.f32();
            const float w = reader.f32();
            if (!reader.ok() || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) ||
                !std::isfinite(w)) {
                reader.fail();
                return {0.f, 0.f, 0.f, 1.f};
            }
            return {x, y, z, w};
        }

        void readTransform(WireReader& reader, core::SceneAssetTransform& transform) {
            transform.position = readVec3(reader);
            transform.rotation = readQuat(reader);
            transform.scale = readVec3(reader);
        }

        core::Idstring readIdstring(WireReader& reader) {
            const std::string value = reader.string();
            // Empty optional references use the zero hash, matching descriptor semantics
            // (an empty name is not the hash of the empty string).
            return value.empty() ? core::Idstring(uint64_t{0}) : core::Idstring(value);
        }

        std::array<float, 16> readMatrix16(WireReader& reader) {
            std::array<float, 16> values{};
            bool finite = true;
            for (auto& value : values) {
                value = reader.f32();
                if (!std::isfinite(value)) finite = false;
            }
            if (!reader.ok() || !finite) {
                reader.fail();
            }
            return values;
        }

        bool readTrack(WireReader& reader, animation::Track& track) {
            track.boneNameHash = reader.u64();

            uint32_t positionCount = 0;
            if (!readCount(reader, positionCount, MaxSceneAnimationKeys)) return false;
            track.positionKeys.reserve(positionCount);
            for (uint32_t i = 0; i < positionCount; ++i) {
                animation::TranslationKey key;
                key.time = reader.f32();
                key.x = reader.f32();
                key.y = reader.f32();
                key.z = reader.f32();
                if (!reader.ok() || !std::isfinite(key.time) || !std::isfinite(key.x) ||
                    !std::isfinite(key.y) || !std::isfinite(key.z)) {
                    reader.fail();
                    return false;
                }
                track.positionKeys.push_back(key);
            }

            uint32_t rotationCount = 0;
            if (!readCount(reader, rotationCount, MaxSceneAnimationKeys)) return false;
            track.rotationKeys.reserve(rotationCount);
            for (uint32_t i = 0; i < rotationCount; ++i) {
                animation::RotationKey key;
                key.time = reader.f32();
                key.x = reader.f32();
                key.y = reader.f32();
                key.z = reader.f32();
                key.w = reader.f32();
                if (!reader.ok() || !std::isfinite(key.time) || !std::isfinite(key.x) ||
                    !std::isfinite(key.y) || !std::isfinite(key.z) || !std::isfinite(key.w)) {
                    reader.fail();
                    return false;
                }
                track.rotationKeys.push_back(key);
            }

            uint32_t scaleCount = 0;
            if (!readCount(reader, scaleCount, MaxSceneAnimationKeys)) return false;
            track.scaleKeys.reserve(scaleCount);
            for (uint32_t i = 0; i < scaleCount; ++i) {
                animation::ScaleKey key;
                key.time = reader.f32();
                key.x = reader.f32();
                key.y = reader.f32();
                key.z = reader.f32();
                if (!reader.ok() || !std::isfinite(key.time) || !std::isfinite(key.x) ||
                    !std::isfinite(key.y) || !std::isfinite(key.z)) {
                    reader.fail();
                    return false;
                }
                track.scaleKeys.push_back(key);
            }

            track.targetName = reader.string();
            const uint8_t interpolation = reader.u8();
            if (!reader.ok() || interpolation > 2) {
                reader.fail();
                return false;
            }
            track.interpolation = static_cast<animation::Interpolation>(interpolation);
            track.startTime = reader.f32();
            track.duration = reader.f32();
            if (!reader.ok() || !std::isfinite(track.startTime) ||
                !std::isfinite(track.duration)) {
                reader.fail();
                return false;
            }
            track.loop = reader.boolean();
            track.enabled = reader.boolean();
            if (!reader.ok()) return false;
            return true;
        }

        bool readSkinning(WireReader& reader, core::SceneAssetSkinning& skin) {
            skin.active = reader.boolean();
            skin.rootBoneNode = readIdstring(reader);
            uint32_t boneCount = 0;
            if (!readCount(reader, boneCount, MaxSceneSkinBones)) return false;
            skin.boneNodes.reserve(boneCount);
            for (uint32_t i = 0; i < boneCount; ++i)
                skin.boneNodes.emplace_back(reader.string());
            if (!reader.ok()) return false;

            uint32_t poseCount = 0;
            if (!readCount(reader, poseCount, MaxSceneSkinBones)) return false;
            if (poseCount != boneCount) return false;
            skin.inverseBindPoses.reserve(poseCount);
            for (uint32_t i = 0; i < poseCount; ++i) {
                const auto pose = readMatrix16(reader);
                if (!reader.ok()) return false;
                skin.inverseBindPoses.push_back(pose);
            }
            skin.globalSkinTransform = readMatrix16(reader);
            if (!reader.ok()) return false;

            uint32_t mappingCount = 0;
            if (!readCount(reader, mappingCount, MaxSceneSkinMappings)) return false;
            skin.boneMappings.reserve(mappingCount);
            for (uint32_t i = 0; i < mappingCount; ++i) {
                uint32_t entryCount = 0;
                if (!readCount(reader, entryCount, MaxSceneSkinMappingBones)) return false;
                std::vector<uint32_t> mapping;
                mapping.reserve(entryCount);
                for (uint32_t j = 0; j < entryCount; ++j) {
                    const uint32_t bone = reader.u32();
                    if (!reader.ok()) return false;
                    if (bone >= boneCount) return false;
                    mapping.push_back(bone);
                }
                skin.boneMappings.push_back(std::move(mapping));
            }

            skin.skinBlend = reader.f32();
            if (!reader.ok() || !std::isfinite(skin.skinBlend)) {
                reader.fail();
                return false;
            }
            return true;
        }

        struct ParsedGeometry {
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
            std::vector<std::array<uint16_t, 3>> triangles;
        };

        bool readGeometryBody(WireReader& reader, ParsedGeometry& out) {
            uint32_t vertexCount = 0;
            if (!readCount(reader, vertexCount, MaxModelVertices) || vertexCount == 0) return false;
            out.vertexCount = vertexCount;
            out.positions.reserve(vertexCount);
            for (uint32_t i = 0; i < vertexCount; ++i) out.positions.push_back(readVec3(reader));
            if (!reader.ok()) return false;

            uint32_t normalCount = 0;
            if (!readCount(reader, normalCount, MaxModelVertices)) return false;
            if (normalCount != 0 && normalCount != vertexCount) return false;
            out.normals.reserve(normalCount);
            for (uint32_t i = 0; i < normalCount; ++i) out.normals.push_back(readVec3(reader));
            if (!reader.ok()) return false;

            uint32_t uvCount = 0;
            if (!readCount(reader, uvCount, MaxModelVertices)) return false;
            if (uvCount != 0 && uvCount != vertexCount) return false;
            out.uvs.reserve(uvCount);
            for (uint32_t i = 0; i < uvCount; ++i) {
                const float u = reader.f32();
                const float v = reader.f32();
                if (!reader.ok() || !std::isfinite(u) || !std::isfinite(v)) {
                    reader.fail();
                    return false;
                }
                out.uvs.emplace_back(u, v);
            }

            uint32_t triangleCount = 0;
            if (!readCount(reader, triangleCount, MaxModelTriangles) || triangleCount == 0)
                return false;
            out.triangles.reserve(triangleCount);
            for (uint32_t i = 0; i < triangleCount; ++i) {
                const uint32_t a = reader.u32();
                const uint32_t b = reader.u32();
                const uint32_t c = reader.u32();
                if (!reader.ok() || a > 0xFFFFu || b > 0xFFFFu || c > 0xFFFFu ||
                    a >= vertexCount || b >= vertexCount || c >= vertexCount) {
                    reader.fail();
                    return false;
                }
                out.triangles.push_back({static_cast<uint16_t>(a), static_cast<uint16_t>(b),
                                          static_cast<uint16_t>(c)});
            }
            if (!reader.ok()) return false;

            if (reader.tryTag(GeometryExtensionTag)) {
                uint32_t binormalCount = 0;
                if (!readCount(reader, binormalCount, MaxModelVertices)) return false;
                if (binormalCount != 0 && binormalCount != vertexCount) return false;
                out.binormals.reserve(binormalCount);
                for (uint32_t i = 0; i < binormalCount; ++i)
                    out.binormals.push_back(readVec3(reader));
                if (!reader.ok()) return false;

                uint32_t tangentCount = 0;
                if (!readCount(reader, tangentCount, MaxModelVertices)) return false;
                if (tangentCount != 0 && tangentCount != vertexCount) return false;
                out.tangents.reserve(tangentCount);
                for (uint32_t i = 0; i < tangentCount; ++i)
                    out.tangents.push_back(readVec3(reader));
                if (!reader.ok()) return false;

                uint32_t blendIndexCount = 0;
                if (!readCount(reader, blendIndexCount, MaxModelVertices)) return false;
                if (blendIndexCount != 0 && blendIndexCount != vertexCount) return false;
                out.blendIndices.reserve(blendIndexCount);
                for (uint32_t i = 0; i < blendIndexCount; ++i) {
                    std::array<uint32_t, 4> indices{};
                    bool valid = true;
                    for (auto& index : indices) {
                        index = reader.u32();
                        if (index > MaxSkinBoneIndex) valid = false;
                    }
                    if (!reader.ok() || !valid) {
                        reader.fail();
                        return false;
                    }
                    out.blendIndices.push_back(indices);
                }

                uint32_t blendWeightCount = 0;
                if (!readCount(reader, blendWeightCount, MaxModelVertices)) return false;
                if (blendWeightCount != 0 && blendWeightCount != vertexCount) return false;
                out.blendWeights.reserve(blendWeightCount);
                for (uint32_t i = 0; i < blendWeightCount; ++i) {
                    std::array<float, 4> weights{};
                    bool finite = true;
                    for (auto& weight : weights) {
                        weight = reader.f32();
                        if (!std::isfinite(weight)) finite = false;
                    }
                    if (!reader.ok() || !finite) {
                        reader.fail();
                        return false;
                    }
                    out.blendWeights.push_back(weights);
                }

                out.hasBones = reader.boolean();
                if (!reader.ok()) return false;
            }
            if (reader.tryTag(GeometryExtensionTag2)) {
                uint32_t uv1Count = 0;
                if (!readCount(reader, uv1Count, MaxModelVertices)) return false;
                if (uv1Count != 0 && uv1Count != vertexCount) return false;
                out.uv1.reserve(uv1Count);
                for (uint32_t i = 0; i < uv1Count; ++i) {
                    const float u = reader.f32();
                    const float v = reader.f32();
                    if (!reader.ok() || !std::isfinite(u) || !std::isfinite(v)) {
                        reader.fail();
                        return false;
                    }
                    out.uv1.push_back({u, v});
                }
                uint32_t colorCount = 0;
                if (!readCount(reader, colorCount, MaxModelVertices)) return false;
                if (colorCount != 0 && colorCount != vertexCount) return false;
                out.colors.reserve(colorCount);
                for (uint32_t i = 0; i < colorCount; ++i) {
                    std::array<float, 4> color{};
                    for (float& c : color) {
                        c = reader.f32();
                        if (!std::isfinite(c)) {
                            reader.fail();
                            return false;
                        }
                    }
                    out.colors.push_back(color);
                }
                if (!reader.ok()) return false;
            }
            return reader.ok();
        }

        void assignSceneGeometry(ParsedGeometry&& parsed,
                                 core::SceneAssetGeometry& geometry,
                                 core::SceneAssetTopology& topology) {
            geometry.vertexCount = parsed.vertexCount;
            geometry.positions = std::move(parsed.positions);
            geometry.normals = std::move(parsed.normals);
            geometry.uvs = std::move(parsed.uvs);
            geometry.uv1 = std::move(parsed.uv1);
            geometry.colors = std::move(parsed.colors);
            geometry.binormals = std::move(parsed.binormals);
            geometry.tangents = std::move(parsed.tangents);
            geometry.blendIndices = std::move(parsed.blendIndices);
            geometry.blendWeights = std::move(parsed.blendWeights);
            geometry.hasBones = parsed.hasBones;
            topology.faces.clear();
            topology.faces.reserve(parsed.triangles.size());
            for (const auto& triangle : parsed.triangles)
                topology.faces.push_back({triangle[0], triangle[1], triangle[2]});
        }

        bool validateSceneRenderAtoms(const std::vector<core::SceneAssetRenderAtom>& atoms,
                                      bool hasGeometry, uint32_t vertexCount,
                                      uint32_t indexCount, uint32_t materialSlots) {
            if (atoms.size() > MaxSceneMaterials) return false;
            if (materialSlots > 0 && atoms.size() > materialSlots) return false;
            for (const auto& atom : atoms) {
                if (atom.triangleCount == 0 || atom.triangleCount > MaxModelTriangles)
                    return false;
                if (atom.baseIndex % 3u != 0) return false;
                if (hasGeometry) {
                    if (atom.baseVertex >= vertexCount) return false;
                    if (atom.geometrySliceLength > vertexCount) return false;
                    if (atom.geometrySliceLength != 0 &&
                        static_cast<uint64_t>(atom.baseVertex) + atom.geometrySliceLength >
                            vertexCount)
                        return false;
                } else {
                    if (atom.baseVertex >= MaxModelVertices ||
                        atom.geometrySliceLength > MaxModelVertices ||
                        (atom.geometrySliceLength != 0 &&
                         static_cast<uint64_t>(atom.baseVertex) + atom.geometrySliceLength >
                             MaxModelVertices))
                        return false;
                }
                if (static_cast<uint64_t>(atom.baseIndex) +
                        static_cast<uint64_t>(atom.triangleCount) * 3u >
                    indexCount)
                    return false;
                if (materialSlots > 0 && atom.materialId >= materialSlots) return false;
            }
            return true;
        }

        bool readMaterialBody(WireReader& reader, core::SceneAssetMaterial& out) {
            const std::string name = reader.string();
            if (!reader.ok()) return false;
            out.name = core::Idstring(name);
            out.templateHash = reader.u64();
            uint32_t textureCount = 0;
            if (!readCount(reader, textureCount, MaxMaterialTextures)) return false;
            out.textures.reserve(textureCount);
            for (uint32_t i = 0; i < textureCount; ++i) {
                std::string slot = reader.string();
                std::string path = reader.string();
                if (!reader.ok()) return false;
                out.textures.emplace_back(std::move(slot), std::move(path));
            }
            out.intensity = reader.f32();
            out.alphaRef = reader.f32();
            out.colorPass = reader.boolean();
            if (!reader.ok() || !std::isfinite(out.intensity) || !std::isfinite(out.alphaRef)) {
                reader.fail();
                return false;
            }
            if (reader.tryTag(MaterialExtensionTag)) {
                out.shader = reader.string();
                uint32_t flagCount = 0;
                if (!readCount(reader, flagCount, MaxMaterialFlags)) return false;
                out.flags.reserve(flagCount);
                for (uint32_t i = 0; i < flagCount; ++i) {
                    out.flags.push_back(reader.string());
                    if (!reader.ok()) return false;
                }
                uint32_t paramCount = 0;
                if (!readCount(reader, paramCount, MaxMaterialParameters)) return false;
                out.params.reserve(paramCount);
                for (uint32_t i = 0; i < paramCount; ++i) {
                    core::MaterialParamValue param;
                    param.name = reader.string();
                    param.components = reader.u8();
                    if (!reader.ok() || param.components < 1 || param.components > 4) {
                        reader.fail();
                        return false;
                    }
                    for (uint8_t c = 0; c < param.components; ++c) {
                        param.values[c] = reader.f32();
                        if (!std::isfinite(param.values[c])) {
                            reader.fail();
                            return false;
                        }
                    }
                    out.params.push_back(std::move(param));
                }
                if (!reader.ok()) return false;
            }
            return true;
        }

        std::optional<uint64_t> textureBytesPerPixel(std::string_view format) {
            if (format == "rgba8" || format == "bgra8") return 4;
            if (format == "rgb8") return 3;
            if (format == "r8") return 1;
            if (format == "rgba32f") return 16;
            return std::nullopt;
        }

        bool readTextureBody(WireReader& reader, BuiltTexture& out) {
            out.format = reader.string();
            out.width = reader.u32();
            out.height = reader.u32();
            const uint32_t byteCount = reader.u32();
            if (!reader.ok() || out.width == 0 || out.width > MaxTextureDimension ||
                out.height == 0 || out.height > MaxTextureDimension)
                return false;
            const auto bytesPerPixel = textureBytesPerPixel(out.format);
            if (!bytesPerPixel) return false;
            const uint64_t expected = static_cast<uint64_t>(out.width) * out.height * *bytesPerPixel;
            if (expected > MaxBuiltResourcePayloadBytes ||
                static_cast<uint64_t>(byteCount) != expected)
                return false;
            reader.bytes(byteCount, out.pixels);
            return reader.ok();
        }

        std::optional<render::model::ModelAsset> parseModelBody(WireReader& reader) {
            render::model::ModelAsset asset;
            const std::string name = reader.string();
            if (!reader.ok()) return std::nullopt;
            ParsedGeometry parsed;
            if (!readGeometryBody(reader, parsed)) return std::nullopt;

            struct Slot {
                std::string name;
                uint32_t firstTriangle = 0;
                uint32_t triangleCount = 0;
            };
            uint32_t slotCount = 0;
            if (!readCount(reader, slotCount, 4096) || slotCount == 0) return std::nullopt;
            std::vector<Slot> slots;
            slots.reserve(slotCount);
            for (uint32_t i = 0; i < slotCount; ++i) {
                Slot slot;
                slot.name = reader.string();
                slot.firstTriangle = reader.u32();
                slot.triangleCount = reader.u32();
                if (!reader.ok() ||
                    static_cast<uint64_t>(slot.firstTriangle) + slot.triangleCount >
                        parsed.triangles.size())
                    return std::nullopt;
                slots.push_back(std::move(slot));
            }

            const uint64_t nameHash = core::math::Hash64::hashString(name, 0);
            render::model::GeometryData geometry;
            geometry.vertexCount = parsed.vertexCount;
            geometry.positions = std::move(parsed.positions);
            geometry.normals = std::move(parsed.normals);
            geometry.uvs = std::move(parsed.uvs);
            geometry.uv1 = std::move(parsed.uv1);
            geometry.colors = std::move(parsed.colors);
            geometry.binormals = std::move(parsed.binormals);
            geometry.tangents = std::move(parsed.tangents);
            geometry.blendIndices = std::move(parsed.blendIndices);
            geometry.blendWeights = std::move(parsed.blendWeights);
            geometry.hasBones = parsed.hasBones;
            geometry.hashName = nameHash;

            core::math::Vector3 boundsMin{0.f, 0.f, 0.f};
            core::math::Vector3 boundsMax{0.f, 0.f, 0.f};
            bool firstPosition = true;
            for (const auto& position : geometry.positions) {
                if (firstPosition) {
                    boundsMin = boundsMax = position;
                    firstPosition = false;
                } else {
                    boundsMin.x = std::min(boundsMin.x, position.x);
                    boundsMin.y = std::min(boundsMin.y, position.y);
                    boundsMin.z = std::min(boundsMin.z, position.z);
                    boundsMax.x = std::max(boundsMax.x, position.x);
                    boundsMax.y = std::max(boundsMax.y, position.y);
                    boundsMax.z = std::max(boundsMax.z, position.z);
                }
            }

            render::model::TopologyData topology;
            topology.faces.reserve(parsed.triangles.size());
            for (const auto& triangle : parsed.triangles)
                topology.faces.push_back({triangle[0], triangle[1], triangle[2]});
            topology.hashName = nameHash;

            render::model::Object3DData object;
            object.hashName = nameHash;

            render::model::ModelSectionData section;
            section.object3d = object;
            section.version = 1;
            section.passthroughGPId = 0;
            section.topologyIPId = 0;
            section.materialGroupId = 0;
            section.boundsMin = boundsMin;
            section.boundsMax = boundsMax;
            for (const auto& position : geometry.positions) {
                section.boundingRadius = std::max(
                    section.boundingRadius,
                    std::sqrt(position.x * position.x + position.y * position.y +
                              position.z * position.z));
            }

            render::model::MaterialGroupData group;
            group.materialIds.reserve(slots.size());
            section.renderAtoms.reserve(slots.size());
            for (size_t i = 0; i < slots.size(); ++i) {
                render::model::RenderAtom atom;
                atom.baseVertex = 0;
                atom.triangleCount = slots[i].triangleCount;
                atom.baseIndex = slots[i].firstTriangle * 3u;
                atom.geometrySliceLength = geometry.vertexCount;
                atom.materialId = static_cast<uint32_t>(i);
                section.renderAtoms.push_back(atom);

                const uint32_t materialChunkId = static_cast<uint32_t>(i + 1);
                group.materialIds.push_back(materialChunkId);
                render::model::MaterialData material;
                material.hashName = core::math::Hash64::hashString(slots[i].name, 0);
                asset.materials.emplace(materialChunkId, material);
            }

            asset.geometries.emplace(0u, std::move(geometry));
            asset.topologies.emplace(0u, std::move(topology));
            asset.passthroughs.emplace(0u, render::model::PassthroughGPData{0u, 0u});
            asset.objects.emplace(0u, object);
            asset.models.emplace(0u, std::move(section));
            asset.materialGroups.emplace(0u, std::move(group));
            return asset;
        }

        bool readSceneProperty(WireReader& reader, core::SceneProperty& property) {
            property.name = reader.string();
            if (!reader.ok()) return false;
            const uint8_t kind = reader.u8();
            if (!reader.ok()) return false;
            switch (kind) {
            case 0:
                property.value = reader.boolean();
                break;
            case 1:
                property.value = static_cast<int64_t>(reader.u64());
                break;
            case 2: {
                const float value = reader.f32();
                if (!reader.ok() || !std::isfinite(value)) {
                    reader.fail();
                    return false;
                }
                property.value = value;
                break;
            }
            case 3:
                property.value = reader.string();
                break;
            case 4:
                property.value = readVec3(reader);
                break;
            case 5:
                property.value = core::SceneEntityRef{reader.u32()};
                break;
            default:
                reader.fail();
                return false;
            }
            return reader.ok();
        }

        std::optional<core::SceneAsset> parseSceneBody(WireReader& reader) {
            core::SceneAsset asset;
            const uint8_t kind = reader.u8();
            if (!reader.ok() || kind > 2) return std::nullopt;
            asset.kind = static_cast<core::SceneAssetKind>(kind);
            asset.sourcePath = reader.string();
            if (!reader.ok()) return std::nullopt;

            uint32_t materialCount = 0;
            if (!readCount(reader, materialCount, MaxSceneMaterials)) return std::nullopt;
            asset.materials.reserve(materialCount);
            for (uint32_t i = 0; i < materialCount; ++i) {
                core::SceneAssetMaterial material;
                if (!readMaterialBody(reader, material)) return std::nullopt;
                asset.materials.push_back(std::move(material));
            }

            uint32_t groupCount = 0;
            if (!readCount(reader, groupCount, MaxSceneMaterials)) return std::nullopt;
            asset.materialGroups.reserve(groupCount);
            for (uint32_t i = 0; i < groupCount; ++i) {
                core::SceneAssetMaterialGroup group;
                group.name = readIdstring(reader);
                group.enabled = reader.boolean();
                uint32_t nodeCount = 0;
                if (!readCount(reader, nodeCount, MaxSceneNodes)) return std::nullopt;
                group.nodes.reserve(nodeCount);
                for (uint32_t n = 0; n < nodeCount; ++n)
                    group.nodes.emplace_back(reader.string());
                if (!reader.ok()) return std::nullopt;
                asset.materialGroups.push_back(std::move(group));
            }

            uint32_t entityCount = 0;
            if (!readCount(reader, entityCount, MaxSceneEntities)) return std::nullopt;
            asset.entities.reserve(entityCount);
            for (uint32_t ei = 0; ei < entityCount; ++ei) {
                core::SceneAssetEntity entity;
                entity.id = readIdstring(reader);
                entity.sourcePath = reader.string();
                entity.position = readVec3(reader);
                entity.rotation = readQuat(reader);
                entity.slot = reader.i32();
                entity.hasCharacterExtension = reader.boolean();
                entity.visualSuppressed = reader.boolean();
                entity.hasGraphics = reader.boolean();
                entity.animationStateMachine = reader.string();
                entity.animationDef = reader.string();
                entity.orientationNode = reader.string();
                entity.sequenceManagerResource = reader.string();
                entity.materialConfigResource = reader.string();
                readTransform(reader, entity.root);
                if (!reader.ok()) return std::nullopt;

                uint32_t nodeCount = 0;
                if (!readCount(reader, nodeCount, MaxSceneNodes)) return std::nullopt;
                entity.nodes.reserve(nodeCount);
                for (uint32_t ni = 0; ni < nodeCount; ++ni) {
                    core::SceneAssetNode node;
                    node.name = readIdstring(reader);
                    node.parentIndex = reader.i32();
                    if (!reader.ok() || node.parentIndex < -1 ||
                        node.parentIndex >= static_cast<int32_t>(nodeCount))
                        return std::nullopt;
                    readTransform(reader, node.local);
                    node.visible = reader.boolean();
                    node.shadowCaster = reader.boolean();
                    node.lodGroup = reader.i32();
                    node.lodIndex = reader.i32();
                    node.maxDistance = reader.f32();
                    if (!reader.ok() || !std::isfinite(node.maxDistance)) return std::nullopt;
                    entity.nodes.push_back(std::move(node));
                }

                uint32_t meshCount = 0;
                if (!readCount(reader, meshCount, MaxSceneMeshes)) return std::nullopt;
                entity.meshes.reserve(meshCount);
                for (uint32_t mi = 0; mi < meshCount; ++mi) {
                    core::SceneAssetMesh mesh;
                    mesh.node = readIdstring(reader);
                    mesh.resource = reader.string();
                    mesh.sectionIndex = reader.u32();
                    const bool hasGeometry = reader.boolean();
                    if (!reader.ok()) return std::nullopt;
                    if (hasGeometry) {
                        ParsedGeometry geometry;
                        if (!readGeometryBody(reader, geometry)) return std::nullopt;
                        assignSceneGeometry(std::move(geometry), mesh.geometry, mesh.topology);
                    }
                    readTransform(reader, mesh.local);
                    mesh.enabled = reader.boolean();
                    mesh.linkNode = reader.boolean();
                    mesh.shadowCaster = reader.boolean();
                    mesh.lodGroup = reader.i32();
                    mesh.lodIndex = reader.i32();
                    mesh.maxDistance = reader.f32();
                    if (!reader.ok() || !std::isfinite(mesh.maxDistance)) return std::nullopt;
                    uint32_t atomCount = 0;
                    if (!readCount(reader, atomCount, MaxSceneMaterials)) return std::nullopt;
                    mesh.atomMaterials.reserve(atomCount);
                    for (uint32_t ai = 0; ai < atomCount; ++ai) {
                        core::SceneAssetMaterial material;
                        if (!readMaterialBody(reader, material)) return std::nullopt;
                        mesh.atomMaterials.push_back(std::move(material));
                    }
                    uint32_t materialResourceCount = 0;
                    if (!readCount(reader, materialResourceCount, MaxSceneMaterials))
                        return std::nullopt;
                    mesh.materialResources.reserve(materialResourceCount);
                    for (uint32_t ri = 0; ri < materialResourceCount; ++ri) {
                        mesh.materialResources.push_back(reader.string());
                    }
                    if (!reader.ok()) return std::nullopt;
                    if (!readSkinning(reader, mesh.skin)) return std::nullopt;
                    if (reader.tryTag(RenderAtomsTag)) {
                        uint32_t renderAtomCount = 0;
                        if (!readCount(reader, renderAtomCount, MaxSceneMaterials)) return std::nullopt;
                        mesh.renderAtoms.reserve(renderAtomCount);
                        for (uint32_t ai = 0; ai < renderAtomCount; ++ai) {
                            core::SceneAssetRenderAtom atom;
                            atom.baseVertex = reader.u32();
                            atom.triangleCount = reader.u32();
                            atom.baseIndex = reader.u32();
                            atom.geometrySliceLength = reader.u32();
                            atom.materialId = reader.u32();
                            if (!reader.ok()) return std::nullopt;
                            mesh.renderAtoms.push_back(atom);
                        }
                        const uint32_t materialSlots = static_cast<uint32_t>(
                            std::max(mesh.atomMaterials.size(), mesh.materialResources.size()));
                        const uint32_t vertexCount = mesh.geometry.vertexCount != 0
                                                         ? mesh.geometry.vertexCount
                                                         : static_cast<uint32_t>(
                                                               mesh.geometry.positions.size());
                        const uint32_t indexCount = hasGeometry
                                                        ? static_cast<uint32_t>(
                                                              mesh.topology.faces.size() * 3u)
                                                        : MaxModelTriangles * 3u;
                        if (!validateSceneRenderAtoms(mesh.renderAtoms, hasGeometry,
                                                      vertexCount, indexCount, materialSlots))
                            return std::nullopt;
                    }
                    entity.meshes.push_back(std::move(mesh));
                }

                uint32_t lightCount = 0;
                if (!readCount(reader, lightCount, MaxSceneLights)) return std::nullopt;
                entity.lights.reserve(lightCount);
                for (uint32_t li = 0; li < lightCount; ++li) {
                    core::SceneAssetLight light;
                    light.node = readIdstring(reader);
                    const int32_t lightKind = reader.i32();
                    if (!reader.ok() || lightKind < 0 ||
                        lightKind > static_cast<int32_t>(core::SceneAssetLightKind::Spot))
                        return std::nullopt;
                    light.kind = static_cast<core::SceneAssetLightKind>(lightKind);
                    light.enabled = reader.boolean();
                    light.color = readVec3(reader);
                    light.multiplier = reader.f32();
                    light.nearRange = reader.f32();
                    light.farRange = reader.f32();
                    light.spotAngleStartDeg = reader.f32();
                    light.spotAngleEndDeg = reader.f32();
                    light.specular = reader.boolean();
                    light.shadowCaster = reader.boolean();
                    if (!reader.ok() || !std::isfinite(light.multiplier) ||
                        !std::isfinite(light.nearRange) || !std::isfinite(light.farRange) ||
                        !std::isfinite(light.spotAngleStartDeg) ||
                        !std::isfinite(light.spotAngleEndDeg))
                        return std::nullopt;
                    entity.lights.push_back(std::move(light));
                }

                uint32_t colliderCount = 0;
                if (!readCount(reader, colliderCount, MaxSceneColliders)) return std::nullopt;
                entity.colliders.reserve(colliderCount);
                for (uint32_t ci = 0; ci < colliderCount; ++ci) {
                    core::SceneAssetCollider collider;
                    collider.name = readIdstring(reader);
                    collider.attachNode = readIdstring(reader);
                    collider.hasAttachNode = reader.boolean();
                    collider.templateName = reader.string();
                    collider.collisionClass = reader.string();
                    collider.collisionGroup = reader.i32();
                    collider.collidesWithMask = reader.u32();
                    collider.hasCollisionGroups = reader.boolean();
                    collider.enabled = reader.boolean();
                    collider.dynamic = reader.boolean();
                    collider.noCollision = reader.boolean();
                    collider.keyframed = reader.boolean();
                    collider.editorOnly = reader.boolean();
                    collider.collidesWithMover = reader.boolean();
                    if (!reader.ok()) return std::nullopt;
                    uint32_t rayCount = 0;
                    if (!readCount(reader, rayCount, MaxSceneRayTypes)) return std::nullopt;
                    collider.rayTypes.reserve(rayCount);
                    for (uint32_t ri = 0; ri < rayCount; ++ri) collider.rayTypes.push_back(reader.u64());
                    uint32_t removedCount = 0;
                    if (!readCount(reader, removedCount, MaxSceneRayTypes)) return std::nullopt;
                    collider.removedRayTypes.reserve(removedCount);
                    for (uint32_t ri = 0; ri < removedCount; ++ri)
                        collider.removedRayTypes.push_back(reader.u64());
                    if (!reader.ok()) return std::nullopt;
                    collider.friction = reader.f32();
                    collider.restitution = reader.f32();
                    collider.linearDamping = reader.f32();
                    collider.angularDamping = reader.f32();
                    collider.givesStandingVelocity = reader.boolean();
                    collider.takesMoverForce = reader.boolean();
                    collider.sweep = reader.boolean();
                    collider.twoSided = reader.boolean();
                    collider.collidesWithWheels = reader.boolean();
                    collider.getStandingWeight = reader.boolean();
                    collider.minorBody = reader.boolean();
                    collider.findable = reader.boolean();
                    collider.editable = reader.boolean();
                    collider.collidesWithCloth = reader.boolean();
                    collider.hardware = reader.boolean();
                    collider.synchronized = reader.boolean();
                    collider.collisionScriptFilter = reader.i32();
                    collider.collisionScriptQuietTime = reader.f32();
                    collider.windCoefficient = reader.f32();
                    collider.waterDensity = reader.f32();
                    if (!reader.ok() || !std::isfinite(collider.friction) ||
                        !std::isfinite(collider.restitution) ||
                        !std::isfinite(collider.linearDamping) ||
                        !std::isfinite(collider.angularDamping) ||
                        !std::isfinite(collider.collisionScriptQuietTime) ||
                        !std::isfinite(collider.windCoefficient) ||
                        !std::isfinite(collider.waterDensity)) {
                        reader.fail();
                        return std::nullopt;
                    }
                    if (reader.tryTag(ColliderTriggerTag))
                        collider.isTrigger = true;
                    uint32_t shapeCount = 0;
                    if (!readCount(reader, shapeCount, MaxSceneShapes)) return std::nullopt;
                    collider.shapes.reserve(shapeCount);
                    for (uint32_t si = 0; si < shapeCount; ++si) {
                        core::SceneAssetColliderShapeDesc shape;
                        const int32_t shapeKind = reader.i32();
                        if (!reader.ok() || shapeKind < 0 ||
                            shapeKind > static_cast<int32_t>(
                                           core::SceneAssetColliderShape::Unsupported))
                            return std::nullopt;
                        shape.shape = static_cast<core::SceneAssetColliderShape>(shapeKind);
                        shape.geometryNode = readIdstring(reader);
                        shape.center = readVec3(reader);
                        shape.halfExtents = readVec3(reader);
                        shape.radius = reader.f32();
                        shape.halfHeight = reader.f32();
                        if (!reader.ok() || !std::isfinite(shape.radius) ||
                            !std::isfinite(shape.halfHeight))
                            return std::nullopt;
                        shape.rotation = readQuat(reader);
                        shape.geometryScale = readVec3(reader);
                        shape.mass = reader.f32();
                        if (!reader.ok() || !std::isfinite(shape.mass)) return std::nullopt;
                        if (reader.tryTag(ColliderGeometryTag)) {
                            if (shape.shape != core::SceneAssetColliderShape::TriangleMesh &&
                                shape.shape != core::SceneAssetColliderShape::ConvexHull) {
                                reader.fail();
                                return std::nullopt;
                            }
                            ParsedGeometry geometry;
                            if (!readGeometryBody(reader, geometry)) return std::nullopt;
                            assignSceneGeometry(std::move(geometry), shape.geometry,
                                                shape.topology);
                        }
                        collider.shapes.push_back(std::move(shape));
                    }
                    entity.colliders.push_back(std::move(collider));
                }

                uint32_t constraintCount = 0;
                if (!readCount(reader, constraintCount, MaxSceneConstraints))
                    return std::nullopt;
                entity.constraints.reserve(constraintCount);
                for (uint32_t ci = 0; ci < constraintCount; ++ci) {
                    core::SceneAssetConstraint constraint;
                    constraint.name = readIdstring(reader);
                    constraint.type = reader.string();
                    constraint.bodyA = reader.string();
                    constraint.bodyB = reader.string();
                    constraint.pivotNode = readIdstring(reader);
                    constraint.twistAxisNode = readIdstring(reader);
                    constraint.twistAxisKind = reader.u8();
                    constraint.planeAxisNode = readIdstring(reader);
                    constraint.planeAxisKind = reader.u8();
                    constraint.twistMin = reader.f32();
                    constraint.twistMax = reader.f32();
                    constraint.coneY = reader.f32();
                    constraint.coneZ = reader.f32();
                    constraint.minAngle = reader.f32();
                    constraint.maxAngle = reader.f32();
                    constraint.minRestitution = reader.f32();
                    constraint.maxRestitution = reader.f32();
                    constraint.damping = reader.f32();
                    constraint.springConstant = reader.f32();
                    constraint.twistFreedom = reader.f32();
                    constraint.coneFreedom = reader.f32();
                    constraint.projection = reader.f32();
                    constraint.enabled = reader.boolean();
                    if (!reader.ok() || !std::isfinite(constraint.twistMin) ||
                        !std::isfinite(constraint.twistMax) || !std::isfinite(constraint.coneY) ||
                        !std::isfinite(constraint.coneZ) || !std::isfinite(constraint.minAngle) ||
                        !std::isfinite(constraint.maxAngle) ||
                        !std::isfinite(constraint.minRestitution) ||
                        !std::isfinite(constraint.maxRestitution) ||
                        !std::isfinite(constraint.damping) ||
                        !std::isfinite(constraint.springConstant) ||
                        !std::isfinite(constraint.twistFreedom) ||
                        !std::isfinite(constraint.coneFreedom) ||
                        !std::isfinite(constraint.projection)) {
                        reader.fail();
                        return std::nullopt;
                    }
                    entity.constraints.push_back(std::move(constraint));
                }

                uint32_t boneCount = 0;
                if (!readCount(reader, boneCount, MaxSceneBones)) return std::nullopt;
                entity.skeletonBones.reserve(boneCount);
                for (uint32_t bi = 0; bi < boneCount; ++bi) {
                    core::SceneAssetBone bone;
                    bone.name = readIdstring(reader);
                    bone.parentIndex = reader.i32();
                    if (!reader.ok() || bone.parentIndex < -1 ||
                        bone.parentIndex >= static_cast<int32_t>(boneCount)) {
                        reader.fail();
                        return std::nullopt;
                    }
                    bone.localTransform = readMatrix16(reader);
                    if (!reader.ok()) return std::nullopt;
                    entity.skeletonBones.push_back(bone);
                }

                uint32_t graphicGroupCount = 0;
                if (!readCount(reader, graphicGroupCount, MaxSceneGroups))
                    return std::nullopt;
                entity.graphicGroups.reserve(graphicGroupCount);
                for (uint32_t gi = 0; gi < graphicGroupCount; ++gi) {
                    core::SceneAssetGraphicGroup group;
                    group.name = readIdstring(reader);
                    group.enabled = reader.boolean();
                    uint32_t memberCount = 0;
                    if (!readCount(reader, memberCount, MaxSceneGroupNodes))
                        return std::nullopt;
                    group.nodes.reserve(memberCount);
                    for (uint32_t mi = 0; mi < memberCount; ++mi)
                        group.nodes.emplace_back(reader.string());
                    if (!reader.ok()) return std::nullopt;
                    entity.graphicGroups.push_back(std::move(group));
                }

                uint32_t animationGroupCount = 0;
                if (!readCount(reader, animationGroupCount, MaxSceneGroups))
                    return std::nullopt;
                entity.animationGroups.reserve(animationGroupCount);
                for (uint32_t gi = 0; gi < animationGroupCount; ++gi) {
                    core::SceneAssetAnimationGroup group;
                    group.name = readIdstring(reader);
                    uint32_t memberCount = 0;
                    if (!readCount(reader, memberCount, MaxSceneGroupNodes))
                        return std::nullopt;
                    group.nodes.reserve(memberCount);
                    for (uint32_t mi = 0; mi < memberCount; ++mi)
                        group.nodes.emplace_back(reader.string());
                    if (!reader.ok()) return std::nullopt;
                    entity.animationGroups.push_back(std::move(group));
                }

                uint32_t objectAnimationCount = 0;
                if (!readCount(reader, objectAnimationCount, MaxSceneObjectAnimations))
                    return std::nullopt;
                entity.objectAnimations.reserve(objectAnimationCount);
                for (uint32_t ai = 0; ai < objectAnimationCount; ++ai) {
                    core::SceneAssetObjectAnimation animation;
                    animation.node = readIdstring(reader);
                    if (!readTrack(reader, animation.position) ||
                        !readTrack(reader, animation.rotation)) {
                        return std::nullopt;
                    }
                    if (!reader.ok()) return std::nullopt;
                    entity.objectAnimations.push_back(std::move(animation));
                }

                // Optional trailing extension: localId/parentLocalId/component descriptors.
                // Older payloads end after objectAnimations and keep the defaults.
                if (reader.tryTag(EntityExtensionTag)) {
                    entity.localId = reader.u32();
                    entity.parentLocalId = reader.u32();
                    uint32_t componentCount = 0;
                    if (!readCount(reader, componentCount, MaxSceneComponents))
                        return std::nullopt;
                    entity.components.reserve(componentCount);
                    for (uint32_t ci = 0; ci < componentCount; ++ci) {
                        core::SceneComponentDesc component;
                        component.type = reader.string();
                        if (!reader.ok()) return std::nullopt;
                        uint32_t propertyCount = 0;
                        if (!readCount(reader, propertyCount, MaxSceneComponentProperties))
                            return std::nullopt;
                        component.properties.reserve(propertyCount);
                        for (uint32_t pi = 0; pi < propertyCount; ++pi) {
                            core::SceneProperty property;
                            if (!readSceneProperty(reader, property)) return std::nullopt;
                            component.properties.push_back(std::move(property));
                        }
                        entity.components.push_back(std::move(component));
                    }
                    if (!reader.ok()) return std::nullopt;
                }

                // Optional nested-prefab extension (ENX2). Older payloads have no tag here.
                if (reader.tryTag(EntityPrefabExtensionTag)) {
                    entity.prefabUri = reader.string();
                    uint32_t overrideCount = 0;
                    if (!readCount(reader, overrideCount, MaxSceneComponentProperties))
                        return std::nullopt;
                    entity.prefabOverrides.reserve(overrideCount);
                    for (uint32_t oi = 0; oi < overrideCount; ++oi) {
                        core::SceneProperty property;
                        if (!readSceneProperty(reader, property)) return std::nullopt;
                        entity.prefabOverrides.push_back(std::move(property));
                    }
                }

                asset.entities.push_back(std::move(entity));
            }
            // Optional asset-level metadata (title/group). Older payloads end after entities.
            if (reader.tryTag(SceneAssetMetaTag)) {
                asset.title = reader.string();
                asset.group = reader.string();
                if (!reader.ok()) return std::nullopt;
            }
            return asset;
        }

        std::optional<BuiltResource> parseBuiltResource(ResourceType type,
                                                         std::span<const uint8_t> payload) {
            if (payload.empty() || payload.size() > MaxBuiltResourcePayloadBytes)
                return std::nullopt;
            if (type != ResourceType::Model && type != ResourceType::Texture &&
                type != ResourceType::Material && type != ResourceType::Scene &&
                type != ResourceType::Prefab)
                return std::nullopt;
            WireReader reader(payload);
            if (!reader.magic()) return std::nullopt;
            BuiltResource result;
            result.type = type;
            switch (type) {
            case ResourceType::Model: {
                auto model = parseModelBody(reader);
                if (!model || !reader.finish()) return std::nullopt;
                result.model = std::move(*model);
                break;
            }
            case ResourceType::Texture: {
                BuiltTexture texture;
                if (!readTextureBody(reader, texture) || !reader.finish())
                    return std::nullopt;
                result.texture = std::move(texture);
                break;
            }
            case ResourceType::Material: {
                core::SceneAssetMaterial material;
                if (!readMaterialBody(reader, material) || !reader.finish())
                    return std::nullopt;
                result.material = std::move(material);
                break;
            }
            case ResourceType::Scene:
            case ResourceType::Prefab: {
                auto scene = parseSceneBody(reader);
                if (!scene || !reader.finish()) return std::nullopt;
                if (type == ResourceType::Prefab && scene->kind != core::SceneAssetKind::Prefab)
                    return std::nullopt;
                result.scene = std::move(*scene);
                break;
            }
            default:
                return std::nullopt;
            }
            return result;
        }

        template<class Callback>
        auto mountNative(Callback&& callback) noexcept
                -> std::invoke_result_t<Callback, MountCallFrame&> {
            using Result = std::invoke_result_t<Callback, MountCallFrame&>;
            if (activeMountCall) {
                try {
                    return callback(*activeMountCall);
                } catch (const std::exception& error) {
                    std::cerr << "[C#] mount native call failed: " << error.what() << '\n';
                } catch (...) {
                    std::cerr << "[C#] mount native call failed\n";
                }
            }
            if constexpr (!std::is_void_v<Result>) return Result{};
        }

        void bindMountNatives(Coral::ManagedAssembly& api) {
            const auto add = [&api](std::string_view className, std::string_view name, auto function) {
                api.AddInternalCall(className, name, reinterpret_cast<void*>(+function));
            };
            add("Petrol.Native", "LogNative", [](const char* bytes, int32_t size) {
                std::cout << "[C#] " << text(bytes, size) << '\n';
            });
            add("Petrol.Native", "RequestReloadNative", [] {});
            add("Petrol.MountNative", "IsAppInstalledNative", [](uint32_t appId) {
                return mountNative([&](const MountCallFrame& frame) -> int32_t {
                    return frame.discovery && frame.discovery->isAppInstalled(appId) ? 1 : 0;
                });
            });
            add("Petrol.MountNative", "GetAppDirectoryNative", [](uint32_t appId, char* output, int32_t capacity) {
                return mountNative([&](const MountCallFrame& frame) -> int32_t {
                    if (!frame.discovery) return -1;
                    return copyPath(frame.discovery->getAppDirectory(appId), output, capacity);
                });
            });
            add("Petrol.MountNative", "GetOverrideDirectoryNative",
                [](const char* mountId, int32_t mountIdSize, char* output, int32_t capacity) {
                    return mountNative([&](const MountCallFrame& frame) -> int32_t {
                        if (!frame.discovery) return -1;
                        return copyPath(frame.discovery->overridePath(text(mountId, mountIdSize)), output, capacity);
                    });
                });
            add("Petrol.MountNative", "AddAssetNative",
                [](const char* path, int32_t pathSize, const char* extension, int32_t extensionSize,
                   const uint8_t* bytes, int32_t byteCount) {
                    return mountNative([&](MountCallFrame& frame) -> int32_t {
                        if (!frame.registrations || byteCount < 0) return 0;
                        const auto pathText = text(path, pathSize);
                        const auto extensionText = text(extension, extensionSize);
                        if (pathText.empty() || extensionText.empty()) return 0;
                        if (byteCount > 0 && !bytes) return 0;
                        detail::MountRegistration registration;
                        registration.path = std::string(pathText);
                        registration.extension = std::string(extensionText);
                        if (byteCount > 0) registration.bytes.assign(bytes, bytes + byteCount);
                        frame.registrations->push_back(std::move(registration));
                        return 1;
                    });
                });
            add("Petrol.MountNative", "RegisterLoaderNative",
                [](const char* path, int32_t pathSize, const char* extension, int32_t extensionSize,
                   int32_t resourceType, int32_t loaderId) {
                    return mountNative([&](MountCallFrame& frame) -> int32_t {
                        if (!frame.registrations || loaderId < 0 || resourceType < 0 ||
                            resourceType > static_cast<int32_t>(ResourceType::Prefab))
                            return 0;
                        const auto pathText = text(path, pathSize);
                        const auto extensionText = text(extension, extensionSize);
                        if (pathText.empty() || extensionText.empty()) return 0;
                        detail::MountRegistration registration;
                        registration.path = std::string(pathText);
                        registration.extension = std::string(extensionText);
                        registration.loaderId = loaderId;
                        registration.resourceType = static_cast<ResourceType>(resourceType);
                        registration.built = false;
                        frame.registrations->push_back(std::move(registration));
                        return 1;
                    });
                });
            add("Petrol.MountNative", "RegisterBuiltLoaderNative",
                [](const char* path, int32_t pathSize, const char* extension, int32_t extensionSize,
                   int32_t resourceType, int32_t loaderId) {
                    return mountNative([&](MountCallFrame& frame) -> int32_t {
                        if (!frame.registrations || loaderId < 0 || resourceType < 0 ||
                            resourceType > static_cast<int32_t>(ResourceType::Prefab))
                            return 0;
                        const auto pathText = text(path, pathSize);
                        const auto extensionText = text(extension, extensionSize);
                        if (pathText.empty() || extensionText.empty()) return 0;
                        detail::MountRegistration registration;
                        registration.path = std::string(pathText);
                        registration.extension = std::string(extensionText);
                        registration.loaderId = loaderId;
                        registration.resourceType = static_cast<ResourceType>(resourceType);
                        registration.built = true;
                        frame.registrations->push_back(std::move(registration));
                        return 1;
                    });
                });
            add("Petrol.MountNative", "ProvideLoaderBytesNative",
                [](const uint8_t* bytes, int32_t byteCount) {
                    if (!activeLoaderBytes || byteCount < 0 || (byteCount > 0 && !bytes)) return 0;
                    try {
                        if (byteCount > 0) activeLoaderBytes->assign(bytes, bytes + byteCount);
                        else activeLoaderBytes->clear();
                        return 1;
                    } catch (...) {
                        return 0;
                    }
                });
            add("Petrol.MountNative", "ProvideBuiltResourceNative",
                [](int32_t resourceType, const uint8_t* payload, int32_t byteCount) {
                    if (!activeBuiltResource || byteCount <= 0 || !payload ||
                        static_cast<size_t>(byteCount) > MaxBuiltResourcePayloadBytes)
                        return 0;
                    if (resourceType != static_cast<int32_t>(ResourceType::Model) &&
                        resourceType != static_cast<int32_t>(ResourceType::Texture) &&
                        resourceType != static_cast<int32_t>(ResourceType::Material) &&
                        resourceType != static_cast<int32_t>(ResourceType::Scene) &&
                        resourceType != static_cast<int32_t>(ResourceType::Prefab))
                        return 0;
                    try {
                        activeBuiltResource->resourceType = resourceType;
                        activeBuiltResource->payload.assign(payload, payload + byteCount);
                        return 1;
                    } catch (...) {
                        activeBuiltResource->resourceType = -1;
                        activeBuiltResource->payload.clear();
                        return 0;
                    }
                });
            api.UploadInternalCalls();
        }

        std::string nextMountContextName() {
            static std::atomic<uint32_t> next{0};
            return "Petrol.Mount." + std::to_string(++next);
        }

        std::vector<fs::path> discoverPlugins(const fs::path& mountsDirectory) {
            std::vector<fs::path> plugins;
            std::error_code error;
            if (!fs::is_directory(mountsDirectory, error)) return plugins;
            fs::directory_iterator iterator(mountsDirectory, fs::directory_options::skip_permission_denied, error);
            const fs::directory_iterator end;
            while (!error && iterator != end) {
                std::error_code statusError;
                if (iterator->is_regular_file(statusError) && !statusError) {
                    auto extension = iterator->path().extension().u8string();
                    std::string lowered(extension.begin(), extension.end());
                    for (char& ch : lowered) {
                        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch + ('a' - 'A'));
                    }
                    if (lowered == ".dll") plugins.push_back(iterator->path());
                }
                iterator.increment(error);
            }
            std::ranges::sort(plugins);
            return plugins;
        }
    }

    namespace detail {
        struct MountSession {
            struct Context {
                Context(Coral::HostInstance& host, const std::string& name,
                        std::string_view dllPath)
                    : host(host), name(name), context(host.CreateAssemblyLoadContext(name, dllPath)) {}

                ~Context() {
                    if (context.GetContextId() == -1) return;
                    host.UnloadAssemblyLoadContext(context);
                    Coral::GC::Collect();
                }

                Coral::HostInstance& host;
                std::string name;
                Coral::AssemblyLoadContext context;
            };

            std::shared_ptr<CoralRuntime> runtime;
            std::shared_ptr<SharedPetrolApi> sharedApi;
            std::filesystem::path runtimeDirectory;
            std::unique_ptr<Context> context;
            Coral::Type* mountHost = nullptr;
            int32_t mountCount = 0;
            int32_t sessionId = 0;
            // Serializes managed calls that read or mutate loader delegates on this session
            // (background asset reads can race with Unmount releasing them).
            std::recursive_mutex callMutex;

            void selectSession() {
                if (mountHost && sessionId > 0)
                    mountHost->InvokeStaticMethod("SelectSession", sessionId);
            }

            int32_t invokeInt(const char* method, int32_t value) {
                std::lock_guard lock(callMutex);
                if (!mountHost) return 0;
                selectSession();
                return mountHost->InvokeStaticMethod<int32_t>(method, value);
            }

            std::string invokeString(const char* method, int32_t value) {
                std::lock_guard lock(callMutex);
                if (!mountHost) return {};
                selectSession();
                Coral::String result = mountHost->InvokeStaticMethod<Coral::String>(method, value);
                std::string text;
                if (result.Data()) text = static_cast<std::string>(result);
                Coral::String::Free(result);
                return text;
            }

            void initialize(int32_t index, const core::package::GameDiscoveryContext& discovery) {
                MountCallFrame frame;
                frame.discovery = &discovery;
                int32_t ok;
                {
                    ScopedPointer call(activeMountCall, &frame);
                    ok = invokeInt("InitializeMount", index);
                }
                if (ok != 1) throw std::runtime_error("C# mount initialization failed");
            }

            std::vector<MountRegistration> mount(int32_t index) {
                std::vector<MountRegistration> registrations;
                MountCallFrame frame;
                frame.registrations = &registrations;
                int32_t ok;
                {
                    ScopedPointer call(activeMountCall, &frame);
                    ok = invokeInt("Mount", index);
                }
                if (ok != 1) throw std::runtime_error("C# mount failed");
                return registrations;
            }

            void unmount(int32_t index) noexcept {
                try {
                    (void)invokeInt("Unmount", index);
                } catch (...) {
                }
            }

            bool resolveLoader(int32_t loaderId, std::vector<uint8_t>& output) {
                std::vector<uint8_t> bytes;
                int32_t ok;
                {
                    ScopedPointer result(activeLoaderBytes, &bytes);
                    ok = invokeInt("ResolveLoader", loaderId);
                }
                if (ok != 1) return false;
                output = std::move(bytes);
                return true;
            }

            bool resolveBuiltLoader(int32_t loaderId, ResourceType expectedType,
                                    BuiltResource& output) {
                BuiltLoaderWire wire;
                int32_t ok;
                {
                    ScopedPointer result(activeBuiltResource, &wire);
                    ok = invokeInt("ResolveBuiltLoader", loaderId);
                }
                if (ok != 1 || wire.resourceType < 0) return false;
                // The declared type from the managed call must match both the registration and
                // the payload encoding; the parser validates the payload itself.
                if (static_cast<ResourceType>(wire.resourceType) != expectedType) return false;
                auto parsed = parseBuiltResource(expectedType, wire.payload);
                if (!parsed) return false;
                output = std::move(*parsed);
                return true;
            }
        };
    }

    namespace {
        std::shared_ptr<detail::MountSession> createSession(const fs::path& runtimeDirectory,
                                                            const std::vector<fs::path>& plugins) {
            auto session = std::make_shared<detail::MountSession>();
            session->runtimeDirectory = fs::absolute(runtimeDirectory).lexically_normal();
            session->runtime = acquireCoralRuntime(session->runtimeDirectory);
            session->sharedApi = acquireSharedPetrolApi(session->runtimeDirectory);
            const auto contextName = nextMountContextName();
            session->context = std::make_unique<detail::MountSession::Context>(
                session->runtime->host, contextName, utf8Path(session->runtimeDirectory));
            if (session->context->context.GetContextId() == -1)
                throw std::runtime_error("Could not create a C# mount load context");
            auto& api = *session->sharedApi->assembly;
            bindMountNatives(api);
            for (const auto& plugin : plugins) {
                std::filesystem::path validatedPlugin;
                try {
                    validatedPlugin = validateManagedAssemblyPath(plugin);
                } catch (const std::exception& ex) {
                    std::cerr << "[C#] Rejected mount plugin " << utf8Path(plugin) << ": " << ex.what() << '\n';
                    continue;
                }
                auto& assembly = session->context->context.LoadAssembly(utf8Path(validatedPlugin));
                if (assembly.GetLoadStatus() != Coral::AssemblyLoadStatus::Success)
                    std::cerr << "[C#] Could not load mount plugin " << utf8Path(validatedPlugin) << '\n';
            }
            session->mountHost = session->sharedApi->mountHostType;
            if (!session->mountHost || !*session->mountHost)
                throw std::runtime_error("Petrol.Api.dll is missing its mount host");
            Coral::ScopedString name = Coral::String::New(contextName);
            session->sessionId = session->mountHost->InvokeStaticMethod<int32_t>(
                "OpenSession", static_cast<Coral::String>(name));
            if (session->sessionId <= 0)
                throw std::runtime_error("Could not open a C# mount session");
            session->selectSession();
            session->mountCount = session->mountHost->InvokeStaticMethod<int32_t>("Discover");
            if (session->mountCount < 0) session->mountCount = 0;
            return session;
        }
    }

    struct CSharpPackageSource::Impl {
        struct Entry {
            std::shared_ptr<std::vector<uint8_t>> bytes;
            std::shared_ptr<const BuiltResource> resource;
            int32_t loaderId = -1;
            ResourceType resourceType = ResourceType::Model;
            bool built = false;
        };

        std::shared_ptr<detail::MountSession> session;
        mutable std::mutex mutex;
        std::unordered_map<uint64_t, std::unordered_map<uint64_t, Entry>> entries;

        mutable std::mutex metadataMutex;
        std::string mountId;
        uint64_t generation = 0;
        int priority = 0;
        uint64_t sequence = 0;
        bool enabled = true;
        bool hasMountEvent = false;
    };

    CSharpPackageSource::CSharpPackageSource(std::shared_ptr<detail::MountSession> session,
                                             std::vector<detail::MountRegistration> registrations,
                                             std::string mountId)
        : m_impl(std::make_unique<Impl>()) {
        m_impl->session = std::move(session);
        m_impl->mountId = std::move(mountId);
        static std::atomic<uint64_t> localGeneration{1};
        m_impl->generation = localGeneration.fetch_add(1, std::memory_order_relaxed);
        core::package::registerMountStateListener(this, this);
        for (auto& registration : registrations) {
            if (registration.path.empty() || registration.extension.empty()) continue;
            const auto pathHash = core::math::Hash64::hashString(registration.path, 0);
            const auto extHash = core::math::Hash64::hashString(registration.extension, 0);
            Impl::Entry entry;
            if (registration.loaderId >= 0) {
                entry.loaderId = registration.loaderId;
                entry.resourceType = registration.resourceType;
                entry.built = registration.built;
            } else {
                entry.bytes = std::make_shared<std::vector<uint8_t>>(std::move(registration.bytes));
            }
            m_impl->entries[extHash].insert_or_assign(pathHash, std::move(entry));
        }
    }

    CSharpPackageSource::~CSharpPackageSource() {
        core::package::unregisterMountStateListener(this);
    }

    core::package::PackageFormat CSharpPackageSource::format() const {
        return core::package::PackageFormat::Composite;
    }

    bool CSharpPackageSource::exists(uint64_t pathHash, uint64_t extHash) const {
        std::lock_guard lock(m_impl->mutex);
        const auto ext = m_impl->entries.find(extHash);
        return ext != m_impl->entries.end() && ext->second.contains(pathHash);
    }

    bool CSharpPackageSource::has(uint64_t pathHash, uint64_t extHash) const {
        return exists(pathHash, extHash);
    }

    std::optional<core::package::AssetData> CSharpPackageSource::read(uint64_t pathHash, uint64_t extHash) {
        std::lock_guard lock(m_impl->mutex);
        const auto ext = m_impl->entries.find(extHash);
        if (ext == m_impl->entries.end()) return std::nullopt;
        const auto found = ext->second.find(pathHash);
        if (found == ext->second.end()) return std::nullopt;

        auto& entry = found->second;
        // Built resources are not raw byte assets; use readResource for canonical data.
        if (entry.built) return std::nullopt;
        if (!entry.bytes) {
            if (entry.loaderId < 0 || !m_impl->session) return std::nullopt;
            std::vector<uint8_t> loaded;
            if (!m_impl->session->resolveLoader(entry.loaderId, loaded)) return std::nullopt;
            entry.bytes = std::make_shared<std::vector<uint8_t>>(std::move(loaded));
        }
        return core::package::AssetData(std::span<const uint8_t>(*entry.bytes), entry.bytes);
    }

    bool CSharpPackageSource::hasBuiltResource(uint64_t pathHash, uint64_t extHash,
                                               ResourceType expectedType) const {
        std::lock_guard lock(m_impl->mutex);
        const auto ext = m_impl->entries.find(extHash);
        if (ext == m_impl->entries.end()) return false;
        const auto found = ext->second.find(pathHash);
        if (found == ext->second.end()) return false;
        return found->second.built && found->second.resourceType == expectedType;
    }

    std::optional<BuiltResource> CSharpPackageSource::readResource(uint64_t pathHash,
                                                                   uint64_t extHash) {
        std::lock_guard lock(m_impl->mutex);
        const auto ext = m_impl->entries.find(extHash);
        if (ext == m_impl->entries.end()) return std::nullopt;
        const auto found = ext->second.find(pathHash);
        if (found == ext->second.end()) return std::nullopt;

        auto& entry = found->second;
        if (!entry.built) return std::nullopt;
        if (!entry.resource) {
            if (entry.loaderId < 0 || !m_impl->session) return std::nullopt;
            BuiltResource loaded;
            if (!m_impl->session->resolveBuiltLoader(entry.loaderId, entry.resourceType, loaded))
                return std::nullopt;
            entry.resource = std::make_shared<const BuiltResource>(std::move(loaded));
        }
        return *entry.resource;
    }

    std::vector<core::package::AssetRef> CSharpPackageSource::findByExtension(uint64_t extHash) const {
        std::lock_guard lock(m_impl->mutex);
        std::vector<core::package::AssetRef> result;
        const auto ext = m_impl->entries.find(extHash);
        if (ext == m_impl->entries.end()) return result;
        result.reserve(ext->second.size());
        for (const auto& [pathHash, entry] : ext->second) result.push_back({pathHash, extHash, 0});
        return result;
    }

    void CSharpPackageSource::load(uint64_t) {}
    void CSharpPackageSource::unload(uint64_t) {}
    bool CSharpPackageSource::loaded(uint64_t) const { return false; }
    bool CSharpPackageSource::package_exists(uint64_t) const { return false; }

    void CSharpPackageSource::onMountEvent(const core::package::MountEvent& event) {
        std::lock_guard lock(m_impl->metadataMutex);
        if (!event.id.empty()) m_impl->mountId = event.id;
        m_impl->generation = event.generation;
        m_impl->priority = event.priority;
        m_impl->sequence = event.sequence;
        m_impl->hasMountEvent = true;
        switch (event.type) {
        case core::package::MountEvent::Type::Unmounted:
            m_impl->enabled = false;
            break;
        case core::package::MountEvent::Type::EnabledChanged:
        case core::package::MountEvent::Type::Mounted:
        case core::package::MountEvent::Type::PriorityChanged:
            m_impl->enabled = event.enabled;
            break;
        case core::package::MountEvent::Type::Reloaded:
            break;
        }
    }

    std::string CSharpPackageSource::mountId() const {
        std::lock_guard lock(m_impl->metadataMutex);
        return m_impl->mountId;
    }

    uint64_t CSharpPackageSource::mountGeneration() const {
        std::lock_guard lock(m_impl->metadataMutex);
        return m_impl->generation;
    }

    int CSharpPackageSource::mountPriority() const {
        std::lock_guard lock(m_impl->metadataMutex);
        return m_impl->priority;
    }

    uint64_t CSharpPackageSource::mountSequence() const {
        std::lock_guard lock(m_impl->metadataMutex);
        return m_impl->sequence;
    }

    bool CSharpPackageSource::mountEnabled() const {
        std::lock_guard lock(m_impl->metadataMutex);
        return m_impl->enabled;
    }

    bool CSharpPackageSource::hasMountEvent() const {
        std::lock_guard lock(m_impl->metadataMutex);
        return m_impl->hasMountEvent;
    }

    CSharpGameMount::CSharpGameMount(std::shared_ptr<detail::MountSession> session, int32_t index,
                                     std::string id, std::string title, uint32_t steamAppId)
        : m_session(std::move(session)), m_index(index), m_id(std::move(id)),
          m_title(std::move(title)), m_steamAppId(steamAppId) {}

    CSharpGameMount::~CSharpGameMount() {
        if (m_activeSource) CSharpResourceBridge::instance().detachSource(m_activeSource);
    }

    void CSharpGameMount::initialize(const core::package::GameDiscoveryContext& ctx) {
        m_session->initialize(m_index, ctx);
        std::string directory = m_session->invokeString("GetInstallDirectory", m_index);
        if (directory.empty() && m_steamAppId != 0) {
            if (const auto discovered = ctx.getAppDirectory(m_steamAppId))
                directory = utf8Path(*discovered);
        }
        m_installDirectory = directory.empty() ? fs::path{} : pathFromUtf8(directory);
    }

    bool CSharpGameMount::isInstalled() const {
        return m_session && m_session->invokeInt("IsMountInstalled", m_index) != 0;
    }

    std::shared_ptr<core::package::IPackageSource> CSharpGameMount::mount() {
        auto registrations = m_session->mount(m_index);
        auto source = std::make_shared<CSharpPackageSource>(m_session, std::move(registrations), m_id);
        if (m_activeSource) CSharpResourceBridge::instance().detachSource(m_activeSource);
        m_activeSource = source;
        CSharpResourceBridge::instance().attachSource(source);
        return source;
    }

    void CSharpGameMount::unmount() noexcept {
        if (m_activeSource) {
            CSharpResourceBridge::instance().detachSource(m_activeSource);
            m_activeSource.reset();
        }
        if (m_session) m_session->unmount(m_index);
    }

    std::vector<std::unique_ptr<CSharpGameMount>> loadCSharpMounts(const fs::path& runtimeDirectory,
                                                                   const fs::path& mountsDirectory) {
        const auto plugins = discoverPlugins(mountsDirectory);
        if (plugins.empty()) return {};
        auto session = createSession(runtimeDirectory, plugins);
        std::vector<std::unique_ptr<CSharpGameMount>> mounts;
        for (int32_t index = 0; index < session->mountCount; ++index) {
            auto id = session->invokeString("GetIdent", index);
            if (id.empty()) continue;
            auto title = session->invokeString("GetTitle", index);
            const auto appId = session->invokeInt("GetSteamAppId", index);
            mounts.push_back(std::make_unique<CSharpGameMount>(
                session, index, std::move(id), std::move(title), static_cast<uint32_t>(appId)));
        }
        return mounts;
    }

    std::size_t registerCSharpMounts(core::package::GameMountRegistry& registry,
                                     const fs::path& runtimeDirectory,
                                     const fs::path& mountsDirectory) {
        auto mounts = loadCSharpMounts(runtimeDirectory, mountsDirectory);
        std::size_t registered = 0;
        for (auto& mount : mounts) {
            if (registry.registerMount(std::move(mount))) ++registered;
        }
        return registered;
    }
}
