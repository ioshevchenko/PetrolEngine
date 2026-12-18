#pragma once

#include <string_view>

namespace core {
    // Id of the dynamic module whose initialize() is currently executing on this thread,
    // or empty outside module initialization. Shared through Core so neutral subsystems
    // (render, scripting, world, ...) can attribute registrations to their owning module
    // without depending on the Engine module host.
    [[nodiscard]] std::string_view currentInitializingModuleId() noexcept;

    // RAII scope installed by ModuleHost while calling IEngineModule::initialize().
    class InitializingModuleScope {
    public:
        explicit InitializingModuleScope(std::string_view moduleId) noexcept;
        ~InitializingModuleScope();

        InitializingModuleScope(const InitializingModuleScope&) = delete;
        InitializingModuleScope& operator=(const InitializingModuleScope&) = delete;

    private:
        std::string_view m_previous;
    };
}
