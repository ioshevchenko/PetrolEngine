#ifndef PETROLENGINE_ISCENEGUI_HPP
#define PETROLENGINE_ISCENEGUI_HPP

namespace render { class IRenderer; }

namespace core {

// Neutral seam for a world-anchored scene GUI owned by the active game runtime.
// Core Scene only ticks/draws it; the concrete GUI implementation lives in the
// runtime module.
class ISceneGui {
public:
    virtual ~ISceneGui() = default;
    virtual void update(float dt) = 0;
    virtual void reset() = 0;
    virtual void drawLinked(render::IRenderer& r, const float viewProj16[16]) const = 0;
};

} // namespace core

#endif
