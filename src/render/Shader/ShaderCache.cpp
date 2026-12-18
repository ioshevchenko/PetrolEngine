#include "ShaderCache.hpp"
#include "core/Math/Hash64.hpp"
#include <cstdio>
#include <fstream>

namespace render::shader {

    ShaderCache::ShaderCache(std::filesystem::path cacheDir)
        : m_cacheDir(std::move(cacheDir)) {
        std::filesystem::create_directories(m_cacheDir);
    }

    uint64_t ShaderCache::computeKey(const std::string& identity) {
        return core::math::Hash64::hash(
            reinterpret_cast<const uint8_t*>(identity.data()),
            identity.size(), 0);
    }

    const std::vector<uint8_t>* ShaderCache::lookup(uint64_t key) {
        auto it = m_entries.find(key);
        if (it != m_entries.end())
            return &it->second;

        // Try loading from disk
        char filename[32];
        std::snprintf(filename, sizeof(filename), "%016llx.bin",
                      static_cast<unsigned long long>(key));
        auto path = m_cacheDir / filename;

        if (!std::filesystem::exists(path))
            return nullptr;

        std::ifstream f(path, std::ios::binary | std::ios::ate);
        if (!f) return nullptr;

        auto size = f.tellg();
        f.seekg(0);
        std::vector<uint8_t> data(static_cast<size_t>(size));
        f.read(reinterpret_cast<char*>(data.data()), size);

        auto [inserted, _] = m_entries.emplace(key, std::move(data));
        return &inserted->second;
    }

    void ShaderCache::store(uint64_t key, const std::vector<uint8_t>& bytecode) {
        m_entries[key] = bytecode;

        char filename[32];
        std::snprintf(filename, sizeof(filename), "%016llx.bin",
                      static_cast<unsigned long long>(key));
        auto path = m_cacheDir / filename;

        std::ofstream f(path, std::ios::binary);
        f.write(reinterpret_cast<const char*>(bytecode.data()),
                static_cast<std::streamsize>(bytecode.size()));
    }

    void ShaderCache::loadFromDisk() {
        if (!std::filesystem::exists(m_cacheDir)) return;

        size_t count = 0;
        for (auto& entry : std::filesystem::directory_iterator(m_cacheDir)) {
            if (entry.path().extension() == ".bin")
                ++count;
        }
        std::printf("[ShaderCache] Found %zu cached shaders in %s\n",
                    count, m_cacheDir.string().c_str());
    }

}
