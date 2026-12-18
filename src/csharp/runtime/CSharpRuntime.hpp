#pragma once

#include <string>

#include "CSharpHost.hpp"
#include "engine/IGameRuntime.hpp"
#include "render/Viewport.hpp"

namespace csharp {
    class CSharpRuntime final : public core::IGameRuntime {
    public:
        CSharpRuntime(core::GameRuntimeHost host, std::filesystem::path runtimeDirectory,
                      std::string defaultAssembly = {});

        core::GameRuntimeSettings configure(const core::LaunchArguments& args, int, char*[], const std::string&) override;
        void loadStartupAssets(render::DiligentRenderer*) override {}
        void start(const std::string& entrypoint) override;
        void tick(float dt, double, bool) override;
        void shutdown() override;
        [[nodiscard]] bool quitRequested() const override { return m_scripts.quitRequested(); }
        [[nodiscard]] bool reloadAssembly() { return m_scripts.reloadAssembly(); }

    private:
        core::GameRuntimeHost m_host;
        std::string m_defaultAssembly;
        render::Camera m_camera;
        render::Viewport m_viewport;
        CSharpHost m_scripts;
    };
}
