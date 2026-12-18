#include "ShaderIdentity.hpp"
#include "ShaderCache.hpp"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "core/Math/Hash64.hpp"

namespace render::shader {
    namespace {
        bool isFingerprintSource(const std::filesystem::path& path) {
            const auto ext = path.extension().string();
            if (ext == ".slang" || ext == ".slangh" || ext == ".hlsl" ||
                ext == ".h" || ext == ".hpp") return true;
            const auto filename = path.filename().string();
            return filename == "shaders.json" || filename == "pipelines.xml";
        }
    }

    std::string computeShaderSourceFingerprint(const std::vector<ShaderRoot>& roots) {
        struct Entry {
            std::string rootId;
            std::string relativePath;
            std::filesystem::path path;
        };
        std::vector<Entry> files;
        for (const auto& root : roots) {
            std::error_code ec;
            if (!std::filesystem::is_directory(root.directory, ec) || ec) continue;
            for (const auto& e : std::filesystem::recursive_directory_iterator(
                     root.directory, std::filesystem::directory_options::skip_permission_denied, ec)) {
                if (ec) break;
                std::error_code fileEc;
                if (!e.is_regular_file(fileEc) || fileEc) continue;
                if (!isFingerprintSource(e.path())) continue;
                std::error_code relEc;
                auto relative = std::filesystem::relative(e.path(), root.directory, relEc);
                if (relEc) relative = e.path().lexically_relative(root.directory);
                files.push_back({root.id, relative.generic_string(), e.path()});
            }
        }
        std::sort(files.begin(), files.end(), [](const Entry& a, const Entry& b) {
            if (a.rootId != b.rootId) return a.rootId < b.rootId;
            return a.relativePath < b.relativePath;
        });

        std::string blob;
        for (const auto& file : files) {
            blob += file.rootId;
            blob += '\0';
            blob += file.relativePath;
            blob += '\0';
            std::ifstream in(file.path, std::ios::binary | std::ios::ate);
            if (in) {
                const auto size = in.tellg();
                in.seekg(0);
                std::string content(static_cast<size_t>(size), '\0');
                in.read(content.data(), size);
                blob += content;
            }
            blob += '\0';
        }

        const uint64_t h = core::math::Hash64::hash(
            reinterpret_cast<const uint8_t*>(blob.data()), blob.size(), 0);
        char buf[17];
        std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
        return buf;
    }

    uint64_t computeShaderCacheKey(const std::string& sourceFingerprint,
                                   const std::string& rootId,
                                   const std::string& module,
                                   const std::string& entry,
                                   int stage,
                                   int target,
                                   const std::vector<TypeSpecialization>& specializations,
                                   const std::vector<std::string>& defines) {
        // Bump when the cached bytecode semantics/format changes.
        std::string identity = "shader-cache-v2";
        identity += '|';
        identity += sourceFingerprint;
        identity += '|';
        identity += rootId;
        identity += '|';
        identity += module;
        identity += '|';
        identity += entry;
        identity += '|';
        identity += std::to_string(stage);
        identity += '|';
        identity += std::to_string(target);

        auto sortedSpecs = specializations;
        std::sort(sortedSpecs.begin(), sortedSpecs.end(),
                  [](const TypeSpecialization& a, const TypeSpecialization& b) {
                      if (a.typeParamName != b.typeParamName)
                          return a.typeParamName < b.typeParamName;
                      return a.concreteType < b.concreteType;
                  });
        for (const auto& spec : sortedSpecs) {
            identity += '|'; identity += spec.typeParamName;
            identity += '='; identity += spec.concreteType;
        }

        auto sortedDefines = defines;
        std::sort(sortedDefines.begin(), sortedDefines.end());
        for (const auto& define : sortedDefines) {
            identity += "|def:"; identity += define;
        }
        return ShaderCache::computeKey(identity);
    }
}
