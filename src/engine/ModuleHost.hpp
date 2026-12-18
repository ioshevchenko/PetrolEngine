#pragma once

// Native dynamic-module loader for the C++ module contract (ModuleCpp.hpp).
// Manifests (*.module.json) supply identity, entry symbol and dependencies;
// compatibility with the engine is enforced by matching PETROL_BUILD_ID.

#include "ModuleManifest.hpp"

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace core {

class EngineModuleRegistry;

// One recoverable discovery/load/shutdown problem. Errors never escape via
// exceptions from ModuleHost::loadAll/discover/shutdownAll.
struct ModuleError {
    // Empty when the error is not tied to a specific module.
    std::string moduleId;
    std::filesystem::path path;
    std::string message;

    [[nodiscard]] std::string toString() const;
};

struct ModuleHostOptions {
    // Expected manifest API version.
    uint32_t apiVersion = kModuleApiVersion;
    // Manifest platform filter. Empty selects the current host platform id
    // ("windows", "linux", "macos").
    std::string platform;
};

// Discovers manifests/libraries, resolves dependency order and manages native
// module lifecycles. Not thread-safe: callers serialize host operations.
class ModuleHost {
public:
    ModuleHost();
    explicit ModuleHost(ModuleHostOptions options);
    ~ModuleHost();

    ModuleHost(const ModuleHost&) = delete;
    ModuleHost& operator=(const ModuleHost&) = delete;

    // Configured search directories. Missing directories are ignored, so an
    // engine without a modules directory is a no-op.
    void addSearchDirectory(const std::filesystem::path& directory);
    void setSearchDirectories(std::vector<std::filesystem::path> directories);
    [[nodiscard]] const std::vector<std::filesystem::path>& searchDirectories() const noexcept;

    // Standard trusted module search directories for an engine run:
    // `<basePath>/modules` and `<basePath>/config/modules`. The working directory
    // is never searched implicitly.
    [[nodiscard]] static std::vector<std::filesystem::path> standardSearchDirectories(
            const std::filesystem::path& basePath);

    // Registry passed to IEngineModule::initialize(). EngineModuleRegistry sets
    // this to itself; direct host use may leave it null for modules that do not
    // register engine contributions.
    void setEngineModuleRegistry(EngineModuleRegistry* registry) noexcept;

    // Scans search directories for *.module.json and platform shared libraries.
    std::vector<ModuleError> discover();

    // Discovers, resolves load order, loads libraries, validates BUILD_ID and
    // calls initialize() in dependency order. On failure rolls back.
    bool loadAll(std::vector<ModuleError>* errors = nullptr);

    // Best-effort startup variant: keeps valid modules initialized and reports
    // every recoverable problem.
    std::vector<ModuleError> loadBestEffort();

    // Calls prepareShutdown()/shutdown()/destroy() and unloads libraries in
    // reverse load order. Safe to call repeatedly.
    std::vector<ModuleError> shutdownAll();

    // Drives optional IEngineModule::pump(double) callbacks in load order.
    std::vector<ModuleError> pump(double now);

    // Shuts down and unloads one module. Refuses while another initialized
    // module depends on it.
    bool unloadModule(std::string_view id, std::string* error = nullptr);

    [[nodiscard]] const ModuleManifestRegistry& registry() const noexcept;
    [[nodiscard]] const std::vector<ModuleError>& discoveryErrors() const noexcept;
    [[nodiscard]] const std::vector<ModuleError>& lastErrors() const noexcept;
    [[nodiscard]] const std::vector<std::filesystem::path>& discoveredLibraries() const noexcept;

    [[nodiscard]] std::vector<std::string> initializedModuleIds() const;
    // Directories containing manifests of initialized modules, without duplicates,
    // sorted by module id for deterministic resource/shader root discovery.
    [[nodiscard]] std::vector<std::filesystem::path> initializedModuleDirectories() const;
    [[nodiscard]] bool isInitialized(std::string_view id) const noexcept;
    [[nodiscard]] std::size_t initializedCount() const noexcept;

    [[nodiscard]] static std::string currentPlatformId();

    // Module id whose initialize() is currently executing on this thread, or
    // empty outside module initialization.
    [[nodiscard]] static std::string_view currentInitializingModuleId() noexcept;

private:
    struct LoadedModule;

    [[nodiscard]] std::filesystem::path resolveLibraryFor(const ModuleManifest& manifest) const;
    bool loadOne(const ModuleManifest& manifest, std::unique_ptr<LoadedModule>* out, ModuleError* error);
    void shutdownRecord(LoadedModule& record, std::vector<ModuleError>* errors);
    void rollbackLoaded(std::vector<ModuleError>* errors);

    ModuleHostOptions m_options;
    std::vector<std::filesystem::path> m_searchDirectories;
    ModuleManifestRegistry m_registry;
    std::map<std::string, std::filesystem::path> m_libraryForModule;
    std::vector<std::filesystem::path> m_discoveredLibraries;
    std::vector<ModuleError> m_discoveryErrors;
    std::vector<ModuleError> m_lastErrors;
    std::vector<std::unique_ptr<LoadedModule>> m_loaded;
    EngineModuleRegistry* m_engineModules = nullptr;
};

} // namespace core
