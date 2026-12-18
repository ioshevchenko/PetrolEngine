#include "CSharpOverlay.hpp"

#include <utility>

namespace csharp {
    CSharpOverlay::CSharpOverlay(std::filesystem::path assembly, std::filesystem::path runtimeDirectory)
        : m_assembly(std::move(assembly)), m_scripts(std::move(runtimeDirectory)) {}

    void CSharpOverlay::onStart() { m_scripts.start(m_assembly); }

    void CSharpOverlay::onPostTick(float dt) {
        m_scripts.processReloadRequest();
        m_scripts.advanceFixedUpdates(dt);
        m_scripts.update(dt);
        m_scripts.lateUpdate(dt);
    }

    void CSharpOverlay::onSessionReset() { m_scripts.sessionReset(); }
    void CSharpOverlay::onShutdown() { m_scripts.shutdown(); }
}
