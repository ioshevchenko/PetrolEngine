#include "DirectoryPackageSource.hpp"

#include "../Math/Hash64.hpp"

#include <algorithm>
#include <fstream>
#include <limits>

namespace core::package {
    namespace fs = std::filesystem;

    namespace {
        std::string normalizedPath(const fs::path& path) {
            const auto utf8 = path.generic_u8string();
            std::string key(utf8.begin(), utf8.end());
            for (char& ch : key) {
                if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
            }
            return key;
        }
    }

    DirectoryPackageSource::DirectoryPackageSource(const fs::path& root, Layout layout,
                                                    std::span<const std::string_view> allowedExtensions)
        : m_root(fs::absolute(root)) {
        if (layout == Layout::RootRelative) {
            index(m_root, allowedExtensions);
            return;
        }

        for (const auto& mod : fs::directory_iterator(m_root, fs::directory_options::skip_permission_denied)) {
            std::error_code error;
            if (fs::is_directory(mod.symlink_status(error))) index(mod.path(), allowedExtensions);
        }
    }

    void DirectoryPackageSource::index(const fs::path& root, std::span<const std::string_view> allowedExtensions) {
        for (const auto& entry : fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied)) {
            std::error_code error;
            if (!fs::is_regular_file(entry.symlink_status(error))) continue;

            auto path = entry.path().lexically_relative(root);
            const auto extension = path.extension();
            if (extension.empty() || extension == ".") continue;
            const auto ext = normalizedPath(extension).substr(1);
            if (!allowedExtensions.empty() &&
                std::ranges::find(allowedExtensions, ext) == allowedExtensions.end()) continue;

            const uint64_t extHash = math::Hash64::hashString(ext, 0);
            const uint64_t pathHash = math::Hash64::hashString(normalizedPath(path.replace_extension()), 0);

            auto [it, inserted] = m_filesByExtension[extHash].try_emplace(pathHash, entry.path());
            // Directory traversal order is unspecified. The lexically first file wins.
            if (!inserted && entry.path() < it->second) it->second = entry.path();
        }
    }

    const fs::path* DirectoryPackageSource::find(uint64_t pathHash, uint64_t extHash) const {
        const auto ext = m_filesByExtension.find(extHash);
        if (ext == m_filesByExtension.end()) return nullptr;
        const auto path = ext->second.find(pathHash);
        return path == ext->second.end() ? nullptr : &path->second;
    }

    bool DirectoryPackageSource::exists(uint64_t pathHash, uint64_t extHash) const {
        return find(pathHash, extHash) != nullptr;
    }

    bool DirectoryPackageSource::has(uint64_t pathHash, uint64_t extHash) const {
        const auto* path = find(pathHash, extHash);
        std::error_code error;
        return path && fs::is_regular_file(*path, error);
    }

    std::optional<AssetData> DirectoryPackageSource::read(uint64_t pathHash, uint64_t extHash) {
        const auto* path = find(pathHash, extHash);
        if (!path) return std::nullopt;

        std::ifstream file(*path, std::ios::binary | std::ios::ate);
        const std::streamoff size = file.tellg();
        if (size < 0 || static_cast<std::uintmax_t>(size) > std::vector<uint8_t>().max_size() ||
            size > (std::numeric_limits<std::streamsize>::max)()) return std::nullopt;

        auto bytes = std::make_shared<std::vector<uint8_t>>(static_cast<std::size_t>(size));
        if (!file.seekg(0) ||
            (!bytes->empty() && !file.read(reinterpret_cast<char*>(bytes->data()), static_cast<std::streamsize>(size))))
            return std::nullopt;
        return AssetData(std::span<const uint8_t>(*bytes), bytes);
    }

    std::vector<AssetRef> DirectoryPackageSource::findByExtension(uint64_t extHash) const {
        std::vector<AssetRef> result;
        const auto it = m_filesByExtension.find(extHash);
        if (it == m_filesByExtension.end()) return result;

        result.reserve(it->second.size());
        for (const auto& [pathHash, path] : it->second) result.push_back({pathHash, extHash, 0});
        return result;
    }

    std::vector<std::string> DirectoryPackageSource::listFiles() const {
        std::vector<std::string> files;
        for (const auto& [extension, paths] : m_filesByExtension) {
            for (const auto& [hash, path] : paths) {
                files.push_back(normalizedPath(path.lexically_relative(m_root)));
            }
        }
        std::ranges::sort(files);
        return files;
    }

}
