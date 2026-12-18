#include "LightIntensityTable.hpp"

#include <atomic>
#include <cstdio>
#include <string>

#include "core/Math/Hash64.hpp"
#include "core/Manager/PackageManager.hpp"

namespace render {
    namespace {
        std::atomic<ExternalLightIntensityDecoder> externalDecoder{nullptr};
    }

    LightIntensityTable::LightIntensityTable(float platform_scale)
        : m_platform_scale(platform_scale) {}

    const LightIntensityTable::Entry* LightIntensityTable::find(const core::Idstring& id) const {
        for (const auto& e : m_entries)
            if (e.name.raw_hash() == id.raw_hash()) return &e;
        return nullptr;
    }

    float LightIntensityTable::lookup(const core::Idstring& id) const {
        const Entry* e = find(id);
        return e ? e->intensity : 0.0f;
    }

    float LightIntensityTable::lookupSpecularMultiplier(const core::Idstring& id) const {
        const Entry* e = find(id);
        return e ? e->specular : 0.0f;
    }

    std::vector<core::Idstring> LightIntensityTable::list() const {
        std::vector<core::Idstring> out;
        out.reserve(m_entries.size());
        for (const auto& e : m_entries) out.push_back(e.name);
        return out;
    }

    core::Idstring LightIntensityTable::reverseLookup(float multiplier) const {
        for (const auto& e : m_entries)
            if (e.intensity == multiplier) return e.name;
        return core::Idstring(kUnassigned);
    }

    float LightIntensityTable::platformIntensityScale() const {
        return m_platform_scale;
    }

    bool LightIntensityTable::loadFromBuffer(const std::vector<uint8_t>& bytes) {
        return decodeLightIntensityData(bytes, *this);
    }

    bool LightIntensityTable::load() {
        auto* pm = core::manager::PackageManager::instance();
        if (!pm) return false;
        const auto asset = pm->read(
            core::math::Hash64::hashString("core/settings/light_intensities", 0),
            core::math::Hash64::hashString("light_intensities", 0));
        if (!asset) {
            std::printf("[LightIntensityDB] light_intensities not found\n");
            return false;
        }
        const std::vector<uint8_t> bytes(asset->begin(), asset->end());
        if (!loadFromBuffer(bytes)) return false;
        std::printf("[LightIntensityDB] loaded %zu intensities\n", m_entries.size());
        return true;
    }

    ExternalLightIntensityDecoder registerExternalLightIntensityDecoder(ExternalLightIntensityDecoder decoder) {
        return externalDecoder.exchange(decoder);
    }

    bool decodeLightIntensityData(std::span<const uint8_t> data, LightIntensityTable& out) {
        if (const auto decoder = externalDecoder.load())
            return decoder(data, out);
        return false;
    }
}
