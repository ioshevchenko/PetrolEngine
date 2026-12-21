#include <SDL3/SDL.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

#include "core/Package/DirectoryPackageSource.hpp"
#include "core/Package/GameMountRegistry.hpp"
#include "csharp/runtime/CSharpHost.hpp"
#include "csharp/runtime/CSharpMount.hpp"
#include "csharp/runtime/CSharpOverlay.hpp"
#include "engine/Engine.hpp"
#include "world/Scene.hpp"

namespace {
    namespace fs = std::filesystem;

    void require(bool condition, std::string_view message) {
        if (!condition) throw std::runtime_error(std::string(message));
    }

    struct Fixture {
        explicit Fixture(const fs::path& mountAssembly)
            : root(fs::temp_directory_path() /
                   ("petrol-csharp-scene-" + std::to_string(SDL_GetPerformanceCounter()))),
              base(root / "base"), mounts(root / "mounts") {
            fs::create_directories(base);
            fs::create_directories(mounts);
            fs::copy_file(mountAssembly, mounts / mountAssembly.filename(),
                          fs::copy_options::overwrite_existing);
            std::ofstream(base / "placeholder.bin", std::ios::binary) << "fixture";
        }

        ~Fixture() {
            std::error_code error;
            fs::remove_all(root, error);
        }

        const fs::path root;
        const fs::path base;
        const fs::path mounts;
    };

    struct OutputCapture {
        OutputCapture() : previous(std::cout.rdbuf(buffer.rdbuf())) {}
        ~OutputCapture() { std::cout.rdbuf(previous); }
        [[nodiscard]] std::string text() const { return buffer.str(); }

        std::ostringstream buffer;
        std::streambuf* previous;
    };

    std::unique_ptr<core::package::IPackageSource> makeSource(const fs::path& root, uint64_t) {
        return std::make_unique<core::package::DirectoryPackageSource>(root);
    }

    // A non-C# runtime twin of DieselRuntime: it never drives managed scene ticks itself.
    struct DieselLikeRuntime final : core::IGameRuntime {
        explicit DieselLikeRuntime(core::GameRuntimeHost host) : host(std::move(host)) {}

        core::GameRuntimeSettings configure(const core::LaunchArguments&, int, char*[],
                                            const std::string&) override {
            return {};
        }
        void loadStartupAssets(render::DiligentRenderer*) override {}
        void start(const std::string&) override {}
        void tick(float dt, double, bool) override {
            if (host.updateScene) host.updateScene(dt, false);
        }
        void shutdown() override {}

        core::GameRuntimeHost host;
    };

    fs::path g_configureRuntimeDirectory;
    fs::path g_configureMountsDirectory;
    bool g_mountEnabled = false;

    void configureSceneMounts(core::package::GameMountRegistry& registry, uint64_t) {
        g_mountEnabled = false;
        if (csharp::registerCSharpMounts(registry, g_configureRuntimeDirectory,
                                         g_configureMountsDirectory) == 0)
            return;
        registry.discoverAll();
        g_mountEnabled = registry.enableMount("scene-fixture", 10);
    }

    void testOverlaySceneLifecycle(const fs::path& mountAssembly, const fs::path& modeAssembly,
                                   const fs::path& runtimeDirectory) {
        Fixture fixture(mountAssembly);
        OutputCapture capture;
        g_configureRuntimeDirectory = runtimeDirectory;
        g_configureMountsDirectory = fixture.mounts;
        core::Engine engine;
        DieselLikeRuntime* runtime = nullptr;
        const core::GameRuntimeFactory factory = [&](auto&, const auto&, core::GameRuntimeHost host) {
            auto result = std::make_unique<DieselLikeRuntime>(std::move(host));
            runtime = result.get();
            return result;
        };
        engine.addOverlay(std::make_unique<csharp::CSharpOverlay>(modeAssembly, runtimeDirectory));
        char program[] = "probe";
        char* argv[] = {program};
        engine.parseArgs(1, argv);
        require(engine.init(1, argv, "", nullptr, makeSource, factory, fixture.base, {},
                            configureSceneMounts),
                "Engine initialization failed for scene overlay test");
        require(g_mountEnabled, "Could not mount the C# scene fixture mount");

        constexpr float dt = 1.0f / 16.0f;
        bool resetTriggered = false;
        for (int frame = 0; frame < 256; ++frame)
        {
            engine.update(dt);
            if (!resetTriggered &&
                capture.text().find("scene tests passed") != std::string::npos)
            {
                require(runtime != nullptr, "Diesel-like runtime was not created");
                runtime->host.resetSession();
                resetTriggered = true;
            }
        }
        const auto output = capture.text();
        require(resetTriggered, "Scene instance tests did not finish before the reset:\n" + output);

        require(output.find("FAIL:") == std::string::npos,
                "Scene instance test reported a failure:\n" + output);
        require(output.find("scene test1 pass") != std::string::npos &&
                    output.find("scene test2 pass") != std::string::npos &&
                    output.find("scene test4 pass") != std::string::npos &&
                    output.find("scene physics pass") != std::string::npos &&
                    output.find("scene test5 pass") != std::string::npos &&
                    output.find("scene unmount pass") != std::string::npos &&
                    output.find("scene tests passed") != std::string::npos &&
                    output.find("scene session reset") != std::string::npos,
                "Scene instance tests did not complete:\n" + output);
        engine.shutdown();
    }

    void testEngineFallbackWithoutModeHost(const fs::path& mountAssembly,
                                           const fs::path& fallbackModeAssembly,
                                           const fs::path& runtimeDirectory) {
        Fixture fixture(mountAssembly);
        OutputCapture capture;
        g_configureRuntimeDirectory = runtimeDirectory;
        g_configureMountsDirectory = fixture.mounts;
        core::Engine engine;
        const core::GameRuntimeFactory factory = [](auto&, const auto&, core::GameRuntimeHost host) {
            return std::make_unique<DieselLikeRuntime>(std::move(host));
        };
        char program[] = "probe";
        char* argv[] = {program};
        engine.parseArgs(1, argv);
        require(engine.init(1, argv, "", nullptr, makeSource, factory, fixture.base, {},
                            configureSceneMounts),
                "Engine initialization failed for managed scene fallback test");
        require(g_mountEnabled, "Could not mount the C# scene fixture mount");

        // No CSharpRuntime and no overlay/ModeHost tick: start a mode host manually and let
        // Engine::update's managed scene fallback drive SceneInstance timers.
        csharp::CSharpHost host(runtimeDirectory);
        host.start(fallbackModeAssembly);

        constexpr float dt = 1.0f / 16.0f;
        for (int frame = 0; frame < 16; ++frame)
            engine.update(dt);

        const auto output = capture.text();
        require(output.find("FAIL:") == std::string::npos,
                "Managed scene fallback test reported a failure:\n" + output);
        require(output.find("fallback pass") != std::string::npos,
                "Engine::update did not tick SceneInstance timers without ModeHost:\n" + output);
        engine.shutdown();
        host.shutdown();
    }
}

int main(int argc, char* argv[]) {
    try {
        require(argc == 5, "Expected mount, scene test mode, fallback mode assemblies and runtime directory");
        require(SDL_Init(0), SDL_GetError());
        const fs::path mountAssembly = argv[1];
        const fs::path modeAssembly = argv[2];
        const fs::path fallbackModeAssembly = argv[3];
        const fs::path runtimeDirectory = argv[4];
        testOverlaySceneLifecycle(mountAssembly, modeAssembly, runtimeDirectory);
        testEngineFallbackWithoutModeHost(mountAssembly, fallbackModeAssembly, runtimeDirectory);
        SDL_Quit();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        SDL_Quit();
        return 1;
    }
}
