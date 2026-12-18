#ifndef PETROLENGINE_SHADERCACHE_HPP
#define PETROLENGINE_SHADERCACHE_HPP

#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace render::shader {

    class ShaderCache {
    public:
        explicit ShaderCache(std::filesystem::path cacheDir);

        // Hash an opaque identity string (module/entry/stage/specializations/source
        // fingerprint) into a stable cache key. The caller assembles the identity.
        static uint64_t computeKey(const std::string& identity);

        const std::vector<uint8_t>* lookup(uint64_t key);
        void store(uint64_t key, const std::vector<uint8_t>& bytecode);
        void loadFromDisk();

    private:
        std::filesystem::path m_cacheDir;
        std::unordered_map<uint64_t, std::vector<uint8_t>> m_entries;
    };

}

#endif
