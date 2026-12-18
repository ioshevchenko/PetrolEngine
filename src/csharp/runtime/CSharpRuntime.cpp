#include "CSharpRuntime.hpp"

#include <utility>

#include "core/LaunchArguments.hpp"
#include "world/Scene.hpp"

namespace csharp {
    CSharpRuntime::CSharpRuntime(core::GameRuntimeHost host, std::filesystem::path runtimeDirectory,
                                 std::string defaultAssembly)
        : m_host(std::move(host)), m_defaultAssembly(std::move(defaultAssembly)),
          m_scripts(std::move(runtimeDirectory)) {}

    core::GameRuntimeSettings CSharpRuntime::configure(const core::LaunchArguments& args, int, char*[],
                                                      const std::string&) {
        const auto cli = args.getValue("csharp");
        return {"PetrolEngine C#", cli.empty() ? m_defaultAssembly : cli};
    }

    void CSharpRuntime::start(const std::string& entrypoint) {
        if (auto* world = core::Scene::instance(); world && world->renderCameras().empty()) {
            m_viewport.setCamera(&m_camera);
            m_viewport.setLodActive(true);
            world->addRenderCamera(m_viewport.camera());
        }
        m_scripts.start(std::u8string(entrypoint.begin(), entrypoint.end()));
    }

    void CSharpRuntime::tick(float dt, double, bool) {
        m_host.pumpPlatformEvents();
        m_host.beginInputFrame(dt);
        m_scripts.processReloadRequest();

        m_scripts.advanceFixedUpdates(dt);
        m_scripts.update(dt);
        m_host.updateScene(dt, false);
        m_scripts.lateUpdate(dt);
    }

    void CSharpRuntime::shutdown() {
        m_scripts.shutdown();
        if (auto* world = core::Scene::instance(); world && m_viewport.isActive())
            world->removeRenderCamera(m_viewport.camera());
        m_viewport.setLodActive(false);
    }
}
