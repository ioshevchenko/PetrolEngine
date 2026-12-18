#pragma once

#include <functional>

class GameObject;

namespace world::animation {

// Per-GameObject animation LOD: {counter, period, near, radius, far}. Lua `set_animation_lod
// (period, near, radius, far)` writes period/near/radius/far and never touches the counter.
struct AnimationLod {
    int counter = 0;
    int period = 3;
    float nearDistance = 500.f;
    float radius = 500.f;
    float farDistance = 10000.f;
};

// The decision:
//   evaluate = (d < near || (d < far && visible(pos, radius))) && !culled
//   otherwise counter = (counter + 1) % period and evaluate only when it reaches 0.
// A non-positive period would be a modulo by zero; it is treated as 1 here (guard only), i.e.
// every skipped-by-distance frame evaluates. `visible` and `culled` are lazy because they are
// only called when the distance test needs them.
template <class VisibleFn, class CulledFn>
bool animationLodShouldEvaluate(AnimationLod& lod, float distance, VisibleFn&& visible, CulledFn&& culled) {
    const bool nearOrVisible = distance < lod.nearDistance
        || (distance < lod.farDistance && visible());
    if (nearOrVisible && !culled()) return true;
    const int period = lod.period > 0 ? lod.period : 1;
    lod.counter = (lod.counter + 1) % period;
    return lod.counter == 0;
}

// Engine-side queries the decision needs: view-manager distance, visibility, and "culled".
// SEAM: nothing installs these yet, and with no environment installed the LOD is bypassed and every
// frame is evaluated (equivalent to "always near"). Scene could provide them from its render cameras.
struct AnimationLodEnvironment {
    std::function<float(const GameObject&, float radius)> cameraDistance;
    std::function<bool(const GameObject&, float radius)> visible;
    std::function<bool(const GameObject&)> culled;
    [[nodiscard]] bool installed() const { return static_cast<bool>(cameraDistance); }
};

} // namespace world::animation
