#include <SDL3/SDL.h>
#include <SDL3/SDL_mouse.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

#include "core/Manager/PackageManager.hpp"
#include "core/Math/Hash64.hpp"
#include "core/Package/DirectoryPackageSource.hpp"
#include "core/Package/GameMountRegistry.hpp"
#include "csharp/runtime/CSharpOverlay.hpp"
#include "csharp/runtime/CSharpRuntime.hpp"
#include "engine/Engine.hpp"
#include "input/KeyboardController.hpp"
#include "world/Scene.hpp"
#include "world/SceneAssetLoader.hpp"

#ifdef PETROL_ENABLE_RMLUI
#include "rmlui/RmlUiHost.hpp"
#endif

namespace {
    namespace fs = std::filesystem;

    void require(bool condition, std::string_view message) {
        if (!condition) throw std::runtime_error(std::string(message));
    }

    struct Fixture {
        explicit Fixture(const fs::path& source)
            : directory(fs::temp_directory_path() / ("petrol-csharp-" + std::to_string(SDL_GetPerformanceCounter()))),
              assembly(directory / "TestMode.dll"), source(source) {
            fs::create_directories(directory / "base");
            fs::create_directory(directory / "game");
            std::ofstream(directory / "base" / "external.unit") << "<unit/>";
            std::ofstream(directory / "game" / "fixture.unit") << "<unit/>";
            {
                std::ofstream payload(directory / "game" / "payload.bin", std::ios::binary);
                const unsigned char bytes[] = {0x00, 0x42, 0xff};
                payload.write(reinterpret_cast<const char*>(bytes), sizeof(bytes));
            }
            restoreAssembly();
        }

        ~Fixture() {
            std::error_code error;
            fs::remove_all(directory, error);
        }

        void restoreAssembly() const { fs::copy_file(source, assembly, fs::copy_options::overwrite_existing); }

        const fs::path directory;
        const fs::path assembly;
        const fs::path source;
    };

    struct Output {
        Output() : previous(std::cout.rdbuf(buffer.rdbuf())) {}
        ~Output() { std::cout.rdbuf(previous); }

        void expect(std::initializer_list<std::string_view> expected) {
            const auto output = buffer.str();
            std::istringstream lines(output);
            auto next = expected.begin();
            for (std::string line; std::getline(lines, line);) {
                if (!line.starts_with("[C#] ") && !line.starts_with("[test] ")) continue;
                if (next == expected.end() || *next != line)
                    throw std::runtime_error("Unexpected lifecycle output:\n" + output);
                ++next;
            }
            if (next != expected.end()) throw std::runtime_error("Incomplete lifecycle output:\n" + output);
            buffer.str({});
        }

        std::ostringstream buffer;
        std::streambuf* previous;
    };

    std::unique_ptr<core::package::IPackageSource> makeSource(const fs::path& root, uint64_t) {
        return std::make_unique<core::package::DirectoryPackageSource>(root);
    }

    // Neutral scene-asset loader registered in place of game-runtime providers so the base C#
    // test exercises registry dispatch and missing-asset handling without a game runtime.
    struct TestAssetLoader {
        TestAssetLoader() {
            core::SceneAssetLoader loader;
            loader.id = "csharp-test";
            loader.priority = 100;
            loader.assetExists = [](const core::Scene&, core::Idstring id) {
                const auto* packages = core::manager::PackageManager::instance();
                return packages && packages->has(id.raw_hash(), core::math::Hash64::hashString("unit", 0));
            };
            loader.spawnAsset = [](const core::Scene& scene, core::Idstring id,
                                   core::math::Vector3 position, core::math::Quaternion rotation) -> GameObject* {
                auto unit = std::make_shared<GameObject>(rotation, position, id);
                scene.addGameObject(unit);
                return unit.get();
            };
            core::SceneAssetLoaderRegistry::instance().registerLoader(std::move(loader));
        }

        TestAssetLoader(const TestAssetLoader&) = delete;
        TestAssetLoader& operator=(const TestAssetLoader&) = delete;

        ~TestAssetLoader() {
            core::SceneAssetLoaderRegistry::instance().unregisterLoader("csharp-test");
        }
    };

    class TestMount final : public core::package::IGameMount {
    public:
        explicit TestMount(fs::path directory) : m_directory(std::move(directory)) {}

        std::string_view id() const override { return "test"; }
        std::string_view title() const override { return "Fixture \xc3\xa9"; }
        uint32_t steamAppId() const override { return 0; }
        void initialize(const core::package::GameDiscoveryContext&) override {
            m_installed = fs::is_directory(m_directory);
        }
        bool isInstalled() const override { return m_installed; }
        const fs::path& installDirectory() const override { return m_directory; }
        std::shared_ptr<core::package::IPackageSource> mount() override {
            return std::make_shared<core::package::DirectoryPackageSource>(m_directory);
        }
        void unmount() noexcept override {}

    private:
        fs::path m_directory;
        bool m_installed = false;
    };

    void registerTestMount(core::manager::PackageManager& packages, const Fixture& fixture) {
        auto* registry = packages.gameMounts();
        require(registry && registry->registerMount(std::make_unique<TestMount>(fixture.directory / "game")),
                "Could not register the test mount on the engine's package source");
        registry->discoverAll();
    }

    void sendKey(core::Engine& engine, SDL_Scancode key) {
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.scancode = key;
        engine.handleEvent(&event);
    }

#ifdef PETROL_ENABLE_RMLUI
    void clickUi() {
        auto* host = rmlui::RmlUiHost::active();
        require(host != nullptr, "The headless RmlUi host is not active");
        host->setInputMode(rmlui::UiInputMode::Interactive);
        host->update();
        SDL_Event move{};
        move.type = SDL_EVENT_MOUSE_MOTION;
        move.motion.x = 10;
        move.motion.y = 10;
        host->handleSdlEvent(move);
        SDL_Event down{};
        down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        down.button.button = SDL_BUTTON_LEFT;
        host->handleSdlEvent(down);
        SDL_Event up{};
        up.type = SDL_EVENT_MOUSE_BUTTON_UP;
        up.button.button = SDL_BUTTON_LEFT;
        host->handleSdlEvent(up);
        host->setInputMode(rmlui::UiInputMode::Passthrough);
        host->update();
    }
#endif

    void testRuntime(const Fixture& fixture, const fs::path& runtimeDirectory) {
        Output output;
        core::Engine engine;
        csharp::CSharpRuntime* runtime = nullptr;
        const core::GameRuntimeFactory factory = [&](auto& packages, const auto&, core::GameRuntimeHost host) {
            registerTestMount(packages, fixture);
            host.updateScene = [update = std::move(host.updateScene)](float dt, bool paused) {
                require(!paused, "Standalone mode paused the scene");
                std::cout << "[test] scene\n";
                update(dt, paused);
            };
            auto result = std::make_unique<csharp::CSharpRuntime>(std::move(host), runtimeDirectory);
            runtime = result.get();
            return result;
        };
        char program[] = "probe";
        char option[] = "--csharp";
        const auto path = fixture.assembly.u8string();
        std::string assembly(path.begin(), path.end());
        char* argv[] = {program, option, assembly.data()};
        engine.parseArgs(3, argv, [](core::LaunchArguments& args) { args.registerArg("", "csharp", "<dll>", "", {}); });
        require(engine.init(3, argv, "", nullptr, makeSource, factory, fixture.directory / "base"),
                "Engine initialization failed");
        output.expect({"[C#] start", "[C#] component start", "[C#] native calls passed"});
#ifdef PETROL_ENABLE_RMLUI
        clickUi();
        output.expect({"[C#] ui click"});
#endif
        const auto& units = core::Scene::instance()->unitManager()->getUnits();
        require(units.size() == 1 && !units.front()->isVisible(), "Managed object visibility did not reach the scene");
        const auto& cameras = core::Scene::instance()->renderCameras();
        require(cameras.size() == 1, "Standalone camera was not activated");
        const auto position = cameras.front()->position();
        require(cameras.front()->fov() == 62.f && position.x == 8 && position.y == 9 && position.z == 10 &&
                    cameras.front()->rotation() == core::math::Quaternion{0, 0, 1, 0},
                "Standalone camera did not receive managed settings");

        engine.update(1.f / 120);
        output.expect({"[C#] update", "[C#] component update", "[test] scene", "[C#] late", "[C#] component late"});
#ifdef PETROL_ENABLE_RMLUI
        clickUi();
        output.expect({});
#endif
        engine.update(1.f / 120);
        output.expect({"[C#] fixed", "[C#] component fixed", "[C#] update", "[C#] component update",
                       "[test] scene", "[C#] late", "[C#] component late"});
        engine.update(1.f);
        output.expect({"[C#] fixed", "[C#] component fixed", "[C#] fixed", "[C#] component fixed",
                       "[C#] fixed", "[C#] component fixed", "[C#] fixed", "[C#] component fixed",
                       "[C#] fixed", "[C#] component fixed", "[C#] update", "[C#] component update",
                       "[test] scene", "[C#] late", "[C#] component late"});

        std::ofstream(fixture.assembly, std::ios::binary | std::ios::trunc) << "invalid assembly";
        require(!runtime->reloadAssembly(), "Invalid assembly replaced the live mode");
        engine.update(0.f);
        output.expect({"[C#] update", "[C#] component update", "[test] scene", "[C#] late", "[C#] component late"});
        fixture.restoreAssembly();
        require(runtime->reloadAssembly(), "Could not reload the assembly");
        output.expect({"[C#] shutdown", "[C#] component destroy", "[C#] start", "[C#] component start",
                       "[C#] native calls passed"});
        engine.shutdown();
        output.expect({"[C#] shutdown", "[C#] component destroy"});
    }

    struct BaseRuntime : core::IGameRuntime {
        explicit BaseRuntime(core::GameRuntimeHost host) : host(std::move(host)) {}

        core::GameRuntimeSettings configure(const core::LaunchArguments&, int, char*[], const std::string&) override {
            return {};
        }
        void loadStartupAssets(render::DiligentRenderer*) override {}
        void start(const std::string&) override {
            auto* world = core::Scene::instance();
            world->setUnitDeletionHandler([](core::Scene& world, GameObject* unit) {
                std::cout << "[test] gameplay delete\n";
                world.deleteUnit(unit);
            });
            require(world->spawnUnit(core::Idstring("external"), {7, 8, 9},
                        core::math::Quaternion::identity()) != nullptr, "Could not spawn the external object");
            std::cout << "[test] base start\n";
        }
        void tick(float, double, bool) override {
            const auto* keyboard = input::InputSystem::instance()->keyboard();
            if (keyboard->pressed(input::KeyboardController::scancodeHash(SDL_SCANCODE_F7)))
                std::cout << "[test] base pressed\n";
        }
        void shutdown() override {
            require(core::Scene::instance() != nullptr, "World destroyed before runtime shutdown");
            std::cout << "[test] base shutdown\n";
        }

        core::GameRuntimeHost host;
    };

    void testOverlay(const Fixture& fixture, const fs::path& runtimeDirectory) {
        Output output;
        core::Engine engine;
        BaseRuntime* base = nullptr;
        const core::GameRuntimeFactory factory = [&](auto& packages, const auto&, core::GameRuntimeHost host) {
            registerTestMount(packages, fixture);
            auto result = std::make_unique<BaseRuntime>(std::move(host));
            base = result.get();
            return result;
        };
        engine.addOverlay(std::make_unique<csharp::CSharpOverlay>(fixture.assembly, runtimeDirectory));
        char program[] = "probe";
        char* argv[] = {program};
        engine.parseArgs(1, argv);
        require(engine.init(1, argv, "", nullptr, makeSource, factory, fixture.directory / "base"),
                "Engine initialization failed");
        output.expect({"[test] base start", "[C#] start", "[test] gameplay delete", "[C#] found external", "[C#] component start",
                       "[C#] native calls passed"});
#ifdef PETROL_ENABLE_RMLUI
        clickUi();
        output.expect({"[C#] ui click"});
#endif

        sendKey(engine, SDL_SCANCODE_F7);
        SDL_Event motion{};
        motion.type = SDL_EVENT_MOUSE_MOTION;
        motion.motion.xrel = 3;
        motion.motion.yrel = -2;
        engine.handleEvent(&motion);
        engine.update(1.f / 60);
        output.expect({"[test] base pressed", "[C#] fixed", "[C#] component fixed", "[C#] update", "[C#] down",
                       "[C#] pressed", "[C#] mouse delta", "[C#] component update", "[C#] late", "[C#] component late"});
#ifdef PETROL_ENABLE_RMLUI
        clickUi();
        output.expect({});
#endif
        const auto* keyboard = input::InputSystem::instance()->keyboard();
        require(!keyboard->pressed(input::KeyboardController::scancodeHash(SDL_SCANCODE_F7)),
                "Input edge was not cleared after the overlay tick");

        sendKey(engine, SDL_SCANCODE_F8);
        engine.update(1.f / 60);
        output.expect({"[C#] fixed", "[C#] component fixed", "[C#] update", "[C#] down", "[C#] component update",
                       "[C#] late", "[C#] component late"});
        engine.update(1.f / 60);
        output.expect({"[C#] shutdown", "[C#] component destroy", "[C#] start", "[test] gameplay delete", "[C#] found external",
                       "[C#] component start", "[C#] native calls passed", "[C#] fixed", "[C#] component fixed",
                       "[C#] update", "[C#] down", "[C#] component update", "[C#] late", "[C#] component late"});
        base->host.resetSession();
        output.expect({"[C#] component destroy", "[C#] reset"});
        engine.update(1.f / 60);
        output.expect({"[C#] fixed", "[C#] update", "[C#] down", "[C#] late"});
        engine.shutdown();
        output.expect({"[C#] shutdown", "[test] base shutdown"});
    }
    void testSandboxRejectsMaliciousMode(const fs::path& badAssembly, const fs::path& runtimeDirectory) {
        csharp::CSharpHost host(runtimeDirectory);
        bool rejected = false;
        try {
            host.start(badAssembly);
        } catch (const std::exception&) {
            rejected = true;
        }
        require(rejected, "CSharpHost accepted a malicious mode assembly that violates sandbox rules");
    }
}

int main(int argc, char* argv[]) {
    try {
        require(argc >= 3, "Expected the test assembly and runtime directory");
        require(SDL_Init(0), SDL_GetError());
#ifdef PETROL_ENABLE_RMLUI
        rmlui::RmlUiHost rmlHost;
        require(rmlHost.initHeadless(320, 180), "Could not initialize the headless RmlUi host");
#endif
        Fixture fixture(argv[1]);
        const fs::path runtimeDirectory = argv[2];
        const TestAssetLoader assetLoader;
        (void)assetLoader;
        testRuntime(fixture, runtimeDirectory);
        testOverlay(fixture, runtimeDirectory);
        if (argc >= 4) {
            testSandboxRejectsMaliciousMode(argv[3], runtimeDirectory);
        }
        SDL_Quit();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        SDL_Quit();
        return 1;
    }
}
