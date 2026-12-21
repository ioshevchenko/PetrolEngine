#include "CoralRuntime.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace csharp {
    namespace {
        std::string utf8Path(const std::filesystem::path& path) {
            const auto utf8 = path.u8string();
            return {utf8.begin(), utf8.end()};
        }

        void clearEnvVar(const char* name) {
#ifdef _WIN32
            _putenv_s(name, "");
#else
            ::unsetenv(name);
#endif
        }

        void setEnvVar(const char* name, const char* value) {
#ifdef _WIN32
            _putenv_s(name, value);
#else
            ::setenv(name, value, 1);
#endif
        }

        // Strip CoreCLR injection / startup-hook / profiler environment variables before
        // hostfxr boots the runtime, and disable diagnostic IPC pipes in Release builds.
        void sanitizeDotNetEnvironment() {
            static constexpr const char* kBlockedVars[] = {
                "DOTNET_STARTUP_HOOKS",
                "DOTNET_ADDITIONAL_DEPS",
                "DOTNET_SHARED_STORE",
                "DOTNET_MULTILEVEL_LOOKUP",
                "CORECLR_ENABLE_PROFILING",
                "CORECLR_PROFILER",
                "CORECLR_PROFILER_PATH",
                "CORECLR_PROFILER_PATH_32",
                "CORECLR_PROFILER_PATH_64",
                "COMPlus_EnableDiagnostics",
            };
            for (const char* name : kBlockedVars) {
                clearEnvVar(name);
            }
#ifdef NDEBUG
            setEnvVar("DOTNET_EnableDiagnostics", "0");
#endif
        }

        bool hasDllExtension(const std::filesystem::path& path) {
            std::string ext = path.extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return ext == ".dll";
        }

        bool isWithinRoot(const std::filesystem::path& candidate, const std::filesystem::path& root) {
            auto rootIt = root.begin();
            auto candIt = candidate.begin();
            for (; rootIt != root.end(); ++rootIt, ++candIt) {
                if (candIt == candidate.end() || *candIt != *rootIt) {
                    return false;
                }
            }
            return true;
        }
    }

    std::filesystem::path validateManagedAssemblyPath(
        const std::filesystem::path& path,
        const std::filesystem::path& allowedRoot) {
        if (path.empty()) {
            throw std::runtime_error("Managed assembly path is empty");
        }
        std::error_code ec;
        const std::filesystem::path canonicalPath = std::filesystem::canonical(path, ec);
        if (ec) {
            throw std::runtime_error("Managed assembly not found: " + utf8Path(path));
        }
        if (!std::filesystem::is_regular_file(canonicalPath, ec) || ec) {
            throw std::runtime_error("Managed assembly is not a regular file: " + utf8Path(canonicalPath));
        }
        if (!hasDllExtension(canonicalPath)) {
            throw std::runtime_error("Managed assembly must be a .dll file: " + utf8Path(canonicalPath));
        }
        if (!allowedRoot.empty()) {
            const std::filesystem::path canonicalRoot = std::filesystem::canonical(allowedRoot, ec);
            if (ec || !isWithinRoot(canonicalPath, canonicalRoot)) {
                throw std::runtime_error(
                    "Managed assembly escapes allowed root: " + utf8Path(canonicalPath));
            }
        }
        return canonicalPath;
    }

    CoralRuntime::CoralRuntime(const std::filesystem::path& directory) : directory(directory) {
        sanitizeDotNetEnvironment();
        const auto status = host.Initialize({
            .CoralDirectory = directory.string(),
            .MessageFilter = Coral::MessageLevel::Warning | Coral::MessageLevel::Error,
        });
        if (status != Coral::CoralInitStatus::Success)
            throw std::runtime_error("Could not start Coral from " + utf8Path(directory));
    }

    CoralRuntime::~CoralRuntime() { host.Shutdown(); }

    std::shared_ptr<CoralRuntime> acquireCoralRuntime(const std::filesystem::path& directory) {
        static std::weak_ptr<CoralRuntime> runtime;
        if (auto active = runtime.lock()) {
            if (active->directory != directory)
                throw std::runtime_error("The active Coral host uses a different runtime directory");
            return active;
        }
        auto active = std::make_shared<CoralRuntime>(directory);
        runtime = active;
        return active;
    }
}
