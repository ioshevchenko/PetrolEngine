#include "RmlFileInterface.hpp"

#include "core/Math/Hash64.hpp"
#include "core/Package/IPackageSource.hpp"
#include "core/Package/MountManager.hpp"
#include "core/Package/ResourceUri.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string_view>

namespace rmlui {

    namespace {
        namespace fs = std::filesystem;

        constexpr std::string_view kMountScheme = "mount://";

        bool hasMountScheme(const std::string& path) {
            return path.size() >= kMountScheme.size() &&
                   path.compare(0, kMountScheme.size(), kMountScheme) == 0;
        }

        std::string stripMountScheme(std::string path) {
            if (hasMountScheme(path))
                path.erase(0, kMountScheme.size());
            return path;
        }

        std::string normalizeMountPath(std::string path) {
            for (char& ch : path) {
                if (ch == '\\') ch = '/';
            }
            while (path.rfind("./", 0) == 0)
                path.erase(0, 2);
            while (!path.empty() && path.front() == '/')
                path.erase(0, 1);
            for (char& ch : path) {
                if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
            }
            return path;
        }

        bool splitMountPath(const std::string& original, std::string& pathWithoutExt, std::string& ext) {
            std::string normalized = normalizeMountPath(original);
            const size_t slash = normalized.rfind('/');
            const size_t dot = normalized.rfind('.');
            if (dot == std::string::npos || dot + 1 >= normalized.size()) return false;
            if (slash != std::string::npos && dot < slash + 1) return false;
            pathWithoutExt = normalized.substr(0, dot);
            ext = normalized.substr(dot + 1);
            return !pathWithoutExt.empty() && !ext.empty();
        }

        fs::path pathFromUtf8(const Rml::String& text) {
            std::u8string utf8(text.begin(), text.end());
            return fs::path(utf8);
        }
    }

    RmlFileInterface::RmlFileInterface(core::package::IPackageSource* packageSource)
        : m_packageSource(packageSource) {}

    RmlFileInterface::OpenFile* RmlFileInterface::fromHandle(Rml::FileHandle handle) {
        return reinterpret_cast<OpenFile*>(handle);
    }

    Rml::FileHandle RmlFileInterface::Open(const Rml::String& path) {
        auto file = std::make_unique<OpenFile>();
        if (!readAll(path, file->data)) return 0;
        return reinterpret_cast<Rml::FileHandle>(file.release());
    }

    void RmlFileInterface::Close(Rml::FileHandle handle) {
        delete fromHandle(handle);
    }

    size_t RmlFileInterface::Read(void* buffer, size_t size, Rml::FileHandle handle) {
        auto* file = fromHandle(handle);
        if (!file || !buffer || size == 0) return 0;
        if (file->offset >= file->data.size()) return 0;
        const size_t available = file->data.size() - file->offset;
        const size_t count = std::min(size, available);
        std::memcpy(buffer, file->data.data() + file->offset, count);
        file->offset += count;
        return count;
    }

    bool RmlFileInterface::Seek(Rml::FileHandle handle, long offset, int origin) {
        auto* file = fromHandle(handle);
        if (!file) return false;

        int64_t base = 0;
        if (origin == SEEK_CUR) base = static_cast<int64_t>(file->offset);
        else if (origin == SEEK_END) base = static_cast<int64_t>(file->data.size());
        else if (origin != SEEK_SET) return false;

        const int64_t target = base + static_cast<int64_t>(offset);
        if (target < 0 || static_cast<uint64_t>(target) > file->data.size()) return false;
        file->offset = static_cast<size_t>(target);
        return true;
    }

    size_t RmlFileInterface::Tell(Rml::FileHandle handle) {
        const auto* file = fromHandle(handle);
        return file ? file->offset : 0;
    }

    size_t RmlFileInterface::Length(Rml::FileHandle handle) {
        const auto* file = fromHandle(handle);
        return file ? file->data.size() : 0;
    }

    bool RmlFileInterface::LoadFile(const Rml::String& path, Rml::String& out_data) {
        std::vector<uint8_t> bytes;
        if (!readAll(path, bytes)) return false;
        out_data.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        return true;
    }

    bool RmlFileInterface::readAll(const Rml::String& path, std::vector<uint8_t>& out) const {
        if (hasMountScheme(path))
            return readFromMount(path, out);
        if (readLocal(path, out))
            return true;
        return readFromMount(path, out);
    }

    bool RmlFileInterface::readLocal(const Rml::String& path, std::vector<uint8_t>& out) const {
        std::error_code error;
        const fs::path local = pathFromUtf8(path);
        if (!fs::is_regular_file(local, error)) return false;

        const uintmax_t size = fs::file_size(local, error);
        if (error) return false;
        if (size > std::numeric_limits<size_t>::max() ||
            size > static_cast<uintmax_t>((std::numeric_limits<std::streamsize>::max)()))
            return false;

        std::ifstream stream(local, std::ios::binary);
        if (!stream) return false;

        out.resize(static_cast<size_t>(size));
        if (!out.empty() &&
            !stream.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size)))
            return false;
        return true;
    }

    bool RmlFileInterface::readFromMount(const Rml::String& path, std::vector<uint8_t>& out) const {
        if (!m_packageSource) return false;

        // Explicit mount://<id>/<path> URIs are resolved by MountManager when the
        // first segment names a known mount. Unknown ids keep the old RmlUi meaning
        // of mount://<path> as "package lookup" for backwards compatibility.
        if (hasMountScheme(path)) {
            if (const auto* mounts =
                    dynamic_cast<const core::package::MountManager*>(m_packageSource)) {
                const auto parsed = core::package::parseResourceUri(path);
                if (!parsed.ok()) return false;
                if (mounts->findMount(parsed.uri->mountId).has_value()) {
                    std::string normalized = normalizeMountPath(parsed.uri->path);
                    const size_t slash = normalized.rfind('/');
                    const size_t dot = normalized.rfind('.');
                    if (dot == std::string::npos || dot + 1 >= normalized.size() ||
                        (slash != std::string::npos && dot < slash + 1))
                        return false;
                    const std::string pathWithoutExt = normalized.substr(0, dot);
                    const std::string ext = normalized.substr(dot + 1);
                    if (pathWithoutExt.empty() || ext.empty()) return false;
                    const std::string uri = core::package::resourceUriString(
                        parsed.uri->mountId, pathWithoutExt);
                    const auto resolved = mounts->resolve(uri, ext, {});
                    if (!resolved.found()) return false;
                    auto asset = resolved.source->read(resolved.identity.pathHash,
                                                       resolved.identity.extHash);
                    if (!asset) return false;
                    out.assign(asset->begin(), asset->end());
                    return true;
                }
            }
        }

        std::string pathWithoutExt;
        std::string ext;
        if (!splitMountPath(stripMountScheme(path), pathWithoutExt, ext)) return false;

        const uint64_t pathHash = core::math::Hash64::hashString(pathWithoutExt, 0);
        const uint64_t extHash = core::math::Hash64::hashString(ext, 0);
        auto asset = m_packageSource->read(pathHash, extHash);
        if (!asset) return false;

        out.assign(asset->begin(), asset->end());
        return true;
    }

}
