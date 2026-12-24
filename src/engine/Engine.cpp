#include "Engine.hpp"
#include "network/CurlRequestHandler.hpp"
#include "physics/PhysicsWorld.hpp"

#include <iostream>
#include <stdexcept>

#include "input/InputSystem.hpp"
#include "core/Diagnostics/FrameProfiler.hpp"
#include "core/Math/Hash64.hpp"
#include "core/Package/MountManager.hpp"
#include "render/AnimationStateMachine.hpp"
#include "world/SessionLifecycle.hpp"
#include "PauseGating.hpp"
#include "ManagedSceneRuntime.hpp"

namespace core {

    Engine::Engine() = default;
    Engine::~Engine() = default;

    struct MeshVertex {
        float px, py, pz;   // позиция
        float nx, ny, nz;   // нормаль
    };

    void Engine::registerDefaultArguments(LaunchArguments& args) const {
        using F = LaunchArguments::Flags;

        args.registerArg("o", "", "<file>",
            "Load game configuration from <file>",
            [](const std::string&) {});

        args.registerArg("", "assets", "<dir>",
            "Assets directory to mount (overrides automatic discovery)",
            [](const std::string&) {});

        args.registerArg("", "language", "<lang>",
            "Localization language, e.g. english/russian (default: english)",
            [](const std::string&) {});

        args.registerFlag("v", "version", "Display engine version", []() {
            std::cout << "PetrolEngine v0.1\n";
        }, F::ExitAfter);

        args.registerFlag("d", "debug", "Enable debug mode");

        args.registerFlag("", "vr", "Run in VR mode", []() {
            std::cout << "VR not implemented yet\n";
        }, F::ExitAfter);

        // Draws the physics shapes over the scene. A launch flag rather than only an environment
        // variable, because an IDE run configuration does not reliably pass its environment to the
        // process — and this has to be switchable without rebuilding.
        args.registerFlag("", "collision-debug",
                          "Draw the physics collision shapes over the world", []() {
            Scene::setCollisionDebugEnabled(true);
            std::cout << "[collision] debug overlay enabled\n";
        });
    }

    void Engine::registerArgs() {
        m_launchArgs = std::make_unique<LaunchArguments>();
        registerDefaultArguments(*m_launchArgs);
    }

    ParseResult Engine::parseArgs(int argc, char* argv[], void (*registerModeArgs)(LaunchArguments&)) {
        registerArgs();
        if (registerModeArgs) registerModeArgs(*m_launchArgs);
        return m_launchArgs->parse(argc, argv);
    }

    bool Engine::init(int argc, char* argv[], const std::string& basePath, render::DiligentRenderer* renderer,
                      PackageSourceFactory makePackageSource, const GameRuntimeFactory& makeRuntime,
                      const std::filesystem::path& assetsDir,
                      const std::string& platformLanguage, ConfigureGameMounts configureGameMounts,
                      const std::vector<std::filesystem::path>& moduleShaderDirs) {
        // The application can run its window loop without starting a game.
        if (!makePackageSource || !makeRuntime) {
            m_input_manager = std::make_unique<input::InputSystem>();
            return true;
        }

        std::string language = m_launchArgs->getValue("language", "");
        if (language.empty()) language = platformLanguage;
        if (language.empty()) language = "english";
        const uint64_t languageHash = math::Hash64::hashString(language, 0);
        const auto assetPath = assetsDir.u8string();
        std::cout << "[engine] mounting assets: " << reinterpret_cast<const char*>(assetPath.c_str())
                  << " (language=" << language << ")\n";
        try {
            auto source = makePackageSource(assetsDir, languageHash);
            if (source && !dynamic_cast<package::MountManager*>(source.get())) {
                auto mounts = std::make_unique<package::MountManager>(source->format());
                mounts->mount("runtime_base", std::move(source), 0);
                source = std::move(mounts);
            }
            m_package_manager = std::make_unique<manager::PackageManager>(std::move(source));
            if (configureGameMounts) configureGameMounts(*m_package_manager->gameMounts(), languageHash);
        } catch (const std::runtime_error& error) {
            std::cerr << "[engine] Failed to mount assets. " << error.what()
                      << "\nUse --assets <dir> to select the game assets directory.\n";
            return false;
        }

        m_runtime = makeRuntime(*m_package_manager, basePath, {
            .pumpPlatformEvents = [this] { pumpPlatformEvents(); },
            .beginInputFrame = [this](float dt) {
                // Host services are not all live before loadStartupAssets() returns; a runtime
                // may call this early, so keep the callback safe until the input system exists.
                if (m_input_manager) m_input_manager->mouse()->tickTime(dt);
            },
            .updateScene = [this](float dt, bool paused) {
                // The world is gated while paused: paused frames run the scene update with
                // zero delta so poses/bookkeeping still resolve but nothing advances.
                if (m_world) m_world->update(simulationDelta(dt, paused));
            },
            .resetSession = [this] {
                // Tear down managed scene instances/components while their C# assemblies and
                // native objects are still alive and before unloading the old world units.
                managedSceneRuntime().resetSession();
                if (m_world) m_world->unloadAllUnits();
                ::world::sessionLifecycle().notifyReset();
                for (size_t i = 0; i < m_startedOverlays; ++i) m_overlays[i]->onSessionReset();
            },
            .detachSessionCallbacks = [] {}
        });
        if (!m_runtime) {
            std::cerr << "[engine] Failed to create the game runtime\n";
            return false;
        }

        const auto settings = m_runtime->configure(*m_launchArgs, argc, argv, language);
        if (!settings.ok) {
            std::cerr << "[engine] Game runtime rejected configuration\n";
            return false;
        }
        m_windowName = settings.windowName;

        if (renderer) {
            auto base = std::filesystem::path(basePath);
            auto shaderDir = base / "core" / "shaders";
            std::error_code shaderError;
            if (!std::filesystem::is_directory(shaderDir, shaderError) || shaderError)
                shaderDir = base / "shaders";
            renderer->initShaderSystem(shaderDir, base / "cache" / "shaders",
                                       moduleShaderDirs);
        }
        m_runtime->loadStartupAssets(renderer);

        m_input_manager = std::make_unique<input::InputSystem>();
        // До World: parseMaterialConfig резолвит <variable name="intensity" value="streetlight"/>
        // через эту таблицу. Оригинал заполняет её в ctor RenderInterface, тоже до уровня.
        m_light_intensity_db = std::make_unique<render::LightIntensityTable>(1.0f);
        if (!m_light_intensity_db->load()) {
            std::printf("[LightIntensityDB] таблица яркостей не загружена: все именованные "
                        "пресеты резолвятся в 0.0, материалы с такими пресетами уйдут в чёрное\n");
        }
        physics::PhysicsWorld::instance().init();
        m_world = std::make_unique<Scene>();
        m_world->init(renderer);

        m_runtime->start(settings.entrypoint);
        m_runtimeStarted = true;
        while (m_startedOverlays < m_overlays.size())
            m_overlays[m_startedOverlays++]->onStart();
        return true;
    }

    void Engine::addOverlay(std::unique_ptr<IRuntimeOverlay> overlay) {
        if (!overlay) return;
        m_overlays.push_back(std::move(overlay));
        if (m_runtimeStarted) m_overlays[m_startedOverlays++]->onStart();
    }

    bool Engine::isQuitRequested() const {
        return m_quitRequested || (m_runtime && m_runtime->quitRequested());
    }

    void Engine::update(float dt) {
        if (isQuitRequested() || !m_input_manager) return;

        managedSceneRuntime().beginFrame();
        if (m_runtime) {
            if (dt > MAX_DT) dt = MAX_DT;
            m_totalTime += dt;
            {
                PETROL_PROFILE_SCOPE("Runtime::tick");
                m_runtime->tick(dt, m_totalTime, m_windowFocused);
            }
            {
                PETROL_PROFILE_SCOPE("Overlays::postTick");
                for (size_t i = 0; i < m_startedOverlays; ++i) m_overlays[i]->onPostTick(dt);
            }
        }
        {
            PETROL_PROFILE_SCOPE("ManagedScene::fallback");
            managedSceneRuntime().finishFrame(dt);
        }
        m_input_manager->endFrame();
    }

    void Engine::fixedUpdate(float fixedDt) {
        managedSceneRuntime().fixedUpdate(fixedDt);
    }

    void Engine::pumpPlatformEvents() {
        network::request::CurlRequestHandler::updateAll();
    }

    void Engine::onWindowFocusChanged(bool focused) {
        m_windowFocused = focused;
    }

    void Engine::handleEvent(const SDL_Event *event) const {
        m_input_manager->handleEvent(*event);
        if (m_runtime) m_runtime->handleSdlEvent(*event);
    }

    void Engine::shutdown() {
        m_runtimeStarted = false;
        while (m_startedOverlays > 0) m_overlays[--m_startedOverlays]->onShutdown();
        m_overlays.clear();
        if (m_runtime) {
            m_runtime->shutdown();
            m_runtime.reset();
        }
        // Cleanup any managed scene state left after runtime/overlay teardown. ModeHost's
        // OnShutdown already cleared the scene while its assembly was still loaded.
        managedSceneRuntime().shutdown();
        m_light_intensity_db.reset();
        m_world.reset();
        render::AnimationStateMachine::clearGlobalCaches();
        m_input_manager.reset();
        m_launchArgs.reset();
        m_package_manager.reset();
    }
}
