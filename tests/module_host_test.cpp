#include "test_main.hpp"

#include "core/LaunchArguments.hpp"
#include "core/Manager/PackageManager.hpp"
#include "core/Package/GameDiscovery.hpp"
#include "core/Package/GameMountRegistry.hpp"
#include "core/Package/MountManager.hpp"
#include "engine/EngineModule.hpp"
#include "engine/GameMode.hpp"
#include "engine/ModuleCpp.hpp"
#include "engine/ModuleHost.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#ifndef PETROL_TEST_MODULE_ALPHA_LIB
#error "PETROL_TEST_MODULE_ALPHA_LIB must be provided by tests/CMakeLists.txt"
#endif
#ifndef PETROL_TEST_MODULE_BETA_LIB
#error "PETROL_TEST_MODULE_BETA_LIB must be provided by tests/CMakeLists.txt"
#endif
#ifndef PETROL_TEST_MODULE_WRONG_BUILD_ID_LIB
#error "PETROL_TEST_MODULE_WRONG_BUILD_ID_LIB must be provided by tests/CMakeLists.txt"
#endif
#ifndef PETROL_TEST_MODULE_WRONG_ID_LIB
#error "PETROL_TEST_MODULE_WRONG_ID_LIB must be provided by tests/CMakeLists.txt"
#endif
#ifndef PETROL_TEST_MODULE_INIT_FAIL_LIB
#error "PETROL_TEST_MODULE_INIT_FAIL_LIB must be provided by tests/CMakeLists.txt"
#endif
#ifndef PETROL_TEST_MODULE_PUMP_ALPHA_LIB
#error "PETROL_TEST_MODULE_PUMP_ALPHA_LIB must be provided by tests/CMakeLists.txt"
#endif
#ifndef PETROL_TEST_MODULE_PUMP_BETA_LIB
#error "PETROL_TEST_MODULE_PUMP_BETA_LIB must be provided by tests/CMakeLists.txt"
#endif
#ifndef PETROL_TEST_MODULE_ENGINE_HOOK_LIB
#error "PETROL_TEST_MODULE_ENGINE_HOOK_LIB must be provided by tests/CMakeLists.txt"
#endif
#ifndef PETROL_TEST_MODULE_ENGINE_HOOK_FAIL_LIB
#error "PETROL_TEST_MODULE_ENGINE_HOOK_FAIL_LIB must be provided by tests/CMakeLists.txt"
#endif
#ifndef PETROL_TEST_MODULE_MODE_HOOK_LIB
#error "PETROL_TEST_MODULE_MODE_HOOK_LIB must be provided by tests/CMakeLists.txt"
#endif
#ifndef PETROL_TEST_MODULE_MODE_HOOK_FAIL_LIB
#error "PETROL_TEST_MODULE_MODE_HOOK_FAIL_LIB must be provided by tests/CMakeLists.txt"
#endif

namespace {

void setTestLogEnvironment(const std::filesystem::path& path) {
#ifdef _WIN32
    _putenv_s("PETROL_TEST_MODULE_LOG", path.string().c_str());
#else
    setenv("PETROL_TEST_MODULE_LOG", path.string().c_str(), 1);
#endif
}

struct HostTestFixture {
    std::filesystem::path root;
    std::filesystem::path modules;
    std::filesystem::path logFile;

    HostTestFixture() {
        static std::atomic<unsigned> counter{0};
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        root = std::filesystem::temp_directory_path() /
               ("petrol_module_host_test_" + std::to_string(stamp) + "_" +
                std::to_string(counter.fetch_add(1)));
        modules = root / "modules";
        std::filesystem::create_directories(modules);
        logFile = root / "events.log";
        setTestLogEnvironment(logFile);
    }

    ~HostTestFixture() {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }

    void installManifest(const std::filesystem::path& relativeFixture,
                         const std::filesystem::path& destinationName = {}) const {
        const auto source = std::filesystem::path(PETROL_SOURCE_DIR) / "tests" / "fixtures" /
                            "modules" / relativeFixture;
        const auto destination =
                modules / (destinationName.empty() ? source.filename() : destinationName);
        std::filesystem::create_directories(destination.parent_path());
        std::filesystem::copy_file(source, destination,
                                   std::filesystem::copy_options::overwrite_existing);
    }

    void installLibrary(const std::string& sourcePath,
                        const std::filesystem::path& destinationName = {}) const {
        const std::filesystem::path source(sourcePath);
        const auto destination =
                modules / (destinationName.empty() ? source.filename() : destinationName);
        std::filesystem::create_directories(destination.parent_path());
        std::filesystem::copy_file(source, destination,
                                   std::filesystem::copy_options::overwrite_existing);
    }

    [[nodiscard]] std::vector<std::string> events() const {
        std::vector<std::string> result;
        std::ifstream input(logFile, std::ios::binary);
        std::string line;
        while (std::getline(input, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty()) result.push_back(line);
        }
        return result;
    }
};

core::ModuleHostOptions testOptions() {
    core::ModuleHostOptions options;
    options.apiVersion = core::kModuleApiVersion;
    return options;
}

bool hasErrorContaining(const std::vector<core::ModuleError>& errors, std::string_view needle) {
    for (const auto& error : errors) {
        if (error.message.find(needle) != std::string::npos) return true;
        if (error.moduleId.find(needle) != std::string::npos) return true;
        if (error.path.string().find(needle) != std::string::npos) return true;
    }
    return false;
}

bool hasErrorForModule(const std::vector<core::ModuleError>& errors, std::string_view id) {
    for (const auto& error : errors)
        if (error.moduleId == id) return true;
    return false;
}

void expectEvents(const HostTestFixture& fixture, const std::vector<std::string>& expected) {
    const auto actual = fixture.events();
    CHECK_EQ(actual.size(), expected.size());
    for (size_t i = 0; i < actual.size() && i < expected.size(); ++i) {
        CHECK_EQ(actual[i], expected[i]);
    }
}

} // namespace

TEST_CASE(module_host_missing_or_empty_directory_is_noop) {
    HostTestFixture fixture;

    core::ModuleHost missing{testOptions()};
    missing.addSearchDirectory(fixture.root / "does_not_exist");
    CHECK(missing.discover().empty());
    std::vector<core::ModuleError> errors;
    CHECK(missing.loadAll(&errors));
    CHECK(errors.empty());
    CHECK_EQ(missing.initializedCount(), size_t(0));
    CHECK(missing.initializedModuleIds().empty());
    CHECK(missing.initializedModuleDirectories().empty());
    CHECK(missing.shutdownAll().empty());

    core::ModuleHost empty{testOptions()};
    empty.addSearchDirectory(fixture.modules);
    CHECK(empty.discover().empty());
    CHECK(empty.loadAll(&errors));
    CHECK(errors.empty());
    CHECK_EQ(empty.initializedCount(), size_t(0));
    CHECK(empty.initializedModuleDirectories().empty());
}

TEST_CASE(module_host_discovers_and_loads_in_dependency_order) {
    HostTestFixture fixture;
    fixture.installManifest("basic/alpha.module.json");
    fixture.installManifest("basic/beta.module.json");
    fixture.installLibrary(PETROL_TEST_MODULE_ALPHA_LIB);
    fixture.installLibrary(PETROL_TEST_MODULE_BETA_LIB);

    core::ModuleHost host{testOptions()};
    host.addSearchDirectory(fixture.modules);
    CHECK(host.discover().empty());
    CHECK_EQ(host.registry().size(), size_t(2));
    CHECK(host.registry().contains("alpha"));
    CHECK(host.registry().contains("beta"));
    CHECK_EQ(host.discoveredLibraries().size(), size_t(2));

    std::vector<core::ModuleError> errors;
    CHECK(host.loadAll(&errors));
    CHECK(errors.empty());
    const auto ids = host.initializedModuleIds();
    CHECK_EQ(ids.size(), size_t(2));
    if (ids.size() == 2) {
        CHECK_EQ(ids[0], std::string("alpha"));
        CHECK_EQ(ids[1], std::string("beta"));
    }
    CHECK(host.isInitialized("alpha"));
    CHECK(host.isInitialized("beta"));
    CHECK(!host.isInitialized("missing"));
    const auto directories = host.initializedModuleDirectories();
    CHECK_EQ(directories.size(), size_t(1));
    if (directories.size() == 1) {
        CHECK_EQ(std::filesystem::weakly_canonical(directories[0]),
                 std::filesystem::weakly_canonical(fixture.modules));
    }
    expectEvents(fixture, {"init:alpha", "init:beta"});

    CHECK(host.shutdownAll().empty());
    CHECK(host.initializedModuleDirectories().empty());
    expectEvents(fixture, {"init:alpha", "init:beta", "prepare:beta", "shutdown:beta",
                           "prepare:alpha", "shutdown:alpha"});
}

TEST_CASE(module_host_initialized_directories_only_include_loaded_modules) {
    HostTestFixture fixture;
    fixture.installManifest("basic/alpha.module.json", "good/alpha.module.json");
    fixture.installManifest("abi/init_fail.module.json", "bad/init_fail.module.json");
    fixture.installLibrary(PETROL_TEST_MODULE_ALPHA_LIB,
                           std::filesystem::path("good") /
                                   std::filesystem::path(PETROL_TEST_MODULE_ALPHA_LIB).filename());
    fixture.installLibrary(PETROL_TEST_MODULE_INIT_FAIL_LIB,
                           std::filesystem::path("bad") /
                                   std::filesystem::path(PETROL_TEST_MODULE_INIT_FAIL_LIB).filename());

    core::ModuleHost host{testOptions()};
    host.addSearchDirectory(fixture.modules / "good");
    host.addSearchDirectory(fixture.modules / "bad");
    const auto errors = host.loadBestEffort();
    CHECK(hasErrorForModule(errors, "init_fail"));
    CHECK(host.isInitialized("alpha"));
    const auto directories = host.initializedModuleDirectories();
    CHECK_EQ(directories.size(), size_t(1));
    if (directories.size() == 1) {
        CHECK_EQ(std::filesystem::weakly_canonical(directories[0]),
                 std::filesystem::weakly_canonical(fixture.modules / "good"));
    }
    CHECK(host.shutdownAll().empty());
    CHECK(host.initializedModuleDirectories().empty());
}

TEST_CASE(module_host_recognizes_petrol_manifest_and_single_library_fallback) {
    HostTestFixture fixture;
    fixture.installManifest("basic/alpha.module.json", "petrol.module.json");
    const std::string extension =
#ifdef _WIN32
            ".dll";
#elif defined(__APPLE__)
            ".dylib";
#else
            ".so";
#endif
    fixture.installLibrary(PETROL_TEST_MODULE_ALPHA_LIB,
                           std::string("renamed_plugin") + extension);

    core::ModuleHost host{testOptions()};
    host.addSearchDirectory(fixture.modules);
    CHECK(host.discover().empty());
    CHECK(host.registry().contains("alpha"));

    std::vector<core::ModuleError> errors;
    CHECK(host.loadAll(&errors));
    CHECK(errors.empty());
    CHECK(host.isInitialized("alpha"));

    std::string unloadError;
    CHECK(host.unloadModule("alpha", &unloadError));
    CHECK(unloadError.empty());
    expectEvents(fixture, {"init:alpha", "prepare:alpha", "shutdown:alpha"});
}

TEST_CASE(module_host_loads_managed_content_module_without_entry) {
    HostTestFixture fixture;
    const auto contentDir = fixture.modules / "content";
    std::filesystem::create_directories(contentDir);
    {
        std::ofstream manifest(contentDir / "content.module.json", std::ios::binary);
        manifest << R"({
  "manifestVersion": 1,
  "id": "content_only",
  "name": "Content Only Module",
  "version": "1.0.0",
  "apiVersion": 1,
  "optionalDepends": [{"id": "steam"}]
})";
    }

    core::ModuleHost host{testOptions()};
    host.addSearchDirectory(fixture.modules);
    CHECK(host.discover().empty());
    CHECK(host.registry().contains("content_only"));
    if (const auto* manifest = host.registry().find("content_only")) {
        CHECK(manifest->entry.empty());
    } else {
        CHECK(false);
    }
    CHECK(host.discoveredLibraries().empty());

    std::vector<core::ModuleError> errors;
    CHECK(host.loadAll(&errors));
    CHECK(errors.empty());
    CHECK_EQ(host.initializedCount(), size_t(1));
    CHECK(host.isInitialized("content_only"));
    const auto ids = host.initializedModuleIds();
    CHECK_EQ(ids.size(), size_t(1));
    if (ids.size() == 1) CHECK_EQ(ids[0], std::string("content_only"));
    const auto directories = host.initializedModuleDirectories();
    CHECK_EQ(directories.size(), size_t(1));
    if (directories.size() == 1) {
        CHECK_EQ(std::filesystem::weakly_canonical(directories[0]),
                 std::filesystem::weakly_canonical(contentDir));
    }
    CHECK(host.pump(1.0).empty());
    expectEvents(fixture, {});

    std::string unloadError;
    CHECK(host.unloadModule("content_only", &unloadError));
    CHECK(unloadError.empty());
    CHECK_EQ(host.initializedCount(), size_t(0));
    CHECK(host.initializedModuleDirectories().empty());
    CHECK(host.shutdownAll().empty());
}

TEST_CASE(module_host_managed_module_exposes_modes_directory) {
    HostTestFixture fixture;
    const auto moduleDir = fixture.modules / "content";
    const auto modesDir = moduleDir / "modes";
    std::filesystem::create_directories(modesDir);
    {
        std::ofstream manifest(moduleDir / "content.module.json", std::ios::binary);
        manifest << R"({
  "manifestVersion": 1,
  "id": "content_modes",
  "name": "Content With Modes",
  "version": "1.0.0",
  "apiVersion": 1
})";
    }
    {
        std::ofstream modeFile(modesDir / "content_viewer.json", std::ios::binary);
        modeFile << R"({
  "id": "content_viewer",
  "runtime": "csharp",
  "profile": "content",
  "mounts": [],
  "assembly": "Viewer.dll",
  "assets": "."
})";
    }

    core::ModuleHost host{testOptions()};
    host.addSearchDirectory(fixture.modules);
    std::vector<core::ModuleError> errors;
    CHECK(host.loadAll(&errors));
    CHECK(errors.empty());
    CHECK(host.isInitialized("content_modes"));

    const auto cwd = fixture.root / "cwd";
    std::filesystem::create_directories(cwd);
    const auto modes = core::discoverGameModes(cwd, {}, host.initializedModuleDirectories());
    CHECK_EQ(modes.size(), size_t(1));
    if (modes.size() == 1) {
        CHECK_EQ(modes[0].id, std::string("content_viewer"));
        CHECK_EQ(modes[0].runtime, std::string("csharp"));
        CHECK_EQ(modes[0].profile, std::string("content"));
        CHECK_EQ(std::filesystem::weakly_canonical(modes[0].assembly),
                 std::filesystem::weakly_canonical(modesDir / "Viewer.dll"));
    }
    CHECK(host.shutdownAll().empty());
}

TEST_CASE(module_host_refuses_unloading_dependency_before_dependent) {
    HostTestFixture fixture;
    fixture.installManifest("basic/alpha.module.json");
    fixture.installManifest("basic/beta.module.json");
    fixture.installLibrary(PETROL_TEST_MODULE_ALPHA_LIB);
    fixture.installLibrary(PETROL_TEST_MODULE_BETA_LIB);

    core::ModuleHost host{testOptions()};
    host.addSearchDirectory(fixture.modules);
    std::vector<core::ModuleError> errors;
    CHECK(host.loadAll(&errors));
    CHECK(errors.empty());

    std::string unloadError;
    CHECK(!host.unloadModule("alpha", &unloadError));
    CHECK(unloadError.find("beta") != std::string::npos);
    CHECK(unloadError.find("depends") != std::string::npos);
    CHECK(host.isInitialized("alpha"));
    CHECK(host.isInitialized("beta"));

    CHECK(host.unloadModule("beta", &unloadError));
    CHECK(unloadError.empty());
    CHECK_EQ(host.initializedModuleDirectories().size(), size_t(1));
    CHECK(host.unloadModule("alpha", &unloadError));
    CHECK(unloadError.empty());
    CHECK_EQ(host.initializedCount(), size_t(0));
    CHECK(host.initializedModuleDirectories().empty());
    expectEvents(fixture, {"init:alpha", "init:beta", "prepare:beta", "shutdown:beta",
                           "prepare:alpha", "shutdown:alpha"});
}

TEST_CASE(module_host_reports_dependency_and_manifest_errors) {
    {
        HostTestFixture fixture;
        fixture.installManifest("errors/missing_dep.module.json");
        core::ModuleHost host{testOptions()};
        host.addSearchDirectory(fixture.modules);
        std::vector<core::ModuleError> errors;
        CHECK(!host.loadAll(&errors));
        CHECK(hasErrorContaining(errors, "not registered"));
        CHECK_EQ(host.initializedCount(), size_t(0));
    }
    {
        HostTestFixture fixture;
        fixture.installManifest("errors/cycle_a.module.json");
        fixture.installManifest("errors/cycle_b.module.json");
        core::ModuleHost host{testOptions()};
        host.addSearchDirectory(fixture.modules);
        std::vector<core::ModuleError> errors;
        CHECK(!host.loadAll(&errors));
        CHECK(hasErrorContaining(errors, "cycle"));
        CHECK_EQ(host.initializedCount(), size_t(0));
    }
    {
        HostTestFixture fixture;
        fixture.installManifest("errors/legacy_api.module.json");
        core::ModuleHost host{testOptions()};
        host.addSearchDirectory(fixture.modules);
        std::vector<core::ModuleError> errors;
        CHECK(!host.loadAll(&errors));
        CHECK(hasErrorContaining(errors, "apiVersion"));
        CHECK_EQ(host.initializedCount(), size_t(0));
    }
    {
        HostTestFixture fixture;
        fixture.installManifest("errors/malformed.module.json");
        core::ModuleHost host{testOptions()};
        host.addSearchDirectory(fixture.modules);
        const auto discoveryErrors = host.discover();
        CHECK(!discoveryErrors.empty());
        CHECK(hasErrorContaining(discoveryErrors, "JSON"));
        std::vector<core::ModuleError> errors;
        CHECK(!host.loadAll(&errors));
        CHECK(hasErrorContaining(errors, "JSON"));
    }
}

TEST_CASE(module_host_rejects_wrong_build_id_before_module_construction) {
    HostTestFixture fixture;
    fixture.installManifest("abi/wrong_build_id.module.json");
    fixture.installLibrary(PETROL_TEST_MODULE_WRONG_BUILD_ID_LIB);

    core::ModuleHost host{testOptions()};
    host.addSearchDirectory(fixture.modules);
    std::vector<core::ModuleError> errors;
    CHECK(!host.loadAll(&errors));
    CHECK(hasErrorContaining(errors, "BUILD_ID mismatch"));
    CHECK(hasErrorContaining(errors, "WrongCompiler"));
    CHECK(hasErrorContaining(errors, std::string(PETROL_BUILD_ID)));
    CHECK_EQ(host.initializedCount(), size_t(0));
    CHECK(fixture.events().empty());
}

TEST_CASE(module_host_rejects_invalid_module_entries_and_identity) {
    {
        HostTestFixture fixture;
        fixture.installManifest("abi/wrong_id.module.json");
        fixture.installLibrary(PETROL_TEST_MODULE_WRONG_ID_LIB);
        core::ModuleHost host{testOptions()};
        host.addSearchDirectory(fixture.modules);
        std::vector<core::ModuleError> errors;
        CHECK(!host.loadAll(&errors));
        CHECK(hasErrorContaining(errors, "module id mismatch"));
        CHECK_EQ(host.initializedCount(), size_t(0));
        CHECK(fixture.events().empty());
    }
    {
        HostTestFixture fixture;
        fixture.installManifest("abi/missing_entry.module.json");
        fixture.installLibrary(PETROL_TEST_MODULE_ALPHA_LIB);
        core::ModuleHost host{testOptions()};
        host.addSearchDirectory(fixture.modules);
        std::vector<core::ModuleError> errors;
        CHECK(!host.loadAll(&errors));
        CHECK(hasErrorContaining(errors, "missing_symbol"));
        CHECK_EQ(host.initializedCount(), size_t(0));
        CHECK(fixture.events().empty());
    }
    {
        HostTestFixture fixture;
        fixture.installManifest("basic/alpha.module.json");
        core::ModuleHost host{testOptions()};
        host.addSearchDirectory(fixture.modules);
        std::vector<core::ModuleError> errors;
        CHECK(!host.loadAll(&errors));
        CHECK(hasErrorContaining(errors, "library"));
        CHECK(hasErrorContaining(errors, "alpha"));
        CHECK_EQ(host.initializedCount(), size_t(0));
    }
}

TEST_CASE(module_host_rolls_back_initialized_modules_on_init_failure) {
    HostTestFixture fixture;
    fixture.installManifest("basic/alpha.module.json");
    fixture.installManifest("abi/init_fail.module.json");
    fixture.installLibrary(PETROL_TEST_MODULE_ALPHA_LIB);
    fixture.installLibrary(PETROL_TEST_MODULE_INIT_FAIL_LIB);

    core::ModuleHost host{testOptions()};
    host.addSearchDirectory(fixture.modules);
    std::vector<core::ModuleError> errors;
    CHECK(!host.loadAll(&errors));
    CHECK(hasErrorContaining(errors, "init_fail"));
    CHECK(hasErrorContaining(errors, "initialize failed"));
    CHECK_EQ(host.initializedCount(), size_t(0));
    expectEvents(fixture, {"init:alpha", "init:init_fail", "prepare:alpha", "shutdown:alpha"});
}

TEST_CASE(module_host_best_effort_keeps_valid_modules_around_errors) {
    HostTestFixture fixture;
    fixture.installManifest("basic/alpha.module.json");
    fixture.installManifest("basic/beta.module.json");
    fixture.installManifest("errors/malformed.module.json");
    fixture.installManifest("errors/cycle_a.module.json");
    fixture.installManifest("errors/cycle_b.module.json");
    fixture.installManifest("errors/legacy_api.module.json");
    fixture.installManifest("errors/missing_dep.module.json");
    fixture.installLibrary(PETROL_TEST_MODULE_ALPHA_LIB);
    fixture.installLibrary(PETROL_TEST_MODULE_BETA_LIB);

    core::ModuleHost host{testOptions()};
    host.addSearchDirectory(fixture.modules);
    const auto errors = host.loadBestEffort();
    CHECK(hasErrorContaining(errors, "malformed"));
    CHECK(hasErrorForModule(errors, "legacy_api"));
    CHECK(hasErrorForModule(errors, "missing_dep"));
    CHECK(hasErrorContaining(errors, "cycle"));

    CHECK_EQ(host.initializedModuleIds().size(), size_t(2));
    CHECK(host.isInitialized("alpha"));
    CHECK(host.isInitialized("beta"));
    expectEvents(fixture, {"init:alpha", "init:beta"});

    CHECK(host.shutdownAll().empty());
    expectEvents(fixture, {"init:alpha", "init:beta", "prepare:beta", "shutdown:beta",
                           "prepare:alpha", "shutdown:alpha"});
}

TEST_CASE(module_host_best_effort_skips_dependents_of_failed_module) {
    HostTestFixture fixture;
    fixture.installManifest("basic/alpha.module.json");
    fixture.installManifest("abi/init_fail.module.json");
    {
        std::ofstream manifest(fixture.modules / "beta.module.json", std::ios::binary);
        manifest << R"({
  "manifestVersion": 1,
  "id": "beta",
  "name": "Beta Depends On Failed Module",
  "version": "1.0.0",
  "apiVersion": 1,
  "entry": "petrol_module_descriptor",
  "depends": [{"id": "init_fail"}]
})";
    }
    fixture.installLibrary(PETROL_TEST_MODULE_ALPHA_LIB);
    fixture.installLibrary(PETROL_TEST_MODULE_INIT_FAIL_LIB);
    fixture.installLibrary(PETROL_TEST_MODULE_BETA_LIB);

    core::ModuleHost host{testOptions()};
    host.addSearchDirectory(fixture.modules);
    const auto errors = host.loadBestEffort();
    CHECK(hasErrorForModule(errors, "init_fail"));
    CHECK(hasErrorContaining(errors, "initialize failed"));
    CHECK(hasErrorForModule(errors, "beta"));
    CHECK(hasErrorContaining(errors, "not initialized"));
    CHECK(host.isInitialized("alpha"));
    CHECK(!host.isInitialized("beta"));
    expectEvents(fixture, {"init:alpha", "init:init_fail"});

    CHECK(host.shutdownAll().empty());
    expectEvents(fixture, {"init:alpha", "init:init_fail", "prepare:alpha", "shutdown:alpha"});
}

TEST_CASE(module_host_standard_search_directories_use_trusted_base_only) {
    HostTestFixture fixture;
    namespace fs = std::filesystem;
    const auto base = fixture.root / "base";
    const auto working = fixture.root / "working";
    fs::create_directories(base / "modules");
    fs::create_directories(base / "config" / "modules");
    fs::create_directories(working / "modules");
    fs::create_directories(working / "config" / "modules");

    const auto previousCwd = fs::current_path();
    struct CwdGuard {
        fs::path path;
        ~CwdGuard() {
            std::error_code error;
            fs::current_path(path, error);
        }
    } guard{previousCwd};
    fs::current_path(working);

    const auto directories = core::ModuleHost::standardSearchDirectories(base);
    CHECK_EQ(directories.size(), size_t(2));
    if (directories.size() == 2) {
        CHECK_EQ(directories[0], fs::weakly_canonical(base / "modules"));
        CHECK_EQ(directories[1], fs::weakly_canonical(base / "config" / "modules"));
    }
    for (const auto& directory : directories) {
        CHECK(directory != fs::weakly_canonical(working / "modules"));
        CHECK(directory != fs::weakly_canonical(working / "config" / "modules"));
    }
    CHECK(core::ModuleHost::standardSearchDirectories(fixture.root / "missing").empty());
}

TEST_CASE(module_host_pump_calls_optional_pumps_in_load_order) {
    HostTestFixture fixture;
    fixture.installManifest("basic/alpha.module.json");
    fixture.installManifest("pump/pump_alpha.module.json");
    fixture.installManifest("pump/pump_beta.module.json");
    fixture.installLibrary(PETROL_TEST_MODULE_ALPHA_LIB);
    fixture.installLibrary(PETROL_TEST_MODULE_PUMP_ALPHA_LIB);
    fixture.installLibrary(PETROL_TEST_MODULE_PUMP_BETA_LIB);

    core::ModuleHost host{testOptions()};
    host.addSearchDirectory(fixture.modules);
    CHECK(host.loadAll());
    CHECK(host.pump(12.5).empty());
    expectEvents(fixture, {"init:alpha", "init:pump_alpha", "init:pump_beta",
                           "pump:pump_alpha", "pump:pump_beta"});
    CHECK(host.shutdownAll().empty());
    expectEvents(fixture, {"init:alpha", "init:pump_alpha", "init:pump_beta",
                           "pump:pump_alpha", "pump:pump_beta",
                           "prepare:pump_beta", "shutdown:pump_beta",
                           "prepare:pump_alpha", "shutdown:pump_alpha",
                           "prepare:alpha", "shutdown:alpha"});
}

TEST_CASE(module_host_explicit_search_directory_is_opt_in) {
    HostTestFixture fixture;
    fixture.installManifest("basic/alpha.module.json");
    fixture.installLibrary(PETROL_TEST_MODULE_ALPHA_LIB);

    core::ModuleHost host{testOptions()};
    host.setSearchDirectories(core::ModuleHost::standardSearchDirectories(fixture.root / "base"));
    CHECK(host.discover().empty());
    CHECK_EQ(host.registry().size(), size_t(0));

    host.addSearchDirectory(fixture.modules);
    CHECK(host.discover().empty());
    CHECK(host.registry().contains("alpha"));
    CHECK(host.loadAll());
    CHECK(host.shutdownAll().empty());
    expectEvents(fixture, {"init:alpha", "prepare:alpha", "shutdown:alpha"});
}

TEST_CASE(engine_module_registry_runs_cpp_module_startup_hook_and_prunes_on_shutdown) {
    HostTestFixture fixture;
    fixture.installManifest("engine/engine_hook.module.json");
    fixture.installLibrary(PETROL_TEST_MODULE_ENGINE_HOOK_LIB);

    core::EngineModuleRegistry modules{testOptions()};
    int staticHookCalls = 0;
    modules.registerStartupHook([&] {
        ++staticHookCalls;
        std::ofstream log(fixture.logFile, std::ios::app | std::ios::binary);
        log << "static_hook\n";
    });

    modules.configureDynamicModules(fixture.root);
    CHECK(modules.loadDynamicModules().empty());
    expectEvents(fixture, {"init:engine_hook"});
    CHECK_EQ(staticHookCalls, 0);

    modules.runStartupHooks();
    CHECK_EQ(staticHookCalls, 1);
    expectEvents(fixture, {"init:engine_hook", "static_hook", "startup_hook:engine_hook"});

    CHECK(modules.pumpDynamicModules(0.0).empty());
    CHECK(modules.shutdownDynamicModules().empty());
    expectEvents(fixture, {"init:engine_hook", "static_hook", "startup_hook:engine_hook",
                           "prepare:engine_hook", "shutdown:engine_hook"});

    modules.runStartupHooks();
    CHECK_EQ(staticHookCalls, 2);
    expectEvents(fixture, {"init:engine_hook", "static_hook", "startup_hook:engine_hook",
                           "prepare:engine_hook", "shutdown:engine_hook", "static_hook"});
}

TEST_CASE(engine_module_registry_discards_startup_hook_from_failed_module) {
    HostTestFixture fixture;
    fixture.installManifest("engine/engine_hook_fail.module.json");
    fixture.installLibrary(PETROL_TEST_MODULE_ENGINE_HOOK_FAIL_LIB);

    core::EngineModuleRegistry modules{testOptions()};
    int staticHookCalls = 0;
    modules.registerStartupHook([&] {
        ++staticHookCalls;
        std::ofstream log(fixture.logFile, std::ios::app | std::ios::binary);
        log << "static_hook\n";
    });

    modules.configureDynamicModules(fixture.root);
    const auto errors = modules.loadDynamicModules();
    CHECK(hasErrorForModule(errors, "engine_hook_fail"));
    expectEvents(fixture, {"init:engine_hook_fail"});

    modules.runStartupHooks();
    CHECK_EQ(staticHookCalls, 1);
    expectEvents(fixture, {"init:engine_hook_fail", "static_hook"});
}

TEST_CASE(engine_module_registry_notifies_static_mode_selected_hooks) {
    core::EngineModuleRegistry modules;
    std::string seenMode;
    int calls = 0;
    modules.registerModeSelectedHook([&](const core::GameModeManifest& mode) {
        ++calls;
        seenMode = mode.id;
    });

    core::GameModeManifest mode;
    mode.id = "static_mode";
    mode.runtime = "native";
    mode.profile = "profile";
    modules.notifyModeSelected(mode);

    CHECK_EQ(calls, 1);
    CHECK_EQ(seenMode, std::string("static_mode"));
}

TEST_CASE(engine_module_registry_runs_mode_selected_hook_and_unload_clears_it) {
    HostTestFixture fixture;
    fixture.installManifest("engine/mode_hook.module.json");
    fixture.installLibrary(PETROL_TEST_MODULE_MODE_HOOK_LIB);

    core::EngineModuleRegistry modules{testOptions()};
    modules.configureDynamicModules(fixture.root);
    CHECK(modules.loadDynamicModules().empty());
    expectEvents(fixture, {"init:mode_hook"});

    core::GameModeManifest mode;
    mode.id = "selected_mode";
    modules.notifyModeSelected(mode);
    expectEvents(fixture, {"init:mode_hook", "mode:selected_mode:mode_hook"});

    std::string unloadError;
    CHECK(modules.dynamicModuleHost().unloadModule("mode_hook", &unloadError));
    CHECK(unloadError.empty());
    modules.notifyModeSelected(mode);
    expectEvents(fixture, {"init:mode_hook", "mode:selected_mode:mode_hook",
                           "prepare:mode_hook", "shutdown:mode_hook"});
}

TEST_CASE(engine_module_registry_discards_mode_selected_hook_from_failed_module) {
    HostTestFixture fixture;
    fixture.installManifest("engine/mode_hook_fail.module.json");
    fixture.installLibrary(PETROL_TEST_MODULE_MODE_HOOK_FAIL_LIB);

    core::EngineModuleRegistry modules{testOptions()};
    modules.configureDynamicModules(fixture.root);
    const auto errors = modules.loadDynamicModules();
    CHECK(hasErrorForModule(errors, "mode_hook_fail"));
    expectEvents(fixture, {"init:mode_hook_fail"});

    core::GameModeManifest mode;
    mode.id = "selected_mode";
    modules.notifyModeSelected(mode);
    expectEvents(fixture, {"init:mode_hook_fail"});
}

TEST_CASE(engine_module_registry_reports_cpp_mount_and_runtime_registrations) {
    HostTestFixture fixture;

    core::EngineModuleRegistry modules{testOptions()};
    int mounted = 0;
    modules.registerMountProvider([&](core::package::GameMountRegistry&, uint64_t) { ++mounted; });
    modules.registerRuntime("cpp_test", [](const core::RuntimeModuleContext& context) {
        core::RuntimeModuleResolution resolution;
        resolution.assetsDir = context.mode.assetsDir;
        resolution.hideCursor = true;
        resolution.makePackageSource = [](const std::filesystem::path&, uint64_t) {
            return std::unique_ptr<core::package::IPackageSource>{};
        };
        resolution.makeRuntime = [](core::manager::PackageManager&, const std::string&,
                                    core::GameRuntimeHost) {
            return std::unique_ptr<core::IGameRuntime>{};
        };
        return resolution;
    });

    core::package::MountManager manager;
    core::package::GameMountRegistry registry(manager);
    modules.registerMounts(registry, 0);
    CHECK_EQ(mounted, 1);
    CHECK(modules.hasRuntime("cpp_test"));

    core::LaunchArguments args;
    core::GameModeManifest mode;
    mode.id = "cpp_mode";
    mode.runtime = "cpp_test";
    mode.profile = "profile";
    mode.assetsDir = fixture.root / "assets";
    const std::string basePath = fixture.root.string();
    auto resolution = modules.resolveRuntime({mode, args, basePath});
    CHECK(resolution.has_value());
    if (resolution) {
        CHECK(resolution->hideCursor);
        CHECK(resolution->assetsDir == mode.assetsDir);
    }
}
