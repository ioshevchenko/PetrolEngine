#pragma once

#include "IPackageSource.hpp"

#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>

namespace core::package {

    class MountManager final : public IPackageSource {
    public:
        struct Mount {
            std::string id;
            int priority;
            bool enabled;
            std::shared_ptr<IPackageSource> source;
            bool directoryOverlay = false;
        };

        struct DirectoryOverlays {
            std::vector<std::filesystem::path> roots;
            std::vector<std::string> allowedExtensions;
            int priority;
        };

        struct DirectoryOverlayInfo {
            std::string name;
            bool enabled;
            std::vector<std::string> files;
        };

        // The configured format describes the game, independently of individual asset sources.
        explicit MountManager(PackageFormat format = PackageFormat::Composite,
                              std::optional<DirectoryOverlays> overlays = std::nullopt);

        // The directory/ namespace is reserved for scanned overlays.
        // At equal priority the most recent manual mount wins.
        bool mount(std::string id, std::shared_ptr<IPackageSource> source, int priority, bool enabled = true);
        bool unmount(std::string_view id);
        bool setEnabled(std::string_view id, bool enabled);
        [[nodiscard]] bool isEnabled(std::string_view id) const;
        [[nodiscard]] std::vector<Mount> listMounts() const;

        // Scan the first available root and publish all child directories as enabled mounts.
        // The lexically first child wins ties. Existing reads retain their source snapshots.
        void reloadDirectoryOverlays();
        bool setDirectoryOverlayEnabled(std::string_view name, bool enabled);
        [[nodiscard]] std::vector<DirectoryOverlayInfo> listDirectoryOverlays() const;

        [[nodiscard]] PackageFormat format() const override { return m_format; }
        [[nodiscard]] bool exists(uint64_t pathHash, uint64_t extHash) const override;
        [[nodiscard]] bool has(uint64_t pathHash, uint64_t extHash) const override;
        [[nodiscard]] std::optional<AssetData> read(uint64_t pathHash, uint64_t extHash) override;
        [[nodiscard]] std::vector<AssetRef> findByExtension(uint64_t extHash) const override;

        void load(uint64_t packageHash) override;
        void unload(uint64_t packageHash) override;
        [[nodiscard]] bool loaded(uint64_t packageHash) const override;
        [[nodiscard]] bool package_exists(uint64_t packageHash) const override;

    private:
        [[nodiscard]] std::vector<std::shared_ptr<IPackageSource>> activeSources() const;

        const PackageFormat m_format;
        const std::optional<DirectoryOverlays> m_overlays;
        std::mutex m_overlayScanMutex;
        mutable std::mutex m_mutex;
        std::vector<Mount> m_mounts;
    };

}
