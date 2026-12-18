#pragma once

// Lightweight C++ dynamic-module contract (Unreal-style shared engine DLL).
//
// Modules are built against the same PetrolEngine shared library/headers and
// are loaded only when their compile-time PETROL_BUILD_ID matches the host.
// Apart from the tiny extern "C" descriptor entry point, module code uses the
// normal C++ engine interfaces directly (IEngineModule, IGameRuntime, IGameMount,
// EngineModuleRegistry, Scene, RmlUiHost, ...).

#include <cstddef>

#if defined(_WIN32)
#define PETROL_MODULE_EXPORT __declspec(dllexport)
#else
#define PETROL_MODULE_EXPORT __attribute__((visibility("default")))
#endif

#define PETROL_STRINGIZE_IMPL(value) #value
#define PETROL_STRINGIZE(value) PETROL_STRINGIZE_IMPL(value)

#if defined(__clang__)
#define PETROL_BUILD_ID_COMPILER "Clang" PETROL_STRINGIZE(__clang_major__) "." PETROL_STRINGIZE(__clang_minor__)
#elif defined(_MSC_VER)
#define PETROL_BUILD_ID_COMPILER "MSVC" PETROL_STRINGIZE(_MSC_VER)
#elif defined(__GNUC__)
#define PETROL_BUILD_ID_COMPILER "GCC" PETROL_STRINGIZE(__GNUC__) "." PETROL_STRINGIZE(__GNUC_MINOR__)
#else
#define PETROL_BUILD_ID_COMPILER "Unknown"
#endif

#if defined(_DEBUG)
#define PETROL_BUILD_ID_CONFIG "Debug"
#else
#define PETROL_BUILD_ID_CONFIG "Release"
#endif

// Engine version + compiler + configuration. A module can override it at build
// time (for example to test rejection), but normal builds use the shared value.
#ifndef PETROL_BUILD_ID
#define PETROL_BUILD_ID "PetrolEngine-v1-" PETROL_BUILD_ID_COMPILER "-" PETROL_BUILD_ID_CONFIG
#endif

namespace core {
    class EngineModuleRegistry;

    // Base class for every dynamic C++ module (petrol_<id>).
    // initialize() runs after DLL load and BUILD_ID/module-id validation. Returning
    // false rejects the module and causes ModuleHost to destroy it/unload the DLL.
    class IEngineModule {
    public:
        virtual ~IEngineModule() = default;
        virtual bool initialize(EngineModuleRegistry* modules) = 0;
        virtual void prepareShutdown() {}
        virtual void shutdown() {}
        virtual void pump(double now) { (void)now; }
    };

    struct PetrolCppModuleDescriptor {
        const char* build_id;
        const char* module_id;
        IEngineModule* (*create)();
        void (*destroy)(IEngineModule*);
    };

    using PetrolCppModuleDescriptorFn = PetrolCppModuleDescriptor (*)();
} // namespace core
