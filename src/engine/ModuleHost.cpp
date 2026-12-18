#include "ModuleHost.hpp"

#include "EngineModule.hpp"
#include "ModuleCpp.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <exception>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#ifdef _WIN32
using NativeHandle = HMODULE;
#else
using NativeHandle = void*;
#endif

namespace {

thread_local const std::string* g_activeModuleId = nullptr;

struct ActiveModuleScope {
    const std::string* previous = nullptr;

    explicit ActiveModuleScope(const std::string* moduleId) noexcept : previous(g_activeModuleId) {
        g_activeModuleId = moduleId;
    }

    ~ActiveModuleScope() {
        g_activeModuleId = previous;
    }

    ActiveModuleScope(const ActiveModuleScope&) = delete;
    ActiveModuleScope& operator=(const ActiveModuleScope&) = delete;
};

std::string lowerAscii(std::string text) {
    for (char& ch : text) {
        const auto value = static_cast<unsigned char>(ch);
        if (value >= 'A' && value <= 'Z') ch = static_cast<char>(value - 'A' + 'a');
    }
    return text;
}

bool endsWith(std::string_view text, std::string_view suffix) {
    return text.size() >= suffix.size() && text.substr(text.size() - suffix.size()) == suffix;
}

#ifdef _WIN32
std::string win32ErrorMessage(DWORD code) {
    LPSTR buffer = nullptr;
    const DWORD length = FormatMessageA(
            FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
            nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
            reinterpret_cast<LPSTR>(&buffer), 0, nullptr);
    std::string result;
    if (length != 0 && buffer != nullptr) {
        result.assign(buffer, length);
        while (!result.empty() &&
               (result.back() == '\r' || result.back() == '\n' || result.back() == ' ')) {
            result.pop_back();
        }
        LocalFree(buffer);
    }
    if (result.empty()) result = "Windows error " + std::to_string(code);
    return result;
}
#endif

bool openLibrary(const std::filesystem::path& path, NativeHandle* out, std::string* error) {
    *out = nullptr;
#ifdef _WIN32
    // Resolve dependent DLLs (PetrolEngine.dll, shared engine libraries, or SDK DLLs
    // staged beside the plugin) from both the loading plugin's directory and the
    // application directory/System32, independent of the current working directory.
    const HMODULE handle = LoadLibraryExW(
            path.wstring().c_str(), nullptr,
            LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!handle) {
        *error = "LoadLibraryExW failed for '" + path.string() + "': " +
                 win32ErrorMessage(GetLastError());
        return false;
    }
    *out = handle;
    return true;
#else
    void* handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        const char* detail = dlerror();
        *error = "dlopen failed for '" + path.string() + "': " +
                 (detail ? std::string(detail) : std::string("unknown error"));
        return false;
    }
    *out = handle;
    return true;
#endif
}

template <typename Function>
bool resolveEntry(NativeHandle handle, const std::string& symbol, Function* out,
                  std::string* error) {
    *out = nullptr;
#ifdef _WIN32
    const FARPROC proc = GetProcAddress(handle, symbol.c_str());
    if (!proc) {
        *error = "GetProcAddress failed for '" + symbol + "': " +
                 win32ErrorMessage(GetLastError());
        return false;
    }
    Function fn = nullptr;
    static_assert(sizeof(fn) == sizeof(proc), "function pointer size mismatch");
    std::memcpy(&fn, &proc, sizeof(fn));
    *out = fn;
    return true;
#else
    dlerror();
    void* sym = dlsym(handle, symbol.c_str());
    const char* detail = dlerror();
    if (detail) {
        *error = "dlsym failed for '" + symbol + "': " + detail;
        return false;
    }
    if (!sym) {
        *error = "dlsym returned null for '" + symbol + "'";
        return false;
    }
    Function fn = nullptr;
    static_assert(sizeof(fn) == sizeof(sym), "function pointer size mismatch");
    std::memcpy(&fn, &sym, sizeof(fn));
    *out = fn;
    return true;
#endif
}

bool closeLibrary(NativeHandle* handle, std::string* error) {
    if (*handle == nullptr) return true;
#ifdef _WIN32
    const BOOL ok = FreeLibrary(*handle);
    *handle = nullptr;
    if (!ok) {
        *error = "FreeLibrary failed: " + win32ErrorMessage(GetLastError());
        return false;
    }
    return true;
#else
    const int rc = dlclose(*handle);
    *handle = nullptr;
    if (rc != 0) {
        const char* detail = dlerror();
        *error = "dlclose failed: " +
                 (detail ? std::string(detail) : std::string("unknown error"));
        return false;
    }
    return true;
#endif
}

bool isLibraryFile(const std::filesystem::path& path) {
    const auto ext = lowerAscii(path.extension().string());
#ifdef _WIN32
    return ext == ".dll";
#elif defined(__APPLE__)
    return ext == ".so" || ext == ".dylib";
#else
    return ext == ".so";
#endif
}

std::vector<std::string> candidateLibraryNames(const core::ModuleManifest& manifest) {
    std::vector<std::string> names;
    auto pushUnique = [&names](std::string name) {
        if (std::find(names.begin(), names.end(), name) == names.end())
            names.push_back(std::move(name));
    };
    auto addForStem = [&](const std::string& stem) {
        if (stem.empty()) return;
        // Standard plugin naming is `petrol_<id>` next to `<id>.module.json`
        // (for example `petrol_example.dll` + `example.module.json`). Keep the
        // unprefixed `<id>` spelling as a compatibility fallback.
        std::vector<std::string> stems{stem};
        if (!stem.starts_with("petrol_")) stems.push_back("petrol_" + stem);
        for (const auto& candidateStem : stems) {
#ifdef _WIN32
            pushUnique(candidateStem + ".dll");
#elif defined(__APPLE__)
            pushUnique("lib" + candidateStem + ".so");
            pushUnique(candidateStem + ".so");
            pushUnique("lib" + candidateStem + ".dylib");
            pushUnique(candidateStem + ".dylib");
#else
            pushUnique("lib" + candidateStem + ".so");
            pushUnique(candidateStem + ".so");
#endif
        }
    };

    addForStem(manifest.id);

    // `alpha.module.json` may sit next to `alpha.dll` / `libalpha.so`.
    const auto filename = manifest.sourcePath.filename().string();
    const auto lowerFilename = lowerAscii(filename);
    constexpr std::string_view kManifestSuffix = ".module.json";
    if (endsWith(lowerFilename, kManifestSuffix) && filename.size() >= kManifestSuffix.size()) {
        const auto stem = filename.substr(0, filename.size() - kManifestSuffix.size());
        if (lowerAscii(stem) != "petrol") addForStem(stem);
    }
    return names;
}

} // namespace

namespace core {

std::string ModuleError::toString() const {
    std::string result;
    if (!moduleId.empty()) result += "module '" + moduleId + "': ";
    if (!path.empty()) result += path.string() + ": ";
    result += message;
    return result;
}

struct ModuleHost::LoadedModule {
    std::string id;
    std::filesystem::path manifestPath;
    std::filesystem::path libraryPath;
    NativeHandle handle = nullptr;
    IEngineModule* module = nullptr;
    void (*destroy)(IEngineModule*) = nullptr;
    bool initialized = false;
};

ModuleHost::ModuleHost() : ModuleHost(ModuleHostOptions{}) {}

ModuleHost::ModuleHost(ModuleHostOptions options) : m_options(std::move(options)) {}

ModuleHost::~ModuleHost() {
    if (!m_loaded.empty()) {
        std::vector<ModuleError> ignored;
        rollbackLoaded(&ignored);
    }
}

void ModuleHost::setEngineModuleRegistry(EngineModuleRegistry* registry) noexcept {
    m_engineModules = registry;
}

std::string ModuleHost::currentPlatformId() {
#if defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#else
    return "linux";
#endif
}

std::string_view ModuleHost::currentInitializingModuleId() noexcept {
    return g_activeModuleId ? std::string_view(*g_activeModuleId) : std::string_view{};
}

std::vector<std::filesystem::path> ModuleHost::standardSearchDirectories(
        const std::filesystem::path& basePath) {
    std::vector<std::filesystem::path> roots;
    auto addRoot = [&roots](const std::filesystem::path& root) {
        if (root.empty()) return;
        std::error_code error;
        auto normalized = std::filesystem::weakly_canonical(root, error);
        if (error) normalized = root.lexically_normal();
        if (std::find(roots.begin(), roots.end(), normalized) == roots.end())
            roots.push_back(std::move(normalized));
    };
    addRoot(basePath);

    std::vector<std::filesystem::path> directories;
    for (const auto& root : roots) {
        for (const auto& relative : {std::filesystem::path("modules"),
                                     std::filesystem::path("config") / "modules"}) {
            const auto candidate = root / relative;
            std::error_code error;
            if (!std::filesystem::is_directory(candidate, error) || error) continue;
            auto normalized = std::filesystem::weakly_canonical(candidate, error);
            if (error) normalized = candidate.lexically_normal();
            if (std::find(directories.begin(), directories.end(), normalized) == directories.end())
                directories.push_back(std::move(normalized));
        }
    }
    return directories;
}

void ModuleHost::addSearchDirectory(const std::filesystem::path& directory) {
    if (directory.empty()) return;
    m_searchDirectories.push_back(directory);
}

void ModuleHost::setSearchDirectories(std::vector<std::filesystem::path> directories) {
    m_searchDirectories = std::move(directories);
}

const std::vector<std::filesystem::path>& ModuleHost::searchDirectories() const noexcept {
    return m_searchDirectories;
}

const ModuleManifestRegistry& ModuleHost::registry() const noexcept {
    return m_registry;
}

const std::vector<ModuleError>& ModuleHost::discoveryErrors() const noexcept {
    return m_discoveryErrors;
}

const std::vector<ModuleError>& ModuleHost::lastErrors() const noexcept {
    return m_lastErrors;
}

const std::vector<std::filesystem::path>& ModuleHost::discoveredLibraries() const noexcept {
    return m_discoveredLibraries;
}

std::vector<ModuleError> ModuleHost::discover() {
    std::vector<ModuleError> errors;
    if (!m_loaded.empty()) {
        errors.push_back({"", {}, "cannot rediscover modules while modules are initialized"});
        m_discoveryErrors = errors;
        return errors;
    }

    m_registry = ModuleManifestRegistry{};
    m_libraryForModule.clear();
    m_discoveredLibraries.clear();
    m_discoveryErrors.clear();

    std::vector<std::filesystem::path> manifestFiles;
    std::vector<std::filesystem::path> libraryFiles;

    for (const auto& directory : m_searchDirectories) {
        std::error_code ec;
        if (!std::filesystem::exists(directory, ec)) {
            if (ec) {
                errors.push_back({"", directory, "module search path check failed: " + ec.message()});
            }
            // Missing modules directory is a normal no-op configuration.
            continue;
        }
        if (!std::filesystem::is_directory(directory, ec)) {
            errors.push_back({"", directory,
                              ec ? "module search path check failed: " + ec.message()
                                 : "module search path is not a directory"});
            continue;
        }

        try {
            std::filesystem::recursive_directory_iterator it(
                    directory, std::filesystem::directory_options::skip_permission_denied);
            const std::filesystem::recursive_directory_iterator end;
            for (; it != end; ++it) {
                std::error_code fileEc;
                if (!it->is_regular_file(fileEc) || fileEc) continue;
                const auto path = it->path();
                const auto filename = lowerAscii(path.filename().string());
                if (endsWith(filename, ".module.json")) {
                    manifestFiles.push_back(path);
                } else if (isLibraryFile(path)) {
                    libraryFiles.push_back(path);
                }
            }
        } catch (const std::exception& error) {
            errors.push_back({"", directory, std::string("module directory scan failed: ") + error.what()});
        }
    }

    auto sortUnique = [](std::vector<std::filesystem::path>& paths) {
        std::sort(paths.begin(), paths.end());
        paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
    };
    sortUnique(manifestFiles);
    sortUnique(libraryFiles);
    m_discoveredLibraries = libraryFiles;

    for (const auto& manifestPath : manifestFiles) {
        ModuleManifest manifest;
        try {
            manifest = loadModuleManifest(manifestPath);
        } catch (const std::exception& error) {
            errors.push_back({"", manifestPath, error.what()});
            continue;
        }
        const auto id = manifest.id;
        try {
            m_registry.add(std::move(manifest));
        } catch (const std::exception& error) {
            errors.push_back({id, manifestPath, error.what()});
        }
    }

    for (const auto& id : m_registry.ids()) {
        const auto* manifest = m_registry.find(id);
        if (!manifest || manifest->entry.empty()) continue;
        const auto library = resolveLibraryFor(*manifest);
        if (!library.empty()) m_libraryForModule.emplace(id, library);
    }

    m_discoveryErrors = errors;
    return errors;
}

std::filesystem::path ModuleHost::resolveLibraryFor(const ModuleManifest& manifest) const {
    if (manifest.entry.empty()) return {};
    const auto parent = manifest.sourcePath.parent_path();
    const auto names = candidateLibraryNames(manifest);

    auto findByName = [&](const std::filesystem::path& directory,
                          const std::string& name) -> std::filesystem::path {
        for (const auto& library : m_discoveredLibraries) {
            if (library.parent_path() == directory && library.filename().string() == name) return library;
        }
        return {};
    };

    // Prefer a library sitting next to its manifest.
    for (const auto& name : names) {
        const auto found = findByName(parent, name);
        if (!found.empty()) return found;
    }

    // `petrol.module.json` is a directory-level manifest. If it names no
    // matching library, accept a single library placed beside it.
    const auto manifestName = lowerAscii(manifest.sourcePath.filename().string());
    if (manifestName == "petrol.module.json") {
        std::filesystem::path only;
        std::size_t count = 0;
        for (const auto& library : m_discoveredLibraries) {
            if (library.parent_path() == parent) {
                only = library;
                ++count;
            }
        }
        if (count == 1) return only;
    }

    // Then allow a library from any configured search directory.
    for (const auto& name : names) {
        for (const auto& library : m_discoveredLibraries) {
            if (library.filename().string() == name) return library;
        }
    }
    return {};
}

bool ModuleHost::loadOne(const ModuleManifest& manifest, std::unique_ptr<LoadedModule>* out,
                         ModuleError* error) {
    if (manifest.entry.empty()) {
        // Managed/content module: no native shared library to open or BUILD_ID to check.
        // Platform/API/dependency validation has already happened during load ordering.
        auto loaded = std::make_unique<LoadedModule>();
        loaded->id = manifest.id;
        loaded->manifestPath = manifest.sourcePath;
        loaded->initialized = true;
        *out = std::move(loaded);
        return true;
    }

    const auto libraryIt = m_libraryForModule.find(manifest.id);
    if (libraryIt == m_libraryForModule.end()) {
        *error = {manifest.id, manifest.sourcePath,
                  "library for module '" + manifest.id + "' was not found in module search directories"};
        return false;
    }

    const auto& libraryPath = libraryIt->second;
    NativeHandle handle = nullptr;
    std::string detail;
    if (!openLibrary(libraryPath, &handle, &detail)) {
        *error = {manifest.id, libraryPath, detail};
        return false;
    }

    auto fail = [&](std::string message) {
        std::string closeError;
        if (handle != nullptr) closeLibrary(&handle, &closeError);
        *error = {manifest.id, libraryPath, std::move(message)};
        return false;
    };

    PetrolCppModuleDescriptorFn entry = nullptr;
    if (!resolveEntry(handle, manifest.entry, &entry, &detail)) return fail(detail);
    if (!entry) return fail("entry symbol '" + manifest.entry + "' is null");

    PetrolCppModuleDescriptor descriptor{};
    try {
        descriptor = entry();
    } catch (const std::exception& exception) {
        return fail(std::string("descriptor function threw an exception: ") + exception.what());
    } catch (...) {
        return fail("descriptor function threw an unknown exception");
    }

    if (!descriptor.build_id || descriptor.build_id[0] == '\0')
        return fail("module build_id is null or empty");
    if (std::string_view(descriptor.build_id) != std::string_view(PETROL_BUILD_ID)) {
        return fail("BUILD_ID mismatch: module was built for '" +
                    std::string(descriptor.build_id) + "' but host expects '" + PETROL_BUILD_ID +
                    "'; rebuild the module against this engine build");
    }
    if (!descriptor.module_id || descriptor.module_id[0] == '\0')
        return fail("module id is null or empty");
    if (manifest.id != descriptor.module_id) {
        return fail("module id mismatch: manifest declares '" + manifest.id +
                    "' but library reports '" + std::string(descriptor.module_id) + "'");
    }
    if (!descriptor.create) return fail("module create function pointer is null");
    if (!descriptor.destroy) return fail("module destroy function pointer is null");

    // BUILD_ID and module identity are validated before the module object is constructed.
    IEngineModule* instance = nullptr;
    try {
        instance = descriptor.create();
    } catch (const std::exception& exception) {
        return fail(std::string("module create threw an exception: ") + exception.what());
    } catch (...) {
        return fail("module create threw an unknown exception");
    }
    if (!instance) return fail("module create returned null");

    auto destroyInstance = [&]() {
        try {
            descriptor.destroy(instance);
        } catch (...) {
        }
    };

    bool initialized = false;
    std::string initFailure;
    {
        ActiveModuleScope activeScope(&manifest.id);
        try {
            initialized = instance->initialize(m_engineModules);
        } catch (const std::exception& exception) {
            initFailure = std::string("module initialize threw an exception: ") + exception.what();
        } catch (...) {
            initFailure = "module initialize threw an unknown exception";
        }
    }
    if (!initialized) {
        if (m_engineModules) m_engineModules->removeModuleContributions(manifest.id);
        destroyInstance();
        if (!initFailure.empty()) return fail(std::move(initFailure));
        return fail("module initialize failed");
    }

    auto loaded = std::make_unique<LoadedModule>();
    loaded->id = manifest.id;
    loaded->manifestPath = manifest.sourcePath;
    loaded->libraryPath = libraryPath;
    loaded->handle = handle;
    loaded->module = instance;
    loaded->destroy = descriptor.destroy;
    loaded->initialized = true;
    handle = nullptr;
    *out = std::move(loaded);
    return true;
}

void ModuleHost::shutdownRecord(LoadedModule& record, std::vector<ModuleError>* errors) {
    // Drop registry-owned std::function/objects from this DLL before its code is
    // unloaded; erasing them later would call into unmapped module memory.
    if (record.initialized && m_engineModules) {
        m_engineModules->removeModuleContributions(record.id);
    }
    if (record.initialized && record.module) {
        try {
            record.module->prepareShutdown();
        } catch (const std::exception& exception) {
            errors->push_back({record.id, record.libraryPath,
                               std::string("prepareShutdown threw an exception: ") + exception.what()});
        } catch (...) {
            errors->push_back({record.id, record.libraryPath,
                               "prepareShutdown threw an unknown exception"});
        }
        try {
            record.module->shutdown();
        } catch (const std::exception& exception) {
            errors->push_back({record.id, record.libraryPath,
                               std::string("shutdown threw an exception: ") + exception.what()});
        } catch (...) {
            errors->push_back({record.id, record.libraryPath,
                               "shutdown threw an unknown exception"});
        }
        record.initialized = false;
    }
    if (record.module) {
        if (record.destroy) {
            try {
                record.destroy(record.module);
            } catch (const std::exception& exception) {
                errors->push_back({record.id, record.libraryPath,
                                   std::string("module destroy threw an exception: ") + exception.what()});
            } catch (...) {
                errors->push_back({record.id, record.libraryPath,
                                   "module destroy threw an unknown exception"});
            }
        }
        record.module = nullptr;
        record.destroy = nullptr;
    }
    if (record.handle != nullptr) {
        std::string closeError;
        if (!closeLibrary(&record.handle, &closeError)) {
            errors->push_back({record.id, record.libraryPath,
                               "failed to unload module library: " + closeError});
        }
    }
}

void ModuleHost::rollbackLoaded(std::vector<ModuleError>* errors) {
    for (auto it = m_loaded.rbegin(); it != m_loaded.rend(); ++it) {
        if (*it) shutdownRecord(**it, errors);
    }
    m_loaded.clear();
}

bool ModuleHost::loadAll(std::vector<ModuleError>* errors) {
    std::vector<ModuleError> collected;
    m_lastErrors.clear();

    if (!m_loaded.empty()) {
        collected.push_back({"", {}, "modules are already initialized"});
        m_lastErrors = collected;
        if (errors) *errors = std::move(collected);
        return false;
    }

    auto discovery = discover();
    if (!discovery.empty()) {
        collected.insert(collected.end(), std::make_move_iterator(discovery.begin()),
                         std::make_move_iterator(discovery.end()));
        m_lastErrors = collected;
        if (errors) *errors = std::move(collected);
        return false;
    }

    const std::string platform =
            m_options.platform.empty() ? currentPlatformId() : m_options.platform;
    std::vector<const ModuleManifest*> order;
    try {
        order = m_registry.resolveLoadOrderForApi(m_options.apiVersion, platform);
    } catch (const std::exception& error) {
        collected.push_back({"", {}, error.what()});
        m_lastErrors = collected;
        if (errors) *errors = std::move(collected);
        return false;
    }

    for (const ModuleManifest* manifest : order) {
        std::unique_ptr<LoadedModule> loaded;
        ModuleError error;
        if (!loadOne(*manifest, &loaded, &error)) {
            collected.push_back(std::move(error));
            rollbackLoaded(&collected);
            m_lastErrors = collected;
            if (errors) *errors = std::move(collected);
            return false;
        }
        m_loaded.push_back(std::move(loaded));
    }

    m_lastErrors.clear();
    if (errors) errors->clear();
    return true;
}

std::vector<ModuleError> ModuleHost::loadBestEffort() {
    std::vector<ModuleError> collected;
    m_lastErrors.clear();

    if (!m_loaded.empty()) {
        collected.push_back({"", {}, "modules are already initialized"});
        m_lastErrors = collected;
        return collected;
    }

    auto discovery = discover();
    collected.insert(collected.end(), std::make_move_iterator(discovery.begin()),
                     std::make_move_iterator(discovery.end()));

    const std::string platform =
            m_options.platform.empty() ? currentPlatformId() : m_options.platform;

    std::map<std::string, const ModuleManifest*> available;
    for (const auto& id : m_registry.ids()) {
        const auto* manifest = m_registry.find(id);
        if (!manifest) continue;
        if (!platform.empty() && !manifest->supportsPlatform(platform)) continue;
        if (!isApiVersionCompatible(manifest->apiVersion, m_options.apiVersion)) {
            collected.push_back({manifest->id, manifest->sourcePath,
                                 "module targets apiVersion " + std::to_string(manifest->apiVersion) +
                                         " but host API version is " + std::to_string(m_options.apiVersion)});
            continue;
        }
        available.emplace(id, manifest);
    }

    for (;;) {
        std::vector<std::pair<std::string, std::string>> rejected;
        for (const auto& [id, manifest] : available) {
            (void)id;
            bool invalid = false;
            std::string reason;
            auto fail = [&invalid, &reason](std::string message) {
                if (invalid) return;
                invalid = true;
                reason = std::move(message);
            };

            for (const auto& dependency : manifest->depends) {
                const auto found = available.find(dependency.id);
                if (found == available.end()) {
                    const auto* registered = m_registry.find(dependency.id);
                    if (registered && !platform.empty() && !registered->supportsPlatform(platform)) {
                        fail("requires '" + dependency.id + "' which is not available on platform '" +
                             platform + "'");
                    } else if (registered) {
                        fail("requires '" + dependency.id + "' which is not available");
                    } else {
                        fail("requires '" + dependency.id + "' which is not registered");
                    }
                    continue;
                }
                if (dependency.constraint &&
                    !dependency.constraint->matches(found->second->version)) {
                    fail("requires '" + dependency.id + "' " + dependency.constraint->toString() +
                         " but registered version is " + found->second->version.toString());
                }
            }
            for (const auto& dependency : manifest->optionalDepends) {
                const auto found = available.find(dependency.id);
                if (found == available.end()) continue;
                if (dependency.constraint &&
                    !dependency.constraint->matches(found->second->version)) {
                    fail("optionally depends on '" + dependency.id + "' " +
                         dependency.constraint->toString() + " but registered version is " +
                         found->second->version.toString());
                }
            }
            if (invalid) rejected.emplace_back(manifest->id, std::move(reason));
        }
        if (rejected.empty()) break;
        for (auto& [id, reason] : rejected) {
            const auto* manifest = available.at(id);
            collected.push_back({id, manifest->sourcePath, std::move(reason)});
            available.erase(id);
        }
    }

    std::map<std::string, std::set<std::string>> dependents;
    std::map<std::string, std::size_t> indegree;
    for (const auto& [id, manifest] : available) {
        (void)manifest;
        indegree.emplace(id, 0);
    }
    auto addEdge = [&](const std::string& dependencyId, const std::string& dependentId) {
        if (dependents[dependencyId].insert(dependentId).second) ++indegree[dependentId];
    };
    for (const auto& [id, manifest] : available) {
        for (const auto& dependency : manifest->depends) addEdge(dependency.id, id);
        for (const auto& dependency : manifest->optionalDepends) {
            if (available.contains(dependency.id)) addEdge(dependency.id, id);
        }
    }

    std::set<std::string> ready;
    for (const auto& [id, degree] : indegree) {
        if (degree == 0) ready.insert(id);
    }
    std::vector<const ModuleManifest*> order;
    order.reserve(available.size());
    while (!ready.empty()) {
        const auto id = *ready.begin();
        ready.erase(ready.begin());
        order.push_back(available.at(id));

        const auto found = dependents.find(id);
        if (found == dependents.end()) continue;
        for (const auto& dependentId : found->second) {
            const auto degree = indegree.find(dependentId);
            if (degree == indegree.end()) continue;
            if (--degree->second == 0) ready.insert(dependentId);
        }
    }

    if (order.size() != available.size()) {
        std::string cycleIds;
        for (const auto& [id, degree] : indegree) {
            if (degree == 0) continue;
            if (!cycleIds.empty()) cycleIds += ", ";
            cycleIds += id;
        }
        collected.push_back({"", {}, "dependency cycle detected among modules: " + cycleIds});
    }

    for (const ModuleManifest* manifest : order) {
        std::string blockedReason;
        for (const auto& dependency : manifest->depends) {
            if (!isInitialized(dependency.id)) {
                blockedReason = "cannot initialize: required dependency '" + dependency.id +
                                "' is not initialized";
                break;
            }
        }
        if (!blockedReason.empty()) {
            collected.push_back({manifest->id, manifest->sourcePath, std::move(blockedReason)});
            continue;
        }

        std::unique_ptr<LoadedModule> loaded;
        ModuleError error;
        if (!loadOne(*manifest, &loaded, &error)) {
            collected.push_back(std::move(error));
            continue;
        }
        m_loaded.push_back(std::move(loaded));
    }

    m_lastErrors = collected;
    return collected;
}

std::vector<ModuleError> ModuleHost::shutdownAll() {
    std::vector<ModuleError> errors;
    rollbackLoaded(&errors);
    m_lastErrors = errors;
    return errors;
}

std::vector<ModuleError> ModuleHost::pump(double now) {
    std::vector<ModuleError> errors;
    for (auto& record : m_loaded) {
        if (!record || !record->initialized || !record->module) continue;
        try {
            record->module->pump(now);
        } catch (const std::exception& exception) {
            errors.push_back({record->id, record->libraryPath,
                              std::string("pump threw an exception: ") + exception.what()});
        } catch (...) {
            errors.push_back({record->id, record->libraryPath, "pump threw an unknown exception"});
        }
    }
    return errors;
}

bool ModuleHost::unloadModule(std::string_view id, std::string* error) {
    auto it = std::find_if(m_loaded.begin(), m_loaded.end(),
                           [&](const auto& record) {
                               return record && std::string_view(record->id) == id;
                           });
    if (it == m_loaded.end()) {
        if (error) *error = "module '" + std::string(id) + "' is not loaded";
        return false;
    }

    for (const auto& other : m_loaded) {
        if (!other || other.get() == it->get() || !other->initialized) continue;
        const auto* manifest = m_registry.find(other->id);
        if (!manifest) continue;
        auto dependsOn = [&](const std::vector<ModuleDependency>& dependencies) {
            for (const auto& dependency : dependencies) {
                if (std::string_view(dependency.id) == id) return true;
            }
            return false;
        };
        if (dependsOn(manifest->depends) || dependsOn(manifest->optionalDepends)) {
            if (error) {
                *error = "cannot unload module '" + std::string(id) +
                         "': initialized module '" + other->id + "' depends on it";
            }
            return false;
        }
    }

    std::vector<ModuleError> errors;
    shutdownRecord(**it, &errors);
    m_loaded.erase(it);

    if (!errors.empty()) {
        std::string combined;
        for (const auto& item : errors) {
            if (!combined.empty()) combined += "; ";
            combined += item.message;
        }
        if (error) *error = combined;
        m_lastErrors = errors;
        return false;
    }
    if (error) error->clear();
    return true;
}

std::vector<std::string> ModuleHost::initializedModuleIds() const {
    std::vector<std::string> result;
    result.reserve(m_loaded.size());
    for (const auto& record : m_loaded) {
        if (record && record->initialized) result.push_back(record->id);
    }
    return result;
}

std::vector<std::filesystem::path> ModuleHost::initializedModuleDirectories() const {
    std::vector<std::filesystem::path> result;
    std::set<std::filesystem::path> seen;
    for (const auto& record : m_loaded) {
        if (!record || !record->initialized || record->manifestPath.empty()) continue;
        const auto directory = record->manifestPath.parent_path();
        std::error_code ec;
        const auto canonical = std::filesystem::weakly_canonical(directory, ec);
        const auto key = ec ? directory.lexically_normal() : canonical;
        if (seen.insert(key).second) result.push_back(directory);
    }
    return result;
}

bool ModuleHost::isInitialized(std::string_view id) const noexcept {
    for (const auto& record : m_loaded) {
        if (record && record->initialized && std::string_view(record->id) == id) return true;
    }
    return false;
}

std::size_t ModuleHost::initializedCount() const noexcept {
    std::size_t count = 0;
    for (const auto& record : m_loaded) {
        if (record && record->initialized) ++count;
    }
    return count;
}

} // namespace core
