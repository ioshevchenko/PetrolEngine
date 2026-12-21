#pragma once

#include "IPackageSource.hpp"
#include "ResourceIdentity.hpp"

#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace core::package {

    struct MountEvent {
        enum class Type {
            Mounted,
            Unmounted,
            EnabledChanged,
            PriorityChanged,
            Reloaded,
        };

        Type type = Type::Mounted;
        std::string id;
        int priority = 0;
        bool enabled = false;
        uint64_t generation = 0;
        uint64_t revision = 0;
        uint64_t sequence = 0;
    };

    // Additive lifetime interface for sources that need to observe mount state
    // (id, priority, enable flag, generation/remount). It is optional and separate
    // from IPackageSource so existing source vtables stay untouched.
    class IMountStateListener {
    public:
        virtual ~IMountStateListener() = default;
        virtual void onMountEvent(const MountEvent& event) = 0;
    };

    // Explicit side table avoids cross-module RTTI dependence (some renderer targets
    // are built with /GR-) while keeping IPackageSource's vtable untouched.
    void registerMountStateListener(const IPackageSource* source,
                                    IMountStateListener* listener) noexcept;
    void unregisterMountStateListener(const IPackageSource* source) noexcept;
    [[nodiscard]] IMountStateListener* findMountStateListener(const IPackageSource* source) noexcept;

    class MountManager final : public IPackageSource {
    public:
        struct Mount {
            std::string id;
            int priority;
            bool enabled;
            std::shared_ptr<IPackageSource> source;
            bool directoryOverlay = false;
            uint64_t generation = 0;
            uint64_t sequence = 0;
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
        bool setPriority(std::string_view id, int priority);
        [[nodiscard]] bool isEnabled(std::string_view id) const;
        [[nodiscard]] bool isMounted(std::string_view id) const;
        [[nodiscard]] std::vector<Mount> listMounts() const;
        [[nodiscard]] std::optional<Mount> findMount(std::string_view id) const;

        // Monotonic revision of mount configuration/lifecycle changes.
        [[nodiscard]] uint64_t revision() const;

        // Scan the first available root and publish all child directories as enabled mounts.
        // The lexically first child wins ties. Existing reads retain their source snapshots.
        void reloadDirectoryOverlays();
        bool setDirectoryOverlayEnabled(std::string_view name, bool enabled);
        [[nodiscard]] std::vector<DirectoryOverlayInfo> listDirectoryOverlays() const;

        // --- Mount-aware resource resolution -------------------------------------------
        // Explicit URI ("mount://id/path") resolves only from that enabled mount and never
        // falls back to another mount. Implicit paths use the parent mount from `context`
        // first, then the regular active mount order excluding the already tried source.
        // Without a context they keep the legacy active priority order.
        [[nodiscard]] ResolvedResource resolve(std::string_view pathOrUri,
                                               std::string_view extension,
                                               const ResourceResolveContext& context = {}) const;
        [[nodiscard]] ResolvedResource resolveWithExtensionHash(std::string_view pathOrUri,
                                                                uint64_t extHash,
                                                                const ResourceResolveContext& context = {}) const;
        [[nodiscard]] ResolvedResource resolveHash(uint64_t pathHash, uint64_t extHash,
                                                   const ResourceResolveContext& context = {}) const;
        // Reads the resource selected by resolve(); a source that claims the resource
        // (has == true) but fails to read is reported as ReadError instead of silently
        // falling back to another mount.
        [[nodiscard]] std::optional<AssetData> readResolved(std::string_view pathOrUri,
                                                            std::string_view extension,
                                                            const ResourceResolveContext& context = {},
                                                            ResolvedResource* resolution = nullptr);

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
        struct Candidate {
            std::string id;
            int priority;
            bool enabled;
            std::shared_ptr<IPackageSource> source;
            bool directoryOverlay;
            uint64_t generation;
            uint64_t sequence;
        };

        [[nodiscard]] std::vector<std::shared_ptr<IPackageSource>> activeSources() const;
        [[nodiscard]] std::vector<Candidate> snapshotCandidates() const;
        [[nodiscard]] ResolvedResource resolveParsed(const ResourceUri& uri,
                                                     uint64_t extHash,
                                                     const ResourceResolveContext& context,
                                                     bool explicitUri) const;
        void notifyListener(const std::shared_ptr<IPackageSource>& source,
                            const MountEvent& event) const;

        const PackageFormat m_format;
        const std::optional<DirectoryOverlays> m_overlays;
        std::mutex m_overlayScanMutex;
        mutable std::mutex m_mutex;
        std::vector<Mount> m_mounts;
        uint64_t m_revision = 0;
        uint64_t m_sequence = 0;
    };

} // namespace core::package
