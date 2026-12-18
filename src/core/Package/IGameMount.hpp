#pragma once

#include "IPackageSource.hpp"

#include <filesystem>
#include <string_view>

namespace core::package {
    class GameDiscoveryContext;

    class IGameMount {
    public:
        virtual ~IGameMount() = default;

        [[nodiscard]] virtual std::string_view id() const = 0;
        [[nodiscard]] virtual std::string_view title() const = 0;
        [[nodiscard]] virtual uint32_t steamAppId() const = 0;

        // Refresh installation metadata without opening archives or changing an active source.
        virtual void initialize(const GameDiscoveryContext& ctx) = 0;
        [[nodiscard]] virtual bool isInstalled() const = 0;
        [[nodiscard]] virtual const std::filesystem::path& installDirectory() const = 0;

        [[nodiscard]] virtual std::shared_ptr<IPackageSource> mount() = 0;
        // Release mount-owned state. Outstanding source snapshots must remain usable.
        virtual void unmount() noexcept = 0;
    };
}
