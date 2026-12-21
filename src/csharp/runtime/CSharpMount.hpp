#pragma once

#include "core/Package/IGameMount.hpp"
#include "core/Package/MountManager.hpp"
#include "render/Model/ModelAsset.hpp"
#include "world/SceneAsset.hpp"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace core::package {
    class GameMountRegistry;
}

namespace csharp {
    // Values match Petrol.ResourceType in Petrol.Api.
    enum class ResourceType : int32_t {
        Model = 0,
        Texture = 1,
        Material = 2,
        Sound = 3,
        Scene = 4,
        Prefab = 5,
    };

    // Canonical CPU texture produced by Petrol.TextureBuilder. Format is one of
    // "rgba8", "bgra8", "rgb8", "r8" or "rgba32f"; pixels holds the decoded bytes.
    struct BuiltTexture {
        uint32_t width = 0;
        uint32_t height = 0;
        std::string format;
        std::vector<uint8_t> pixels;
    };

    // One C#-constructed engine resource, copied into native-owned storage.
    // Exactly one payload (matching `type`) is engaged for supported builder types.
    struct BuiltResource {
        ResourceType type = ResourceType::Model;
        std::optional<render::model::ModelAsset> model;
        std::optional<BuiltTexture> texture;
        std::optional<core::SceneAssetMaterial> material;
        std::optional<core::SceneAsset> scene;
    };

    namespace detail {
        struct MountSession;

        struct MountRegistration {
            std::string path;
            std::string extension;
            std::vector<uint8_t> bytes;
            int32_t loaderId = -1;
            ResourceType resourceType = ResourceType::Model;
            bool built = false;
        };
    }

    // IPackageSource snapshot produced by one managed mount(). Direct bytes and lazily
    // resolved resource-loader bytes are both copied into core-owned storage. Built
    // resources are stored as owned canonical engine resources and exposed through
    // readResource() (read() returns nullopt for them); active mounts also publish them
    // to ordinary engine loading paths through CSharpResourceBridge's neutral seams.
    class CSharpPackageSource final : public core::package::IPackageSource,
                                      public core::package::IMountStateListener {
    public:
        CSharpPackageSource(std::shared_ptr<detail::MountSession> session,
                            std::vector<detail::MountRegistration> registrations,
                            std::string mountId = {});
        ~CSharpPackageSource() override;

        CSharpPackageSource(const CSharpPackageSource&) = delete;
        CSharpPackageSource& operator=(const CSharpPackageSource&) = delete;

        [[nodiscard]] core::package::PackageFormat format() const override;
        [[nodiscard]] bool exists(uint64_t pathHash, uint64_t extHash) const override;
        [[nodiscard]] bool has(uint64_t pathHash, uint64_t extHash) const override;
        [[nodiscard]] std::optional<core::package::AssetData> read(uint64_t pathHash, uint64_t extHash) override;
        [[nodiscard]] std::vector<core::package::AssetRef> findByExtension(uint64_t extHash) const override;

        // Reads a C#-builder-produced canonical resource. Returns nullopt for raw byte
        // entries, missing entries, unsupported types, or loader/validation errors.
        // Successful results are cached in the source and returned as owned copies.
        [[nodiscard]] std::optional<BuiltResource>
            readResource(uint64_t pathHash, uint64_t extHash);

        // Catalog probe for built entries without invoking the managed loader. Used by
        // neutral loader registries to decide whether this source claims a path.
        [[nodiscard]] bool hasBuiltResource(uint64_t pathHash, uint64_t extHash,
                                            ResourceType expectedType) const;

        void load(uint64_t packageHash) override;
        void unload(uint64_t packageHash) override;
        [[nodiscard]] bool loaded(uint64_t packageHash) const override;
        [[nodiscard]] bool package_exists(uint64_t packageHash) const override;

        void onMountEvent(const core::package::MountEvent& event) override;
        [[nodiscard]] std::string mountId() const;
        [[nodiscard]] uint64_t mountGeneration() const;
        [[nodiscard]] int mountPriority() const;
        [[nodiscard]] uint64_t mountSequence() const;
        [[nodiscard]] bool mountEnabled() const;
        [[nodiscard]] bool hasMountEvent() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> m_impl;
    };

    // Neutral IGameMount backed by one BaseGameMount instance in a managed plugin assembly.
    class CSharpGameMount final : public core::package::IGameMount {
    public:
        CSharpGameMount(std::shared_ptr<detail::MountSession> session, int32_t index,
                        std::string id, std::string title, uint32_t steamAppId);
        ~CSharpGameMount() override;

        CSharpGameMount(const CSharpGameMount&) = delete;
        CSharpGameMount& operator=(const CSharpGameMount&) = delete;

        [[nodiscard]] std::string_view id() const override { return m_id; }
        [[nodiscard]] std::string_view title() const override { return m_title; }
        [[nodiscard]] uint32_t steamAppId() const override { return m_steamAppId; }

        void initialize(const core::package::GameDiscoveryContext& ctx) override;
        [[nodiscard]] bool isInstalled() const override;
        [[nodiscard]] const std::filesystem::path& installDirectory() const override { return m_installDirectory; }

        [[nodiscard]] std::shared_ptr<core::package::IPackageSource> mount() override;
        void unmount() noexcept override;

    private:
        std::shared_ptr<detail::MountSession> m_session;
        int32_t m_index;
        std::string m_id;
        std::string m_title;
        uint32_t m_steamAppId = 0;
        std::filesystem::path m_installDirectory;
        std::shared_ptr<CSharpPackageSource> m_activeSource;
    };

    // Loads every *.dll in mountsDirectory into a dedicated Coral load context and
    // instantiates each concrete BaseGameMount subclass found there.
    [[nodiscard]] std::vector<std::unique_ptr<CSharpGameMount>>
    loadCSharpMounts(const std::filesystem::path& runtimeDirectory,
                     const std::filesystem::path& mountsDirectory);

    // Convenience registration path for tests, main, and future plugin managers.
    std::size_t registerCSharpMounts(core::package::GameMountRegistry& registry,
                                     const std::filesystem::path& runtimeDirectory,
                                     const std::filesystem::path& mountsDirectory);
}
