#pragma once

#include "IGameMount.hpp"

#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace core::package {
    class MountManager;

    class GameMountRegistry {
    public:
        struct Status {
            std::string id;
            std::string title;
            uint32_t steamAppId;
            bool installed;
            bool mounted;
            bool required;
            std::filesystem::path installDir;
        };

        // The manager must outlive the registry. Manage registered IDs through this registry.
        explicit GameMountRegistry(MountManager& manager);
        ~GameMountRegistry();

        bool registerMount(std::unique_ptr<IGameMount> mount);
        // Required mounts cannot be disabled; they back the active game profile.
        // IDs may be marked required before registration; missing or unavailable
        // required IDs are reported by applyConfig().
        void setMountRequired(std::string_view id, bool required = true);
        [[nodiscard]] bool isMountRequired(std::string_view id) const;
        void discoverAll();
        void discoverAll(GameDiscoveryContext ctx);
        // False if the game is unavailable or its ID cannot be mounted. Source errors propagate.
        bool enableMount(std::string_view id, int priority = 0);
        bool disableMount(std::string_view id);
        [[nodiscard]] bool isInstalled(std::string_view id) const;
        [[nodiscard]] std::vector<Status> listMounts() const;

        [[nodiscard]] std::shared_ptr<IPackageSource> sourceFor(std::string_view id) const;
        [[nodiscard]] std::optional<AssetData> readFrom(std::string_view id, uint64_t pathHash, uint64_t extHash) const;

        // Loading establishes the desired state. Discover first, then apply it explicitly.
        // Invalid JSON and I/O errors throw. A failed parse leaves the previous config intact.
        // Schema: {"discoveryRoot":"...", "libraryPaths":["..."],
        //          "mounts":[{"id":"base", "enabled":true, "path":"..."}]}
        // Registered discovery providers may contribute a top-level root key; legacy
        // `*Root` root keys are also accepted when no provider is registered.
        // Only id and enabled are required in each entry. Paths are relative to the working directory.
        void loadConfig(const std::filesystem::path& file = "mounts.json");
        void saveConfig(const std::filesystem::path& file = "mounts.json") const;
        void setOverridePath(std::string id, std::filesystem::path path);
        // Returns IDs that are enabled/required but unavailable, including required IDs
        // that are not registered at all.
        [[nodiscard]] std::vector<std::string> applyConfig(int priority = 0);

    private:
        struct Entry {
            std::unique_ptr<IGameMount> mount;
            std::shared_ptr<IPackageSource> source;
            bool required = false;
        };
        struct Setting {
            bool enabled = false;
            std::filesystem::path path;
        };

        void discoverLocked(GameDiscoveryContext& ctx);
        bool activate(const std::string& id, Entry& entry, int priority);
        void deactivate(std::string_view id, Entry& entry);

        MountManager& m_manager;
        mutable std::mutex m_mutex;
        std::map<std::string, Entry, std::less<>> m_entries;
        std::set<std::string, std::less<>> m_requiredIds;
        std::map<std::string, Setting, std::less<>> m_settings;
        std::filesystem::path m_discoveryRoot;
        std::string m_discoveryRootKey;
        std::vector<std::filesystem::path> m_libraryPaths;
    };
}
