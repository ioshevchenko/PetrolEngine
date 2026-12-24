#define SDL_MAIN_USE_CALLBACKS 1
// The SDL entry point lives in the thin launcher executable; this translation unit
// is built into PetrolEngine.App and exports petrol_run_app().
#define SDL_MAIN_HANDLED 1

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <exception>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

#include "core/Diagnostics/FrameProfiler.hpp"
#include "core/Diagnostics/HangWatchdog.hpp"
#include "core/Language.hpp"
#include "core/LaunchArguments.hpp"
#include "core/Math/Hash64.hpp"
#include "core/Package/GameMountRegistry.hpp"
#include "core/Package/MountManager.hpp"
#include "engine/Engine.hpp"
#include "engine/EngineModule.hpp"
#include "engine/GameMode.hpp"
#include "engine/ModuleHost.hpp"
#include "input/InputSystem.hpp"
#include "render/DiligentRenderer.hpp"
#include "render/Font/FontManager.h"
#include "world/Scene.hpp"

#ifdef PETROL_ENABLE_CSHARP
#include <algorithm>

#include <vector>

#include "core/Package/DirectoryPackageSource.hpp"
#include "csharp/runtime/ManagedPaths.hpp"
#include "csharp/runtime/CSharpMount.hpp"
#include "csharp/runtime/CSharpOverlay.hpp"
#include "csharp/runtime/CSharpRuntime.hpp"

static void registerCSharpLaunchArguments(core::LaunchArguments& args) {
    args.registerFlag("", "debug-overlay", "Enable the built-in debug overlay (F1/F2)", {});
    args.registerArg("", "csharp", "<assembly.dll>", "Run a standalone C# game mode", {},
                     core::LaunchArguments::Hidden);
    args.registerArg("", "csharp-overlay", "<assembly.dll>", "Add a C# overlay to the active runtime", {},
                     core::LaunchArguments::Hidden);
}

static std::filesystem::path csharpPath(std::string_view value) {
    return std::u8string(value.begin(), value.end());
}

static std::filesystem::path resolveShadersDirectory(const std::filesystem::path& basePath) {
    std::error_code error;
    const auto nested = basePath / "core" / "shaders";
    if (std::filesystem::is_directory(nested, error) && !error) return nested;
    return basePath / "shaders";
}

static std::filesystem::path csharpExecutableBasePath() {
    if (const char* rawBase = SDL_GetBasePath(); rawBase && *rawBase) {
        auto base = std::filesystem::path(rawBase);
        // The launcher executable lives in the runtime root. Normalize a path that points
        // inside bin/<platform> back to the root for compatibility with standalone runs.
        const auto leaf = base.filename().string();
        if ((leaf == "win64" || leaf == "linux64" || leaf == "macos") &&
            base.parent_path().filename() == "bin")
            base = base.parent_path().parent_path();
        return base;
    }
    return {};
}

static std::vector<std::filesystem::path> findCSharpMountsDirectories(
        const std::filesystem::path& basePath,
        const std::vector<std::filesystem::path>& moduleDirectories) {
    namespace fs = std::filesystem;
    std::vector<fs::path> directories;
    std::vector<fs::path> seen;
    const auto addDirectory = [&directories, &seen](const fs::path& directory) {
        if (directory.empty()) return;
        std::error_code error;
        if (!fs::is_directory(directory, error) || error) return;
        fs::path normalized = fs::weakly_canonical(directory, error);
        if (error) normalized = directory.lexically_normal();
        if (std::find(seen.begin(), seen.end(), normalized) != seen.end()) return;
        seen.push_back(std::move(normalized));
        directories.push_back(directory);
    };
    std::vector<fs::path> roots;
    const auto addRoot = [&roots](const fs::path& root) {
        if (root.empty()) return;
        std::error_code error;
        fs::path normalized = fs::weakly_canonical(root, error);
        if (error) normalized = root.lexically_normal();
        if (std::find(roots.begin(), roots.end(), normalized) == roots.end())
            roots.push_back(std::move(normalized));
    };
    addRoot(basePath);
    std::error_code cwdError;
    addRoot(fs::current_path(cwdError));
    for (const auto& root : roots) {
        addDirectory(root / "mounts");
        addDirectory(root / "config" / "mounts");
    }
    // Packaged C# mounts shipped inside an initialized module directory:
    // modules/<id>/mounts/*.dll.
    for (const auto& moduleDirectory : moduleDirectories)
        addDirectory(moduleDirectory / "mounts");
    return directories;
}

static void reportCSharpMountsError(const std::filesystem::path& directory, const char* message) {
    const auto utf8 = directory.u8string();
    std::cerr << "[startup] Failed to load C# game mounts from "
              << reinterpret_cast<const char*>(utf8.c_str()) << ": " << message << '\n';
}

static void reportCSharpMountFailure(std::string_view id, const char* phase, const char* message) {
    std::cerr << "[startup] C# game mount '" << id << "' " << phase << " failed: " << message << '\n';
}

// Keeps a single failing managed mount from aborting discovery or activation of the remaining
// C# and native mounts.
class IsolatedCSharpGameMount final : public core::package::IGameMount {
public:
    explicit IsolatedCSharpGameMount(std::unique_ptr<csharp::CSharpGameMount> mount)
        : m_mount(std::move(mount)) {}

    [[nodiscard]] std::string_view id() const override { return m_mount->id(); }
    [[nodiscard]] std::string_view title() const override { return m_mount->title(); }
    [[nodiscard]] uint32_t steamAppId() const override { return m_mount->steamAppId(); }

    void initialize(const core::package::GameDiscoveryContext& context) override {
        try {
            m_mount->initialize(context);
            m_discoveryFailed = false;
        } catch (const std::exception& error) {
            m_discoveryFailed = true;
            reportCSharpMountFailure(m_mount->id(), "discovery", error.what());
        } catch (...) {
            m_discoveryFailed = true;
            reportCSharpMountFailure(m_mount->id(), "discovery", "unknown error");
        }
    }

    [[nodiscard]] bool isInstalled() const override {
        if (m_discoveryFailed) return false;
        try {
            return m_mount->isInstalled();
        } catch (const std::exception& error) {
            reportCSharpMountFailure(m_mount->id(), "installation check", error.what());
            return false;
        } catch (...) {
            reportCSharpMountFailure(m_mount->id(), "installation check", "unknown error");
            return false;
        }
    }

    [[nodiscard]] const std::filesystem::path& installDirectory() const override {
        return m_mount->installDirectory();
    }

    [[nodiscard]] std::shared_ptr<core::package::IPackageSource> mount() override {
        try {
            return m_mount->mount();
        } catch (const std::exception& error) {
            reportCSharpMountFailure(m_mount->id(), "mount", error.what());
            return {};
        } catch (...) {
            reportCSharpMountFailure(m_mount->id(), "mount", "unknown error");
            return {};
        }
    }

    void unmount() noexcept override { m_mount->unmount(); }

private:
    std::unique_ptr<csharp::CSharpGameMount> m_mount;
    bool m_discoveryFailed = false;
};

static void registerCSharpGameMounts(
        core::package::GameMountRegistry& registry,
        const std::vector<std::filesystem::path>& moduleDirectories) {
    const auto basePath = csharpExecutableBasePath();
    const auto mountsDirectories = findCSharpMountsDirectories(basePath, moduleDirectories);
    if (mountsDirectories.empty()) return;
    auto runtimeDirectory = basePath;
    if (runtimeDirectory.empty()) {
        std::error_code error;
        runtimeDirectory = std::filesystem::current_path(error);
    }
    for (const auto& mountsDirectory : mountsDirectories) {
        try {
            auto mounts = csharp::loadCSharpMounts(runtimeDirectory, mountsDirectory);
            for (auto& mount : mounts) {
                if (!mount) continue;
                const std::string id(mount->id());
                if (!registry.registerMount(std::make_unique<IsolatedCSharpGameMount>(std::move(mount))))
                    std::cerr << "[startup] C# game mount '" << id << "' is already registered; ignored\n";
            }
        } catch (const std::exception& error) {
            reportCSharpMountsError(mountsDirectory, error.what());
        } catch (...) {
            reportCSharpMountsError(mountsDirectory, "unknown error");
        }
    }
}

static std::unique_ptr<core::package::IPackageSource> standalonePackageSource(const std::filesystem::path& path, uint64_t) {
    return std::make_unique<core::package::DirectoryPackageSource>(path);
}
#endif

#ifdef PETROL_ENABLE_RMLUI
#include "core/Manager/PackageManager.hpp"
#include "engine/RmlUiScriptBridge.hpp"
#include "rmlui/RmlUiHost.hpp"

static std::unique_ptr<rmlui::RmlUiHost> rmlHost;
static core::RmlUiScriptBridge rmlScriptBridge;
static std::string rmlDocumentPath;
static bool gameHidesCursor = false;
static bool rmlCursorOverride = false;

static bool rmlUsesPointer() {
    return rmlHost && rmlHost->inputMode() != rmlui::UiInputMode::Passthrough;
}

static void updateRmlCursor() {
    const bool uiUsesPointer = rmlUsesPointer();
    if (uiUsesPointer == rmlCursorOverride) return;
    rmlCursorOverride = uiUsesPointer;
    if (uiUsesPointer) SDL_ShowCursor();
    else if (gameHidesCursor) SDL_HideCursor();
    else SDL_ShowCursor();
}

static void loadSystemFallbackFont(rmlui::RmlUiHost& host) {
    const char* candidates[] = {
#ifdef _WIN32
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf",
#else
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",
#endif
    };
    bool aliasLoaded = false;
    for (const char* candidate : candidates) {
        std::error_code error;
        if (!std::filesystem::is_regular_file(candidate, error)) continue;
        if (!host.loadFontFace(candidate, "", true)) continue;
        if (!aliasLoaded) {
            host.loadFontFace(candidate, "sans-serif", false);
            aliasLoaded = true;
        }
    }
}
#endif

static SDL_Window *window = nullptr;
static std::unique_ptr<render::DiligentRenderer> gfx;
static std::unique_ptr<core::Engine> engine;
static core::EngineModuleRegistry engineModules;
static Uint64 lastTick = 0;
static core::GameModeManifest activeMode;
static std::filesystem::path activeModeAssetsDir;
static std::filesystem::path g_executableBasePath;
static std::vector<std::filesystem::path> g_explicitModuleDirectories;

static std::string detectSystemLanguage() {
    int count = 0;
    SDL_Locale** locales = SDL_GetPreferredLocales(&count);
    std::string language;
    if (locales) {
        for (int i = 0; i < count && language.empty(); ++i) {
            const SDL_Locale* locale = locales[i];
            if (!locale) continue;
            const std::string_view localeLanguage =
                    locale->language ? std::string_view(locale->language) : std::string_view{};
            const std::string_view localeCountry =
                    locale->country ? std::string_view(locale->country) : std::string_view{};
            language = core::languageFromLocale(localeLanguage, localeCountry);
        }
        SDL_free(locales);
    }
    return language;
}

static bool hasMountConfigFile() {
    return std::filesystem::exists("config/mounts.json") ||
           std::filesystem::exists("mounts.json");
}

static void discoverGameMounts(core::package::GameMountRegistry& registry) {
    if (std::filesystem::exists("config/mounts.json")) {
        registry.loadConfig("config/mounts.json");
    } else if (std::filesystem::exists("mounts.json")) {
        registry.loadConfig();
    }
    registry.discoverAll();
}

static void configureRuntimeMounts(core::package::GameMountRegistry& registry, uint64_t languageHash) {
    engineModules.registerMounts(registry, languageHash);
    for (const auto& id : activeMode.mounts) {
        registry.setMountRequired(id, true);
        if (!activeModeAssetsDir.empty()) registry.setOverridePath(id, activeModeAssetsDir);
    }
    discoverGameMounts(registry);
    if (!activeModeAssetsDir.empty()) {
        // mounts.json may have replaced settings; the active mode's base assets win.
        for (const auto& id : activeMode.mounts) {
            registry.setOverridePath(id, activeModeAssetsDir);
            registry.setMountRequired(id, true);
        }
        registry.discoverAll();
    }
    for (const auto& id : activeMode.optionalMounts) {
        if (std::ranges::find(activeMode.mounts, id) == activeMode.mounts.end())
            registry.setMountRequired(id, false);
    }
    std::vector<std::string> unavailableRequired;
    for (const auto& id : registry.applyConfig()) {
        if (registry.isMountRequired(id)) unavailableRequired.push_back(id);
        else std::cerr << "[startup] Configured game mount is unavailable: " << id << '\n';
    }
    if (!unavailableRequired.empty()) {
        std::string ids;
        for (const auto& id : unavailableRequired) {
            if (!ids.empty()) ids += ", ";
            ids += id;
        }
        throw std::runtime_error("Required game mount(s) unavailable for game mode '" +
                                 activeMode.id + "': " + ids);
    }
    if (!hasMountConfigFile()) {
        for (const auto& id : activeMode.mounts) {
            if (registry.isInstalled(id) && !registry.enableMount(id)) {
                if (registry.isMountRequired(id))
                    throw std::runtime_error("Could not mount required game mount '" + id +
                                             "' for game mode '" + activeMode.id + "'");
                std::cerr << "[startup] Could not mount configured game mount '" << id << "'\n";
            }
        }
    }
}

static void listGameModes() {
    namespace fs = std::filesystem;
    const char* rawBase = SDL_GetBasePath();
    const fs::path basePath = rawBase ? fs::path(rawBase) : fs::path{};
    const auto extraModeRoots =
            engineModules.dynamicModuleHost().initializedModuleDirectories();
    const auto modes = core::discoverGameModes(fs::current_path(), basePath, extraModeRoots);
    if (modes.empty()) {
        std::cout << "No game mode manifests found.\n";
        return;
    }
    for (const auto& mode : modes) {
        std::cout << mode.id << '\t' << mode.runtime << '/' << mode.profile;
        if (!mode.mounts.empty()) {
            std::cout << "\tmounts=";
            for (size_t i = 0; i < mode.mounts.size(); ++i) {
                if (i) std::cout << ',';
                std::cout << mode.mounts[i];
            }
        }
        std::cout << '\n';
    }
}

static void listGameMounts() {
    using namespace core::package;

    MountManager manager;
    GameMountRegistry registry(manager);
    engineModules.registerMounts(registry, 0);

    discoverGameMounts(registry);
    bool found = false;
    for (const auto& mount : registry.listMounts()) {
        if (!mount.installed) continue;
        const auto path = mount.installDir.u8string();
        std::cout << mount.id << '\t' << reinterpret_cast<const char*>(path.c_str()) << '\n';
        found = true;
    }
    if (!found) std::cout << "No installed game mounts found.\n";
}

static std::string modulePathText(const std::filesystem::path& path) {
    const auto utf8 = path.u8string();
    return std::string(reinterpret_cast<const char*>(utf8.c_str()), utf8.size());
}

static std::filesystem::path moduleArgumentPath(std::string_view value) {
    return std::filesystem::path(std::u8string(value.begin(), value.end()));
}

// Parses only --module-dir (and --module-dir=<dir>) from the raw command line
// before LaunchArguments parsing so modules can contribute their own CLI
// arguments. Other options are left untouched for Engine::parseArgs().
static std::vector<std::filesystem::path> parseExplicitModuleDirectories(int argc, char* argv[]) {
    namespace fs = std::filesystem;
    constexpr std::string_view option = "--module-dir";
    std::vector<fs::path> directories;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument = argv[i] ? std::string_view(argv[i]) : std::string_view();
        std::string_view value;
        bool matched = false;
        if (argument == option) {
            if (i + 1 >= argc) throw std::runtime_error("--module-dir requires a directory path");
            const char* next = argv[++i];
            if (!next || next[0] == '\0' || next[0] == '-')
                throw std::runtime_error("--module-dir requires a directory path");
            value = next;
            matched = true;
        } else if (argument.starts_with("--module-dir=")) {
            value = argument.substr(option.size() + 1);
            if (value.empty() || value.front() == '-')
                throw std::runtime_error("--module-dir requires a directory path");
            matched = true;
        }
        if (!matched) continue;
        auto directory = moduleArgumentPath(value);
        std::error_code error;
        if (!fs::is_directory(directory, error) || error)
            throw std::runtime_error("--module-dir is not a directory: " + modulePathText(directory));
        directories.push_back(std::move(directory));
    }
    return directories;
}

static bool hasRawArgument(int argc, char* argv[], std::string_view option) {
    // Match LaunchArguments::parse()'s option normalization: any number of leading
    // dashes, but only the exact option token (no inline '=value' form for flags).
    for (int i = 1; i < argc; ++i) {
        if (!argv[i]) continue;
        const std::string_view token(argv[i]);
        std::size_t pos = 0;
        while (pos < token.size() && token[pos] == '-') ++pos;
        if (pos == 0) continue;
        if (token.substr(pos) == option) return true;
    }
    return false;
}

static void listDynamicModules() {
    core::ModuleHost host;
    auto directories = core::ModuleHost::standardSearchDirectories(g_executableBasePath);
    for (auto& directory : g_explicitModuleDirectories)
        directories.push_back(directory);
    host.setSearchDirectories(std::move(directories));
    const auto errors = host.discover();
    const auto& registry = host.registry();
    if (registry.empty()) {
        std::cout << "No dynamic module manifests found.\n";
    } else {
        const auto platform = core::ModuleHost::currentPlatformId();
        for (const auto& id : registry.ids()) {
            const auto* manifest = registry.find(id);
            if (!manifest) continue;
            std::cout << manifest->id << '\t' << manifest->version.toString()
                      << "\tapi=" << manifest->apiVersion;
            if (!manifest->platforms.empty()) {
                std::cout << "\tplatforms=";
                for (size_t i = 0; i < manifest->platforms.size(); ++i) {
                    if (i) std::cout << ',';
                    std::cout << manifest->platforms[i];
                }
            }
            if (!manifest->supportsPlatform(platform))
                std::cout << "\t[unsupported on " << platform << ']';
            std::cout << '\t' << modulePathText(manifest->sourcePath) << '\n';
        }
    }
    for (const auto& error : errors)
        std::cerr << "[startup] Dynamic module discovery failed: " << error.toString() << '\n';
}

SDL_AppResult SDL_AppInit(void **appstate, int argc, char *argv[]) {
    // Читаемая кириллица в консоли — это вопрос кодовой страницы консоли,
    // а не C-локали. Переключаем консоль на UTF-8 нативным Win32 API и НЕ
    // трогаем setlocale: числовая локаль остаётся "C" (точка как разделитель),
    // иначе ru-LC_NUMERIC ломает digest_value round-trip (0.2 -> "0,2" -> 0 ->
    // деление на ноль -> inf/nan в выплатах контрактов).
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    engine = std::make_unique<core::Engine>();

    const char* executableDir = SDL_GetBasePath();
    if (!executableDir || executableDir[0] == '\0') {
        SDL_Log("Couldn't find executable directory: %s", SDL_GetError());
        engine.reset();
        return SDL_APP_FAILURE;
    }
    const std::string basePath = executableDir;
    g_executableBasePath = std::filesystem::path(basePath);

#ifdef PETROL_ENABLE_CSHARP
    engineModules.registerMountProvider([](core::package::GameMountRegistry& registry, uint64_t) {
        registerCSharpGameMounts(registry,
            engineModules.dynamicModuleHost().initializedModuleDirectories());
    });
#endif
#ifdef PETROL_ENABLE_RMLUI
    core::setScriptUiBridge(&rmlScriptBridge);
#endif
    const auto registerModeArgs = [](core::LaunchArguments& args) {
        args.registerArg("", "mode", "<file|id>",
                         "Load a game mode manifest (mode.json path or discovered mode id)", {});
        args.registerFlag("", "list-modes", "List discovered game modes",
                          listGameModes, core::LaunchArguments::ExitAfter);
        args.registerFlag("", "list-mounts", "List installed game mounts and their directories",
                          listGameMounts, core::LaunchArguments::ExitAfter);
        args.registerArg("", "module-dir", "<dir>",
                         "Load dynamic native modules from an explicit directory (repeatable)",
                         {});
        args.registerFlag("", "list-modules", "List discovered dynamic module manifests",
                          listDynamicModules, core::LaunchArguments::ExitAfter);
        engineModules.registerLaunchArguments(args);
#ifdef PETROL_ENABLE_CSHARP
        registerCSharpLaunchArguments(args);
#endif
#ifdef PETROL_ENABLE_RMLUI
        args.registerArg("", "rml", "<file.rml>", "Render an RmlUi document overlay", {});
#endif
    };

    // Dynamic C++ modules initialize in manifest dependency order BEFORE
    // command-line parsing, so module-registered launch arguments are available
    // to parseArgs()/--help/--list-mounts and game-discovery providers are active
    // before startup hooks and mode/runtime resolution. Module initialize() must
    // not assume parsed launch arguments. SDL_AppQuit shuts them down in reverse
    // order after Engine::shutdown() completed IGameRuntime::shutdown().
    try {
        g_explicitModuleDirectories = parseExplicitModuleDirectories(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "[startup] " << error.what() << '\n';
        engine.reset();
        return SDL_APP_FAILURE;
    }

    // --list-modules is a discovery-only inspection command: it must not load or
    // initialize the DLLs it lists.
    if (hasRawArgument(argc, argv, "list-modules")) {
        listDynamicModules();
        engine.reset();
        return SDL_APP_SUCCESS;
    }

    engineModules.configureDynamicModules(g_executableBasePath, g_explicitModuleDirectories);
    for (const auto& moduleError : engineModules.loadDynamicModules())
        std::cerr << "[startup] Dynamic module load/init failed: "
                  << moduleError.toString() << '\n';

    const auto shutdownDynamicModulesBestEffort = []() {
        for (const auto& moduleError : engineModules.shutdownDynamicModules())
            std::cerr << "[startup] Dynamic module shutdown failed: "
                      << moduleError.toString() << '\n';
    };

    try {
        if (engine->parseArgs(argc, argv, registerModeArgs) == core::ParseResult::Exit) {
            shutdownDynamicModulesBestEffort();
            engine.reset();
            return SDL_APP_SUCCESS;
        }
    } catch (const std::exception& error) {
        std::cerr << "Command line error: " << error.what() << '\n';
        shutdownDynamicModulesBestEffort();
        engine.reset();
        return SDL_APP_FAILURE;
    }

    engineModules.runStartupHooks();

    std::filesystem::path assetsDir;
    core::PackageSourceFactory makePackageSource;
    core::GameRuntimeFactory makeRuntime;
    bool hideCursor = false;
    try {
        const auto& args = engine->launchArguments();
        const auto workingDir = std::filesystem::current_path();
        const std::filesystem::path executableBasePath(basePath);

#ifdef PETROL_ENABLE_RMLUI
        {
            rmlDocumentPath = args.getValue("rml");
            if (rmlDocumentPath.empty() &&
                std::ranges::find(args.raw(), "--rml") != args.raw().end())
                throw std::runtime_error("--rml requires a document path");
        }
#endif
        std::string csharpStandalone;
        std::string csharpOverlay;
        bool enableDebugOverlay = false;
#ifdef PETROL_ENABLE_CSHARP
        enableDebugOverlay = args.hasFlag("debug-overlay");
        csharpStandalone = args.getValue("csharp");
        csharpOverlay = args.getValue("csharp-overlay");
        for (const auto& option : {"csharp", "csharp-overlay"}) {
            const auto value = args.getValue(option);
            const auto flag = std::string("--") + option;
            if (value.empty() && std::ranges::find(args.raw(), flag) != args.raw().end())
                throw std::runtime_error(flag + " requires an assembly path");
            if (!value.empty() && !std::filesystem::is_regular_file(csharpPath(value)) &&
                !std::filesystem::is_regular_file(
                    csharp::resolveManagedAssemblyPath(executableBasePath, csharpPath(value).filename().string())))
                throw std::runtime_error(std::string("Cannot open --") + option + " assembly: " + value);
        }
#endif

        const auto modeSelector = args.getValue("mode");
        if (modeSelector.empty() &&
            std::ranges::find(args.raw(), "--mode") != args.raw().end())
            throw std::runtime_error("--mode requires a manifest path or mode id");

        bool legacyCSharpMode = false;
#ifdef PETROL_ENABLE_CSHARP
        legacyCSharpMode = !csharpStandalone.empty();
#endif
        if (legacyCSharpMode) {
#ifdef PETROL_ENABLE_CSHARP
            activeMode = {};
            activeMode.id = "csharp";
            activeMode.runtime = "csharp";
            activeMode.profile = "csharp";
            activeMode.assembly = csharpStandalone;
            const auto assets = args.getValue("assets");
            activeMode.assetsDir = assets.empty()
                ? std::filesystem::absolute(csharpPath(csharpStandalone)).parent_path()
                : csharpPath(assets);
#endif
        } else {
            auto selected = core::resolveGameMode(
                    modeSelector, workingDir, executableBasePath,
                    engineModules.dynamicModuleHost().initializedModuleDirectories());
            if (!selected)
                throw std::runtime_error(
                    "No game mode manifest found. Add mode.json next to the executable / in the "
                    "working directory, or pass --mode <file|id>.");
            activeMode = std::move(*selected);
        }

        engineModules.notifyModeSelected(activeMode);

        if (activeMode.runtime == "csharp") {
#ifdef PETROL_ENABLE_CSHARP
            if (activeMode.assembly.empty())
                throw std::runtime_error("C# game mode '" + activeMode.id +
                                         "' requires an 'assembly' field or --csharp");
            if (!std::filesystem::is_regular_file(csharpPath(activeMode.assembly)))
                throw std::runtime_error("Cannot open C# game mode assembly: " + activeMode.assembly);
            const auto cliAssets = args.getValue("assets");
            if (!cliAssets.empty()) assetsDir = csharpPath(cliAssets);
            else if (!activeMode.assetsDir.empty()) assetsDir = activeMode.assetsDir;
            else assetsDir = std::filesystem::absolute(csharpPath(activeMode.assembly)).parent_path();
            makePackageSource = standalonePackageSource;
            makeRuntime = [assembly = activeMode.assembly](
                              core::manager::PackageManager&, const std::string& basePath,
                              core::GameRuntimeHost host) {
                return std::make_unique<csharp::CSharpRuntime>(std::move(host), basePath, assembly);
            };
#else
            throw std::runtime_error("Game mode '" + activeMode.id +
                                     "' requires the C# runtime (PETROL_ENABLE_CSHARP=OFF)");
#endif
        } else if (auto resolution = engineModules.resolveRuntime(
                       core::RuntimeModuleContext{activeMode, args, basePath})) {
            assetsDir = std::move(resolution->assetsDir);
            activeModeAssetsDir = std::move(resolution->mountAssetsDir);
            makePackageSource = resolution->makePackageSource;
            hideCursor = resolution->hideCursor;
            makeRuntime = std::move(resolution->makeRuntime);
        } else if (!activeMode.runtime.empty()) {
            throw std::runtime_error("Unknown runtime '" + activeMode.runtime +
                                     "' in game mode '" + activeMode.id + "'");
        }

#ifdef PETROL_ENABLE_CSHARP
        if (enableDebugOverlay) {
            if (!makeRuntime) throw std::runtime_error("--debug-overlay requires an active game runtime");
            const auto debugOverlayPath = csharp::resolveManagedAssemblyPath(
                executableBasePath, "Petrol.DebugOverlay.dll");
            if (!std::filesystem::is_regular_file(debugOverlayPath))
                throw std::runtime_error("Built-in debug overlay not found: " + debugOverlayPath.string());
            engine->addOverlay(std::make_unique<csharp::CSharpOverlay>(debugOverlayPath, basePath));
        }
        if (!csharpOverlay.empty()) {
            if (!makeRuntime) throw std::runtime_error("--csharp-overlay requires an active game runtime");
            auto overlayAssembly = csharpPath(csharpOverlay);
            if (!std::filesystem::is_regular_file(overlayAssembly)) {
                const auto resolved = csharp::resolveManagedAssemblyPath(
                    executableBasePath, overlayAssembly.filename().string());
                if (std::filesystem::is_regular_file(resolved)) overlayAssembly = resolved;
            }
            engine->addOverlay(std::make_unique<csharp::CSharpOverlay>(overlayAssembly, basePath));
        }
#endif
    } catch (const std::exception& error) {
        std::cerr << "[startup] " << error.what() << '\n';
        shutdownDynamicModulesBestEffort();
        return SDL_APP_FAILURE;
    }

    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        SDL_Log("Couldn't initialize SDL: %s", SDL_GetError());
        shutdownDynamicModulesBestEffort();
        return SDL_APP_FAILURE;
    }

    // Prefer a language reported by an active platform provider, then fall back
    // to the OS preferred locale; Engine::init() falls back to "english".
    std::string platformLanguage = engineModules.platformLanguage();
    if (platformLanguage.empty()) platformLanguage = detectSystemLanguage();

    window = SDL_CreateWindow("PetrolEngine", 1920, 1080, 0);

    if (!window) {
        SDL_Log("Couldn't create window: %s", SDL_GetError());
        shutdownDynamicModulesBestEffort();
        return SDL_APP_FAILURE;
    }

#ifdef PETROL_ENABLE_RMLUI
    gameHidesCursor = hideCursor;
#endif
    if (hideCursor) SDL_HideCursor();
    SDL_StartTextInput(window);

    gfx = std::make_unique<render::DiligentRenderer>(window);

    render::font::FontManager::instance()->setRenderer(gfx.get());

    std::vector<std::filesystem::path> moduleShaderDirs;
    for (const auto& moduleDir : engineModules.dynamicModuleHost().initializedModuleDirectories()) {
        moduleShaderDirs.push_back(moduleDir / "shaders");
    }

    try {
        if (!engine->init(argc, argv, basePath, gfx.get(), makePackageSource, makeRuntime, assetsDir,
                          platformLanguage, configureRuntimeMounts, moduleShaderDirs)) {
            return SDL_APP_FAILURE;
        }
    } catch (const std::exception& error) {
        std::cerr << "[startup] " << error.what() << '\n';
        return SDL_APP_FAILURE;
    }

    if (!engine->windowName().empty()) {
        SDL_SetWindowTitle(window, engine->windowName().c_str());
    }

#ifdef PETROL_ENABLE_RMLUI
    {
        if (!gfx->shaderManager()) {
            const auto base = std::filesystem::path(basePath);
            gfx->initShaderSystem(resolveShadersDirectory(base), base / "cache" / "shaders",
                                  moduleShaderDirs);
        }
        core::package::IPackageSource* packageSource = nullptr;
        if (auto* packages = core::manager::PackageManager::instance())
            packageSource = &packages->packageSource();
        const auto& sc = gfx->swapChainDesc();
        rmlHost = std::make_unique<rmlui::RmlUiHost>();
        if (!rmlHost->init(gfx.get(), static_cast<int>(sc.Width), static_cast<int>(sc.Height),
                           packageSource)) {
            std::cerr << "[rmlui] Failed to initialize RmlUi host\n";
            rmlHost.reset();
            if (!rmlDocumentPath.empty()) return SDL_APP_FAILURE;
        } else {
            loadSystemFallbackFont(*rmlHost);
            if (!rmlDocumentPath.empty() && !rmlHost->loadDocument(rmlDocumentPath)) {
                std::cerr << "[rmlui] Failed to load RmlUi document: " << rmlDocumentPath << '\n';
                rmlHost->shutdown();
                rmlHost.reset();
                return SDL_APP_FAILURE;
            }
        }
    }
#endif

    lastTick = SDL_GetTicksNS();

    // Started after init so the (legitimately long) boot-time asset load is not reported as a
    // hang.
    //
    // 15s, not 5s: loading a heist blocks the main thread for several seconds at a stretch while
    // assets stream in, and at 5s that produced a dozen reports per load — noise that buries the
    // real thing. A genuine freeze never ends, so a higher bar costs nothing but one extra wait.
    core::diag::HangWatchdog::instance().start(15000);

    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void *appstate, SDL_Event *event) {
#ifdef PETROL_ENABLE_RMLUI
    const bool rmlConsumed = rmlHost && rmlHost->handleSdlEvent(*event);
    if (engine && !rmlConsumed) engine->handleEvent(event);
#else
    if (engine) engine->handleEvent(event);
#endif

    switch (event->type) {
        case SDL_EVENT_QUIT:
            if (engine) engine->requestQuit();
            return SDL_APP_SUCCESS;

        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            if (engine) engine->onWindowFocusChanged(true);
            break;

        case SDL_EVENT_WINDOW_FOCUS_LOST:
            if (engine) engine->onWindowFocusChanged(false);
            break;

        default:
            break;
    }

    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void *appstate) {
    core::diag::FrameProfiler::instance().beginFrame();
    core::diag::HangWatchdog::instance().tick();

    const uint64_t nowTime = SDL_GetTicksNS();
    const float dt = static_cast<float>(nowTime - lastTick) / 1e9f;
    lastTick = nowTime;

    {
        PETROL_PROFILE_SCOPE("Engine::update");
        engine->update(dt);
    }

    {
        const double nowSeconds = static_cast<double>(nowTime) / 1e9;
        for (const auto& moduleError : engineModules.pumpDynamicModules(nowSeconds))
            std::cerr << "[runtime] Dynamic module pump failed: "
                      << moduleError.toString() << '\n';
    }

    if (engine->isQuitRequested()) {
        core::diag::FrameProfiler::instance().endFrame();
        return SDL_APP_SUCCESS;
    }

    // Capture the mouse (SDL relative mode) while the fps camera consumes look input, so the cursor
    // is locked to the window during play; release it in menus or while an interactive UI panel is
    // open so the cursor can reach RmlUi elements.
    {
#ifdef PETROL_ENABLE_RMLUI
        updateRmlCursor();
#endif
        static bool s_captured = false;
#ifdef PETROL_ENABLE_RMLUI
        const bool want = !rmlUsesPointer() && input::InputSystem::instance()->wantMouseCapture();
#else
        const bool want = input::InputSystem::instance()->wantMouseCapture();
#endif
        if (want != s_captured) {
            SDL_SetWindowRelativeMouseMode(window, want);
            s_captured = want;
        }
    }

    gfx->clear(core::Color(0.f, 0.f, 0.f, 1.f));

    {
        const auto &sc = gfx->swapChainDesc();
        const float aspect = static_cast<float>(sc.Width) / static_cast<float>(sc.Height);
        static int mainFrame = 0;
        const auto *world = core::Scene::instance();
        if (++mainFrame % 60 == 0)
            std::printf("[MainLoop] frame=%d world=%p aspect=%.3f\n", mainFrame, (const void*)world, aspect);
        if (world) {
            PETROL_PROFILE_SCOPE("World::render");
            world->render(aspect);
        }
    }

    engineModules.drawRuntimeOverlays(*gfx);

#ifdef PETROL_ENABLE_RMLUI
    if (rmlHost) {
        {
            PETROL_PROFILE_SCOPE("RmlUi::update");
            rmlHost->update();
        }
        {
            PETROL_PROFILE_SCOPE("RmlUi::render");
            rmlHost->render();
        }
    }
#endif

    {
        PETROL_PROFILE_SCOPE("Present");
        gfx->present();
    }

    core::diag::FrameProfiler::instance().endFrame();
    return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void *appstate, SDL_AppResult result) {
#ifdef PETROL_ENABLE_RMLUI
    if (rmlHost) {
        rmlHost->shutdown();
        rmlHost.reset();
    }
    core::setScriptUiBridge(nullptr);
#endif
    if (engine) {
        engine->shutdown();
        engine.reset();
    }
    for (const auto& moduleError : engineModules.shutdownDynamicModules())
        std::cerr << "[startup] Dynamic module shutdown failed: "
                  << moduleError.toString() << '\n';
    gfx.reset();
    if (window) {
        SDL_DestroyWindow(window);
        window = nullptr;
    }

    render::font::FontManager::instance()->clear();
}

#if defined(_WIN32)
#define PETROL_APP_EXPORT __declspec(dllexport)
#else
#define PETROL_APP_EXPORT __attribute__((visibility("default")))
#endif

extern "C" PETROL_APP_EXPORT int petrol_run_app(int argc, char** argv) {
    SDL_SetMainReady();
    return SDL_EnterAppMainCallbacks(argc, argv, SDL_AppInit, SDL_AppIterate,
                                     SDL_AppEvent, SDL_AppQuit);
}
