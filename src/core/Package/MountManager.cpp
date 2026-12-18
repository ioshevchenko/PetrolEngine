#include "MountManager.hpp"
#include "DirectoryPackageSource.hpp"

#include <algorithm>
#include <iterator>
#include <unordered_set>

namespace core::package {

    namespace {
        namespace fs = std::filesystem;
        constexpr std::string_view directoryPrefix = "directory/";

        std::string directoryId(std::string_view name) {
            return std::string(directoryPrefix).append(name);
        }
    }

    MountManager::MountManager(PackageFormat format, std::optional<DirectoryOverlays> overlays)
        : m_format(format), m_overlays(std::move(overlays)) {}

    bool MountManager::mount(std::string id, std::shared_ptr<IPackageSource> source, int priority, bool enabled) {
        if (!source || source.get() == this || id.starts_with(directoryPrefix)) return false;

        std::lock_guard lock(m_mutex);
        if (std::ranges::find(m_mounts, id, &Mount::id) != m_mounts.end()) return false;
        const auto position = std::ranges::lower_bound(m_mounts, priority, std::ranges::greater{}, &Mount::priority);
        m_mounts.insert(position, Mount{std::move(id), priority, enabled, std::move(source)});
        return true;
    }

    bool MountManager::unmount(std::string_view id) {
        std::shared_ptr<IPackageSource> removed;
        {
            std::lock_guard lock(m_mutex);
            const auto it = std::ranges::find(m_mounts, id, &Mount::id);
            if (it == m_mounts.end()) return false;
            removed = std::move(it->source);
            m_mounts.erase(it);
        }
        return true;
    }

    bool MountManager::setEnabled(std::string_view id, bool enabled) {
        std::lock_guard lock(m_mutex);
        const auto it = std::ranges::find(m_mounts, id, &Mount::id);
        if (it == m_mounts.end()) return false;
        it->enabled = enabled;
        return true;
    }

    bool MountManager::isEnabled(std::string_view id) const {
        std::lock_guard lock(m_mutex);
        const auto it = std::ranges::find(m_mounts, id, &Mount::id);
        return it != m_mounts.end() && it->enabled;
    }

    std::vector<MountManager::Mount> MountManager::listMounts() const {
        std::lock_guard lock(m_mutex);
        return m_mounts;
    }

    void MountManager::reloadDirectoryOverlays() {
        if (!m_overlays) return;
        std::lock_guard scanLock(m_overlayScanMutex);

        std::vector<Mount> replacement;
        const auto root = std::ranges::find_if(m_overlays->roots, [](const fs::path& path) {
            return fs::is_directory(path);
        });
        if (root != m_overlays->roots.end()) {
            const std::vector<std::string_view> extensions(m_overlays->allowedExtensions.begin(),
                                                           m_overlays->allowedExtensions.end());
            for (const auto& entry : fs::directory_iterator(*root)) {
                if (!fs::is_directory(entry.symlink_status())) continue;

                const auto name = entry.path().filename().u8string();
                auto source = std::make_shared<DirectoryPackageSource>(entry.path(),
                    DirectoryPackageSource::Layout::RootRelative, extensions);
                replacement.push_back({directoryId(std::string(name.begin(), name.end())),
                                       m_overlays->priority, true, std::move(source), true});
            }
            std::ranges::sort(replacement, {}, &Mount::id);
        }

        {
            std::lock_guard lock(m_mutex);
            std::ranges::copy_if(m_mounts, std::back_inserter(replacement), [](const Mount& mount) {
                return !mount.directoryOverlay;
            });
            std::ranges::stable_sort(replacement, std::ranges::greater{}, &Mount::priority);
            m_mounts.swap(replacement);
        }
    }

    bool MountManager::setDirectoryOverlayEnabled(std::string_view name, bool enabled) {
        return setEnabled(directoryId(name), enabled);
    }

    std::vector<MountManager::DirectoryOverlayInfo> MountManager::listDirectoryOverlays() const {
        std::vector<DirectoryOverlayInfo> result;
        for (const auto& mount : listMounts()) {
            if (!mount.directoryOverlay) continue;

            const auto directory = std::static_pointer_cast<DirectoryPackageSource>(mount.source);
            result.push_back({mount.id.substr(directoryPrefix.size()), mount.enabled, directory->listFiles()});
        }
        return result;
    }

    std::vector<std::shared_ptr<IPackageSource>> MountManager::activeSources() const {
        std::lock_guard lock(m_mutex);
        std::vector<std::shared_ptr<IPackageSource>> sources;
        sources.reserve(m_mounts.size());
        for (const auto& mount : m_mounts) {
            if (mount.enabled) sources.push_back(mount.source);
        }
        return sources;
    }

    bool MountManager::exists(uint64_t pathHash, uint64_t extHash) const {
        return std::ranges::any_of(activeSources(), [&](const auto& source) { return source->exists(pathHash, extHash); });
    }

    bool MountManager::has(uint64_t pathHash, uint64_t extHash) const {
        return std::ranges::any_of(activeSources(), [&](const auto& source) { return source->has(pathHash, extHash); });
    }

    std::optional<AssetData> MountManager::read(uint64_t pathHash, uint64_t extHash) {
        for (const auto& source : activeSources()) {
            if (auto asset = source->read(pathHash, extHash)) return asset;
        }
        return std::nullopt;
    }

    std::vector<AssetRef> MountManager::findByExtension(uint64_t extHash) const {
        std::vector<AssetRef> result;
        std::unordered_set<uint64_t> seen;
        for (const auto& source : activeSources()) {
            for (const auto& asset : source->findByExtension(extHash)) {
                if (seen.insert(asset.path_hash).second) result.push_back(asset);
            }
        }
        return result;
    }

    void MountManager::load(uint64_t packageHash) {
        for (const auto& source : activeSources()) source->load(packageHash);
    }

    void MountManager::unload(uint64_t packageHash) {
        for (const auto& source : activeSources()) source->unload(packageHash);
    }

    bool MountManager::loaded(uint64_t packageHash) const {
        return std::ranges::any_of(activeSources(), [&](const auto& source) { return source->loaded(packageHash); });
    }

    bool MountManager::package_exists(uint64_t packageHash) const {
        return std::ranges::any_of(activeSources(), [&](const auto& source) { return source->package_exists(packageHash); });
    }

}
