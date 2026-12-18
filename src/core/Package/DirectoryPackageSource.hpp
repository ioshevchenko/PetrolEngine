#pragma once

#include "IPackageSource.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>

namespace core::package {

    class DirectoryPackageSource final : public IPackageSource {
    public:
        enum class Layout { RootRelative, ModOverrides };

        // Extensions use lowercase names without dots. An empty list admits all extensions.
        explicit DirectoryPackageSource(const std::filesystem::path& root, Layout layout = Layout::RootRelative,
                                        std::span<const std::string_view> allowedExtensions = {});

        [[nodiscard]] PackageFormat format() const override { return PackageFormat::Directory; }
        [[nodiscard]] bool exists(uint64_t pathHash, uint64_t extHash) const override;
        [[nodiscard]] bool has(uint64_t pathHash, uint64_t extHash) const override;
        [[nodiscard]] std::optional<AssetData> read(uint64_t pathHash, uint64_t extHash) override;
        [[nodiscard]] std::vector<AssetRef> findByExtension(uint64_t extHash) const override;
        [[nodiscard]] std::vector<std::string> listFiles() const;

        // Loose assets are always available and have no named packages.
        void load(uint64_t) override {}
        void unload(uint64_t) override {}
        [[nodiscard]] bool loaded(uint64_t) const override { return false; }
        [[nodiscard]] bool package_exists(uint64_t) const override { return false; }

    private:
        void index(const std::filesystem::path& root, std::span<const std::string_view> allowedExtensions);
        [[nodiscard]] const std::filesystem::path* find(uint64_t pathHash, uint64_t extHash) const;

        const std::filesystem::path m_root;
        // Written only during construction. Each read opens its own stream.
        std::unordered_map<uint64_t, std::unordered_map<uint64_t, std::filesystem::path>> m_filesByExtension;
    };

}
