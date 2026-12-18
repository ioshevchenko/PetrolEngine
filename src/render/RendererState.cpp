#include "render/IRenderer.hpp"

namespace render {
    namespace {
        IRenderer* g_activeRenderer = nullptr;
    }

    IRenderer* IRenderer::active() {
        return g_activeRenderer;
    }

    void IRenderer::publishActive(IRenderer* renderer) {
        g_activeRenderer = renderer;
    }
} // namespace render
