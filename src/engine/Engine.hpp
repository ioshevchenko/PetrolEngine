#ifndef PETROLENGINE_ENGINE_HPP
#define PETROLENGINE_ENGINE_HPP

#include <filesystem>
#include <memory>
#include <string>
#include <vector>
#include "IGameRuntime.hpp"
#include "IRuntimeOverlay.hpp"
#include "core/LaunchArguments.hpp"
#include "core/Manager/PackageManager.hpp"
#include "render/LightIntensityTable.hpp"
#include "input/InputSystem.hpp"
#include "world/Scene.hpp"

namespace core {
    class Engine {
        std::unique_ptr<LaunchArguments> m_launchArgs;
        std::unique_ptr<input::InputSystem> m_input_manager;
        std::unique_ptr<Scene> m_world;
        std::unique_ptr<render::LightIntensityTable> m_light_intensity_db;
        std::unique_ptr<manager::PackageManager> m_package_manager;
        std::unique_ptr<IGameRuntime> m_runtime;
        std::vector<std::unique_ptr<IRuntimeOverlay>> m_overlays;
        size_t m_startedOverlays = 0;
        bool m_runtimeStarted = false;

        std::string m_windowName;

        double m_totalTime = 0.0;
        uint64_t m_frameCounter = 0;
        bool m_windowFocused = true;
        bool m_quitRequested = false;

        static constexpr float MAX_DT = 0.1f;

        void registerArgs();
        void pumpPlatformEvents();

    public:
        Engine();
        ~Engine();

        // Runs before SDL and other application services, so --help/--version exit without bringing any of
        // them up. init() reads the values parsed here.
        ParseResult parseArgs(int argc, char* argv[], void (*registerModeArgs)(LaunchArguments&) = nullptr);
        // Registers the engine's built-in CLI options on a caller-provided argument set.
        // Used to compute reserved names before dynamic modules register their own options.
        void registerDefaultArguments(LaunchArguments& args) const;
        [[nodiscard]] const LaunchArguments& launchArguments() const { return *m_launchArgs; }
        using PackageSourceFactory = ::core::PackageSourceFactory;
        using ConfigureGameMounts = void (*)(package::GameMountRegistry&, uint64_t languageHash);
        bool init(int argc, char* argv[], const std::string& basePath, render::DiligentRenderer* renderer,
                  PackageSourceFactory makePackageSource, const GameRuntimeFactory& makeRuntime,
                  const std::filesystem::path& assetsDir,
                  const std::string& platformLanguage = {}, ConfigureGameMounts configureGameMounts = nullptr,
                  const std::vector<std::filesystem::path>& moduleShaderDirs = {});
        void update(float dt);
        void fixedUpdate(float fixedDt);
        void addOverlay(std::unique_ptr<IRuntimeOverlay> overlay);
        void shutdown();

        void onWindowFocusChanged(bool focused);

        void requestQuit() { m_quitRequested = true; }
        [[nodiscard]] bool isQuitRequested() const;

        [[nodiscard]] const std::string& windowName() const { return m_windowName; }
        [[nodiscard]] double totalTime() const { return m_totalTime; }
        [[nodiscard]] uint64_t frameCounter() const { return m_frameCounter; }

        void handleEvent(const SDL_Event * event) const;
    };
}

#endif
