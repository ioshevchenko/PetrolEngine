#include "core/ModuleContext.hpp"

namespace core {
    namespace {
        thread_local std::string_view activeInitializingModuleId;
    }

    std::string_view currentInitializingModuleId() noexcept {
        return activeInitializingModuleId;
    }

    InitializingModuleScope::InitializingModuleScope(std::string_view moduleId) noexcept
        : m_previous(activeInitializingModuleId) {
        activeInitializingModuleId = moduleId;
    }

    InitializingModuleScope::~InitializingModuleScope() {
        activeInitializingModuleId = m_previous;
    }
}
