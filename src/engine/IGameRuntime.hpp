#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>

#include <SDL3/SDL_events.h>

#include "core/Package/IPackageSource.hpp"

namespace render { class DiligentRenderer; }

namespace core {
    class LaunchArguments;
    namespace manager { class PackageManager; }

    using PackageSourceFactory = std::function<std::unique_ptr<package::IPackageSource>(
        const std::filesystem::path&, uint64_t languageHash)>;

    struct GameRuntimeHost {
        std::function<void()> pumpPlatformEvents;
        std::function<void(float)> beginInputFrame;
        std::function<void(float, bool)> updateScene;
        std::function<void()> resetSession;
        std::function<void()> detachSessionCallbacks;
    };

    struct GameRuntimeSettings {
        std::string windowName;
        std::string entrypoint;
        // False when configure() rejected the runtime configuration; the engine will not
        // proceed to loadStartupAssets()/start() in that case.
        bool ok = true;
    };

    class IGameRuntime {
    public:
        virtual ~IGameRuntime() = default;
        // Configure after mounting packages, before initializing engine subsystems.
        virtual GameRuntimeSettings configure(const LaunchArguments& args, int argc, char* argv[],
                                              const std::string& language) = 0;
        // Load startup assets after shader initialization, before creating the world.
        virtual void loadStartupAssets(render::DiligentRenderer* renderer) = 0;
        virtual void start(const std::string& entrypoint) = 0;
        virtual bool handleSdlEvent(const SDL_Event& event) { (void)event; return false; }
        virtual void tick(float dt, double totalTime, bool focused) = 0;
        [[nodiscard]] virtual bool quitRequested() const { return false; }
        virtual void shutdown() = 0;
    };

    using GameRuntimeFactory = std::function<std::unique_ptr<IGameRuntime>(
        manager::PackageManager&, const std::string&, GameRuntimeHost)>;
}
