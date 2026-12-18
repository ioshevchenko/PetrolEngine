#include "core/Idstring.hpp"
#include "engine/EngineModule.hpp"
#include "engine/ModuleCpp.hpp"

#include <cstdlib>
#include <fstream>
#include <string>

#ifndef PETROL_TEST_MODULE_ID
#define PETROL_TEST_MODULE_ID "test"
#endif
#ifndef PETROL_TEST_MODULE_EXPORTED_ID
#define PETROL_TEST_MODULE_EXPORTED_ID PETROL_TEST_MODULE_ID
#endif
#ifndef PETROL_TEST_MODULE_BUILD_ID
#define PETROL_TEST_MODULE_BUILD_ID PETROL_BUILD_ID
#endif
#ifndef PETROL_TEST_MODULE_INIT_OK
#define PETROL_TEST_MODULE_INIT_OK 1
#endif

namespace {
void logEvent(const char* event) {
    const char* path = std::getenv("PETROL_TEST_MODULE_LOG");
    if (!path || !*path) return;
    std::ofstream out(path, std::ios::app | std::ios::binary);
    out << event << ':' << PETROL_TEST_MODULE_ID << '\n';
}
class TestModule final : public core::IEngineModule {
public:
    bool initialize(core::EngineModuleRegistry* modules) override {
        (void)core::Idstring(PETROL_TEST_MODULE_ID).key();
        logEvent("init");
#ifdef PETROL_TEST_MODULE_HOOK
        if (modules) modules->registerStartupHook([] { logEvent("startup_hook"); });
#endif
#ifdef PETROL_TEST_MODULE_MODE_HOOK
        if (modules) {
            modules->registerModeSelectedHook([](const core::GameModeManifest& mode) {
                const std::string event = "mode:" + mode.id;
                logEvent(event.c_str());
            });
        }
#endif
        return PETROL_TEST_MODULE_INIT_OK != 0;
    }
    void prepareShutdown() override { logEvent("prepare"); }
    void shutdown() override { logEvent("shutdown"); }
#ifdef PETROL_TEST_MODULE_PUMP
    void pump(double) override { logEvent("pump"); }
#endif
};
} // namespace

extern "C" PETROL_MODULE_EXPORT core::PetrolCppModuleDescriptor petrol_module_descriptor() {
    return {PETROL_TEST_MODULE_BUILD_ID, PETROL_TEST_MODULE_EXPORTED_ID,
            []() -> core::IEngineModule* { return new TestModule(); },
            [](core::IEngineModule* module) { delete module; }};
}
