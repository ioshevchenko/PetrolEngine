#ifndef PETROLENGINE_LIGHTINTENSITYTABLE_HPP
#define PETROLENGINE_LIGHTINTENSITYTABLE_HPP

#include <cstdint>
#include <span>
#include <vector>

#include "core/Singleton.hpp"
#include "core/Idstring.hpp"

namespace render {
    // Neutral light-intensity table: named HDR multiplier presets resolved from
    // core/settings/light_intensities. External format decoders populate this table
    // through the decoder seam below.
    class LightIntensityTable : public core::Singleton<LightIntensityTable> {
    public:
        static constexpr uint64_t kUnassigned = 0xFFFFFFFFFFFFFFFFull;

        struct Entry {
            core::Idstring name;
            float intensity;
            float specular;
        };

        explicit LightIntensityTable(float platform_scale = 1.0f);

        [[nodiscard]] float lookup(const core::Idstring& id) const;
        [[nodiscard]] float lookupSpecularMultiplier(const core::Idstring& id) const;
        [[nodiscard]] std::vector<core::Idstring> list() const;
        [[nodiscard]] core::Idstring reverseLookup(float multiplier) const;
        [[nodiscard]] float platformIntensityScale() const;

        // Reads core/settings/light_intensities through PackageManager and decodes it
        // via the registered format decoder.
        bool load();

        // Replaces the table after successfully decoding the buffer.
        bool loadFromBuffer(const std::vector<uint8_t>& bytes);

        // Neutral container seam for the format parser.
        void replaceEntries(std::vector<Entry> entries) { m_entries = std::move(entries); }
        [[nodiscard]] const std::vector<Entry>& entries() const { return m_entries; }

    private:
        const Entry* find(const core::Idstring& id) const;

        std::vector<Entry> m_entries;
        float m_platform_scale;
    };

    using ExternalLightIntensityDecoder = bool (*)(std::span<const uint8_t>, LightIntensityTable&);

    // Registers (or clears with nullptr) the external parser. Returns the previous one.
    ExternalLightIntensityDecoder registerExternalLightIntensityDecoder(ExternalLightIntensityDecoder decoder);

    // Decodes light-intensity bytes into `out`. Returns false when no decoder is
    // registered or the decoder rejects the bytes.
    bool decodeLightIntensityData(std::span<const uint8_t> data, LightIntensityTable& out);
}

#endif
