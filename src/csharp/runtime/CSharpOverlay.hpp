#pragma once

#include "CSharpHost.hpp"
#include "engine/IRuntimeOverlay.hpp"

namespace csharp {
    class CSharpOverlay final : public core::IRuntimeOverlay {
    public:
        CSharpOverlay(std::filesystem::path assembly, std::filesystem::path runtimeDirectory);

        void onStart() override;
        void onPostTick(float dt) override;
        void onSessionReset() override;
        void onShutdown() override;

    private:
        std::filesystem::path m_assembly;
        CSharpHost m_scripts;
    };
}
