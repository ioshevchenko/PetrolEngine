#include "CoralRuntime.hpp"

#include "engine/ManagedSceneRuntime.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <iostream>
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

    namespace {
        template<class Callback>
        void invokeSceneHook(void* context, Callback&& callback) noexcept {
            auto* api = static_cast<SharedPetrolApi*>(context);
            if (!api || !api->sceneType || !*api->sceneType) return;
            try {
                callback(*api->sceneType);
            } catch (const std::exception& error) {
                std::cerr << "[C#] managed scene hook failed: " << error.what() << '\n';
            } catch (...) {
                std::cerr << "[C#] managed scene hook failed\n";
            }
        }
    }

    SharedPetrolApi::~SharedPetrolApi() {
        core::managedSceneRuntime().uninstall(this);
    }

    std::shared_ptr<SharedPetrolApi> acquireSharedPetrolApi(
            const std::filesystem::path& runtimeDirectory) {
        const auto normalized = std::filesystem::absolute(runtimeDirectory).lexically_normal();
        static std::weak_ptr<SharedPetrolApi> sharedRuntime;
        if (auto active = sharedRuntime.lock()) {
            if (active->runtimeDirectory != normalized)
                throw std::runtime_error("The active shared Petrol.Api context uses a different runtime directory");
            return active;
        }
        auto runtime = acquireCoralRuntime(normalized);
        const auto apiPath = validateManagedAssemblyPath(normalized / "Petrol.Api.dll", normalized);
        auto shared = std::make_shared<SharedPetrolApi>();
        shared->runtimeDirectory = normalized;
        shared->runtime = runtime;
        shared->context = runtime->host.CreateSharedAssemblyLoadContext(
            "Petrol.Api", utf8Path(normalized));
        if (shared->context.GetContextId() == -1)
            throw std::runtime_error("Could not create the shared C# Petrol.Api load context");
        auto& assembly = shared->context.LoadAssembly(utf8Path(apiPath));
        if (assembly.GetLoadStatus() != Coral::AssemblyLoadStatus::Success)
            throw std::runtime_error("Could not load Petrol.Api.dll into the shared load context");
        shared->assembly = &assembly;
        shared->modeHostType = &assembly.GetLocalType("Petrol.ModeHost");
        shared->mountHostType = &assembly.GetLocalType("Petrol.MountHost");
        shared->sceneType = &assembly.GetLocalType("Petrol.Scene");
        if (!shared->modeHostType || !*shared->modeHostType ||
            !shared->mountHostType || !*shared->mountHostType ||
            !shared->sceneType || !*shared->sceneType) {
            throw std::runtime_error("Petrol.Api.dll is missing its managed scene runtime types");
        }
        auto* context = shared.get();
        core::ManagedSceneHooks hooks;
        hooks.context = context;
        hooks.fixedUpdate = [](void* ctx, float dt) {
            invokeSceneHook(ctx, [dt](Coral::Type& scene) {
                scene.InvokeStaticMethod("EngineFixedUpdate", dt);
            });
        };
        hooks.update = [](void* ctx, float dt) {
            invokeSceneHook(ctx, [dt](Coral::Type& scene) {
                scene.InvokeStaticMethod("EngineUpdate", dt);
            });
        };
        hooks.lateUpdate = [](void* ctx, float dt) {
            invokeSceneHook(ctx, [dt](Coral::Type& scene) {
                scene.InvokeStaticMethod("EngineLateUpdate", dt);
            });
        };
        hooks.frameFallback = [](void* ctx, float dt) {
            invokeSceneHook(ctx, [dt](Coral::Type& scene) {
                scene.InvokeStaticMethod("EngineFrame", dt);
            });
        };
        hooks.resetSession = [](void* ctx) {
            invokeSceneHook(ctx, [](Coral::Type& scene) {
                scene.InvokeStaticMethod("EngineResetSession");
            });
        };
        hooks.shutdown = [](void* ctx) {
            invokeSceneHook(ctx, [](Coral::Type& scene) {
                scene.InvokeStaticMethod("EngineShutdown");
            });
        };
        hooks.triggerEvent = [](void* ctx, uint32_t triggerBody, uint32_t otherBody, bool entered) {
            invokeSceneHook(ctx, [=](Coral::Type& scene) {
                scene.InvokeStaticMethod("EngineTrigger",
                    static_cast<int32_t>(triggerBody),
                    static_cast<int32_t>(otherBody),
                    entered ? int32_t{1} : int32_t{0});
            });
        };
        hooks.tryInteract = [](void* ctx, float ox, float oy, float oz,
                               float dx, float dy, float dz, float maxDistance) {
            bool result = false;
            invokeSceneHook(ctx, [&](Coral::Type& scene) {
                result = scene.InvokeStaticMethod<int32_t, float&, float&, float&,
                    float&, float&, float&, float&>(
                    "EngineTryInteract", ox, oy, oz, dx, dy, dz, maxDistance) != 0;
            });
            return result;
        };
        hooks.instantiateScene = [](void* ctx, const char* uri, int32_t uriLength) {
            uint64_t token = 0;
            invokeSceneHook(ctx, [&](Coral::Type& scene) {
                if (!uri || uriLength <= 0) return;
                Coral::ScopedString value = Coral::String::New(std::string(uri, uriLength));
                token = scene.InvokeStaticMethod<uint64_t, Coral::String>(
                    "EngineInstantiateScene", static_cast<Coral::String>(value));
            });
            return token;
        };
        hooks.destroySceneInstance = [](void* ctx, uint64_t token) {
            bool result = false;
            invokeSceneHook(ctx, [&](Coral::Type& scene) {
                result = scene.InvokeStaticMethod<int32_t, uint64_t&>(
                    "EngineDestroySceneInstance", token) != 0;
            });
            return result;
        };
        core::managedSceneRuntime().install(hooks);
        sharedRuntime = shared;
        return shared;
    }
}
